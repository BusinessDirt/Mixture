#include "mxpch.hpp"
#include "Mixture/Core/FrameCoordinator.hpp"
#include <thread>
#include "Mixture/Core/Threading/FlecsTasks.hpp"
#include "Mixture/Core/Application.hpp"

#include "Mixture/Core/Time.hpp"
#include "Mixture/Events/KeyEvent.hpp"
#include "Mixture/Core/Version.hpp"
#include "Mixture/Core/Threading/TaskSystem.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Render/PipelineCache.hpp"
#include "Mixture/Render/ShaderLibrary.hpp"
#include "Mixture/Render/ImGui/Context.hpp"
#include "Mixture/Render/RenderStats.hpp"

#if !defined(OPAL_DIST)
#include "Platform/Vulkan/Device.hpp"
#include "Mixture/Util/Util.hpp"
#endif

#include <Opal/Base.hpp>

#include <stdexcept>
#include <chrono>

namespace Mixture
{
	Application* Application::s_Instance = nullptr;

	Application::Application(const ApplicationDescription& appDescription)
		: m_AppDescription(appDescription)
	{
		if (s_Instance)
		{
			throw std::logic_error("Mixture::Application already exists");
		}

		s_Instance = this;
		try
		{
			FlecsTasks::Install();
			TaskSystem::Init();

			AssetManager::Get().Init();
			AssetManager::Get().SetAssetRoot(IAssetFileResolver::DefaultRoot());
			AssetManager::Get().SetGraphicsAPI(appDescription.API);

			const WindowProps props(appDescription.Name, appDescription.Width, appDescription.Height);

			m_Window = CreateScope<Window>(props);
			m_Window->SetEventCallback(OPAL_BIND_EVENT_FN(OnEvent));

			m_Context = RHI::IGraphicsContext::Create(appDescription, m_Window->GetNativeWindow());
			if (!m_Context)
			{
				throw std::runtime_error("Failed to create graphics context");
			}

			m_Stats.SetGraphicsAPI(m_Context->GetAPI() == RHI::GraphicsAPI::Metal ? "Metal" : "Vulkan");
			if (appDescription.EnableImGui)
			{
				m_ImGuiContext = ImGuiContext::Create(m_Window->GetNativeWindow(), *m_Context);
			}

            AssetManager::Get().SetUploadSubmission([this] { m_Context->FlushUploads(); });
            PipelineCache::Init(m_Context->GetDevice());
			ShaderLibrary::Init(m_Context->GetDevice());
			m_RenderGraph = CreateScope<RenderGraph>(m_Context->GetDevice());
		}
		catch (...)
		{
			ShutdownOwnedServices();
			throw;
		}

		OPAL_INFO("Core", "Successfully initialized Mixture v{0}", GetVersionString());
	}

	Application::~Application()
	{
		ShutdownOwnedServices();
	}

	void Application::ShutdownOwnedServices() noexcept
	{
		if (m_Context)
		{
			// Shutdown also runs after partial startup. A lost device must
			// not prevent layer cleanup or termination of the worker threads.
			try
			{
				m_Context->GetDevice().WaitForIdle();
			}
			catch (const std::exception& error)
			{
				OPAL_ERROR("Core", "Device wait failed during shutdown: {}", error.what());
			}
		}

		m_LayerStack.Shutdown();
		m_RenderGraph.reset();
		m_ImGuiContext.reset();

		// Renderer services own device resources and must stop before the device.
		ShaderLibrary::Shutdown();
		PipelineCache::Shutdown();
        AssetManager::Get().SetUploadSubmission({});
        m_Context.reset();
		m_Window.reset();

		AssetManager::Get().Shutdown();
		TaskSystem::Shutdown();
		s_Instance = nullptr;
	}

	void Application::Close()
	{
		m_Running = false;
	}

