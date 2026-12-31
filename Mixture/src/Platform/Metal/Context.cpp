#if defined(OPAL_PLATFORM_DARWIN)
#include "mxpch.hpp"
#include "Mixture/Core/Time.hpp"
#include <cstdlib>
#include "Platform/Metal/Context.hpp"
#include "Mixture/Core/Application.hpp"

namespace Mixture::Metal
{
	static Context* s_Instance = nullptr;

	auto Context::Get() -> Context&
	{
		if (!s_Instance)
			throw std::logic_error("No Metal context exists");
		return *s_Instance;
	}

	Context::Context(const ApplicationDescription& appDescription, void* windowHandle)
	{
		m_Device = CreateRef<Device>();
		if (!m_Device->GetCommandQueue())
			throw std::runtime_error("Metal command queue unavailable");
		m_Swapchain = CreateScope<Swapchain>(*m_Device, windowHandle, appDescription.Width, appDescription.Height);
		if (std::getenv("MIXTURE_METAL_CAPTURE"))
			m_CaptureCountdown = 45;
		s_Instance = this;
	}

	Context::~Context()
	{
		if (m_Capturing)
			MTL::CaptureManager::sharedCaptureManager()->stopCapture();
        try
        {
            m_Device->WaitForIdle();
        }
        catch (const std::exception& error)
        {
            OPAL_ERROR("Core/Metal", "Context teardown after idle failure: {}", error.what());
        }
        ClearSlotResources();
		m_Recording.reset();
		m_Swapchain.reset();
		m_FramePool.reset();
		m_Device.reset();
		s_Instance = nullptr;
	}

	auto Context::GetDevice() const -> RHI::IGraphicsDevice&
	{
		return *m_Device;
	}

	void Context::OnResize(uint32_t width, uint32_t height)
	{
		if (m_Swapchain)
		{
			m_Swapchain->Resize(width, height);
		}
	}

    bool Context::SlotReady()
    {
        // Even a fresh slot must reject a cancelled device epoch.
        m_Device->IsComplete({});
        const auto& pending = m_InFlight[m_CurrentFrame];
        if (!pending)
            return true;
        const auto status = pending->status();
        if (status == MTL::CommandBufferStatusError)
            throw std::runtime_error("Metal command buffer failed. Recreate the context before recording");
        return status == MTL::CommandBufferStatusCompleted;
    }

    void Context::PrepareSlot()
	{
		if (m_Recording)
			throw std::logic_error("Metal frame already open");

        m_LastGpuMs = 0;
        auto& pending = m_InFlight[m_CurrentFrame];
        if (pending)
        {
			auto& first = m_FirstInFlight[m_CurrentFrame];
            const auto start = first ? first->GPUStartTime() : pending->GPUStartTime();
            if (pending->status() == MTL::CommandBufferStatusCompleted && start > 0 && pending->GPUEndTime() > start)
                m_LastGpuMs = (pending->GPUEndTime() - start) * 1000.0;
            first.reset();
            pending.reset();
		}

		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		if (m_CaptureCountdown && --m_CaptureCountdown == 0)
		{
			auto* manager = MTL::CaptureManager::sharedCaptureManager();
			auto descriptor = NS::TransferPtr(MTL::CaptureDescriptor::alloc()->init());
			descriptor->setCaptureObject(m_Device->GetHandle());
			descriptor->setDestination(MTL::CaptureDestinationGPUTraceDocument);
			auto* path = NS::String::string(std::getenv("MIXTURE_METAL_CAPTURE"), NS::UTF8StringEncoding);
			descriptor->setOutputURL(NS::URL::fileURLWithPath(path));
			NS::Error* error = nullptr;
			m_Capturing = manager->startCapture(descriptor.get(), &error);
			if (!m_Capturing)
				OPAL_ERROR("Core/Metal", "Cannot start trace: {}",
						   error ? error->localizedDescription()->utf8String() : "capture disabled");
		}
        auto* submission = m_Device->GetCommandQueue()->commandBuffer();
        if (!submission)
            throw std::runtime_error("Metal could not allocate a command buffer");
        m_FramePool = std::move(pool);
        m_Recording = NS::RetainPtr(submission);
    }

    RHI::ITexture* Context::AcquireImage()
    {
        return m_Swapchain->AcquireNextTexture();
    }

    auto Context::CreateList() -> Scope<RHI::ICommandList>
    {
        return CreateScope<CommandList>(*m_Recording.get());
    }