	void Application::Run() const
	{
		auto last = std::chrono::steady_clock::now();

#if !defined(OPAL_DIST)
        auto nextMemorySample = last;
#endif
        FrameCoordinator coordinator(*m_Context);
        const auto pump = [this]
        {
            m_Window->OnUpdate();
            return m_Running;
        };
		while (m_Running)
		{
            Timer admission;
            auto slot = coordinator.WaitForSlot(pump);
            if (!slot)
                break;
            double slotMs = admission.ElapsedMillis();
			const auto now = std::chrono::steady_clock::now();
            const double elapsed = std::chrono::duration<double>(now - last).count();
            last = now;
            const auto timestep = static_cast<float>(elapsed);
			float frameTimeMs = timestep * 1000.0f;
			float fps = timestep > 0.0f ? 1.0f / timestep : 0.0f;
			m_Stats.UpdateFrameTiming(frameTimeMs, fps);

#if !defined(OPAL_DIST)
            if (now >= nextMemorySample)
            {
                nextMemorySample = now + std::chrono::seconds(1);
				const auto ramMB = Util::ResidentMemoryMB();
				float vramMB = 0.0f;
				if (m_Context)
				{
					if (auto* vkDevice = dynamic_cast<const Vulkan::Device*>(&m_Context->GetDevice()))
					{
						if (VmaAllocator allocator = vkDevice->GetAllocator())
						{
							VmaTotalStatistics vmaStats{};
							vmaCalculateStatistics(allocator, &vmaStats);
							vramMB = static_cast<float>(vmaStats.total.statistics.allocationBytes) / (1024.0f * 1024.0f);
						}
					}
				}
				m_Stats.SetMemoryUsage(vramMB, ramMB);
            }
#endif // !defined(OPAL_DIST)

            if (!pump())
                break;
            Timer publication;
            AssetManager::Get().PublishPending();
			AssetManager::Get().DispatchReloadCallbacks();
            const double publicationMs = publication.ElapsedMillis();

			for (const auto& layer : m_LayerStack)
                layer->OnFrameBoundary();
            const auto batch = m_Clock.Advance(elapsed);
            if (batch.dropped)
                OPAL_WARN("Application", "Dropped {} simulation ticks", batch.dropped);
            m_Alpha = batch.alpha;
            for (uint32_t tick = 0; tick < batch.count; ++tick)
            {
                for (const auto& layer : m_LayerStack)
                    layer->OnFixedUpdate(static_cast<float>(FrameClock::TickSeconds), m_Input);
                // Each synchronous Flecs progression has merged and all layers have read the edges.
                m_Input.EndTick();
            }

			for (const auto& layer : m_LayerStack)
				layer->OnUpdate(timestep);

            // Publication or simulation may have consumed our reservation offscreen.
            if (!*slot)
            {
                admission.Reset();
                slot = coordinator.WaitForSlot(pump);
                if (!slot)
                    break;
                slotMs += admission.ElapsedMillis();
            }
            m_Stats.RecordPublication(publicationMs);
            Timer imageTimer;
            auto frame = m_Context->Acquire(std::move(*slot));
            m_Stats.RecordAcquisition(slotMs, imageTimer.ElapsedMillis());
            if (!frame)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
			{
				Timer renderTimer{};
                struct Declarations
                {
                    RenderGraph& Graph;
                    RenderStats& Stats;
                    ~Declarations()
                    {
                        Stats.RecordDeclarations(Graph.DeclarationArena());
                        Graph.Clear();
                    }
                } declarations{*m_RenderGraph, m_Stats};
                m_RenderGraph->ImportResource("SwapchainBackbuffer", *frame);
				m_RenderGraph->AddAlias("Backbuffer", "SwapchainBackbuffer");

				if (m_ImGuiContext)
				{
					m_ImGuiContext->BeginFrame();
					for (const auto& layer : m_LayerStack)
						layer->OnDrawImGui();
					m_ImGuiContext->EndFrame();
				}

				for (const auto& layer : m_LayerStack)
					layer->OnPreRender(*m_RenderGraph);
				for (const auto& layer : m_LayerStack)
					layer->OnRender(*m_RenderGraph);

				Timer compileTimer{};
				m_RenderGraph->Compile();
				m_Stats.RecordGraphCompile(compileTimer.ElapsedMillis());

				m_Stats.ResetFrameStats();
                Timer recordingTimer{};
                auto commandList = m_Context->GetCommandBuffer();
                if (!commandList)
                    throw std::runtime_error("Graphics context could not create a command list");
                commandList->SetStats(m_Stats);
                commandList->Begin();
                m_RenderGraph->Execute(commandList.get(), m_Context.get());
                commandList->End();
                m_Stats.RecordRecording(recordingTimer.ElapsedMillis(), slotMs);
                m_Context->Submit(*commandList);
                m_Context->Present(std::move(*frame));
                std::optional<double> latency;
                if (m_OldestInput)
                {
                    latency = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - *m_OldestInput).count();
                    m_OldestInput.reset();
                }
                m_Stats.RecordPresentation(latency);
                const double gpu = m_Context->LastGpuMilliseconds();
                m_Stats.RecordSubmission(m_Context->SubmissionMilliseconds(), gpu > 0 ? std::optional(gpu) : std::nullopt);
				m_Stats.RecordRendering(renderTimer.ElapsedMillis(), m_RenderGraph->FrameAllocations());
			}
		}
	}

	void Application::OnEvent(Event& event)
	{
        if (!m_OldestInput && event.IsInCategory(EventCategoryInput))
            m_OldestInput = std::chrono::steady_clock::now();
		EventDispatcher dispatcher(event);
        dispatcher.Dispatch<KeyPressedEvent>([this](KeyPressedEvent& key)
        {
            if (!key.IsRepeat())
                m_Input.Press(key.GetKeyCode());
            return false;
        });
        dispatcher.Dispatch<KeyReleasedEvent>([this](KeyReleasedEvent& key)
        {
            m_Input.Release(key.GetKeyCode());
            return false;
        });
		dispatcher.Dispatch<WindowCloseEvent>(OPAL_BIND_EVENT_FN(OnWindowClose));
		dispatcher.Dispatch<FramebufferResizeEvent>(OPAL_BIND_EVENT_FN(OnFramebufferResize));

		m_LayerStack.Dispatch(event);
	}

	auto Application::OnWindowClose(WindowCloseEvent& e) -> bool
	{
		m_Running = false;
		return true;
	}

	auto Application::OnFramebufferResize(const FramebufferResizeEvent& e) -> bool
	{
		if (e.GetWidth() == 0 || e.GetHeight() == 0)
		{
			// Minimized
			return false;
		}

		// Tell the backend to resize
		if (m_Context)
			m_Context->OnResize(e.GetWidth(), e.GetHeight());
		return false;
	}
} // namespace Mixture