    bool Context::SupportsCompute(uint32_t queue) const
    {
        return queue == 0;
    }

    RHI::QueueToken Context::SubmitBatch(std::span<const RHI::CommandBatch> batches,
                                         std::span<const RHI::QueueToken> accepted)
    {
        // One ordered queue with tracked resources. The last accepted buffer
        // guards the entire frame slot, even if a later callback throws.
        if (!accepted.empty())
            m_Recording = NS::RetainPtr(m_Device->GetCommandQueue()->commandBuffer());
        if (!m_Recording)
            throw std::runtime_error("Metal batch command buffer unavailable");
        CommandList commands(*m_Recording.get());
        commands.Begin();
        batches[accepted.size()].Record(commands);
        commands.End();
        const auto previousMs = m_SubmissionMs;
        const auto token = SubmitList(false);
        m_SubmissionMs += previousMs;
        if (accepted.empty())
            m_FirstInFlight[m_CurrentFrame] = m_InFlight[m_CurrentFrame];
        return token;
    }

    Context::RecordingGroup Context::PrepareParallel(size_t count)
    {
        // Keep outstanding uncommitted buffers bounded. Further groups can
        // record serially instead of blocking on a full Metal command queue.
        if (m_Prefix.size() + count + 1 > 32)
            return {};
        const auto first = m_Prefix.size() + 1;
        m_Prefix.push_back(m_Recording);
        for (size_t i = 0; i < count; ++i)
        {
            auto* buffer = m_Device->GetCommandQueue()->commandBuffer();
            if (!buffer)
                throw std::runtime_error("Metal worker command buffer unavailable");
            m_Prefix.push_back(NS::RetainPtr(buffer));
        }
        return {
            [this, first](size_t lane, const RecordCommands& record)
            {
                auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
                CommandList list(*m_Prefix.at(first + lane).get());
                record(list);
            },
            [this]
            {
                auto* next = m_Device->GetCommandQueue()->commandBuffer();
                if (!next)
                    throw std::runtime_error("Metal continuation command buffer unavailable");
                static_cast<CommandList&>(PrimaryList()).ContinueWith(*next);
                m_Recording = NS::RetainPtr(next);
            }};
    }

    RHI::QueueToken Context::SubmitList(bool)
    {
        Timer submitTimer;
        NativeBuffer accepted;
        RHI::QueueToken token;
        try
        {
            for (const auto& buffer : m_Prefix)
            {
                m_Device->Submit(*buffer.get());
                accepted = buffer;
            }
            token = m_Device->Submit(*m_Recording.get());
        }
        catch (...)
        {
            // The last accepted prefix guards all earlier buffers on this queue.
            if (accepted)
                m_InFlight[m_CurrentFrame] = std::move(accepted);
            throw;
        }
        if (!m_Prefix.empty())
            m_FirstInFlight[m_CurrentFrame] = m_Prefix.front();
        m_SubmissionMs = submitTimer.ElapsedMillis();
        m_InFlight[m_CurrentFrame] = std::move(m_Recording);
        return token;
    }

    void Context::PresentImage()
    {
        // Metal requires presentDrawable before commit. A marker on the same
        // queue orders presentation after rendering without a CPU wait.
        auto* marker = m_Device->GetCommandQueue()->commandBuffer();
        if (!marker)
            throw std::runtime_error("Metal could not allocate a presentation marker");
        m_Swapchain->SchedulePresentation(*marker);
        m_Device->Submit(*marker);
    }

    void Context::ReleaseFrame(bool) noexcept
    {
        if (m_Capturing)
        {
            MTL::CaptureManager::sharedCaptureManager()->stopCapture();
            m_Capturing = false;
        }
        if (HasLease())
            m_Swapchain->ReleaseDrawable();
        if (WasSubmitted())
            m_CurrentFrame = (m_CurrentFrame + 1) % m_InFlight.size();
        m_Prefix.clear();
        m_Recording.reset();
        m_FramePool.reset();
    }

	auto Context::GetSwapchainWidth() const -> uint32_t
	{
		return m_Swapchain ? m_Swapchain->GetWidth() : 0;
	}

	auto Context::GetSwapchainHeight() const -> uint32_t
	{
		return m_Swapchain ? m_Swapchain->GetHeight() : 0;
	}
} // namespace Mixture::Metal

#endif
