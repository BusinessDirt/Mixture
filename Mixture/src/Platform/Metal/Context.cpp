#if defined(OPAL_PLATFORM_DARWIN)
#include "mxpch.hpp"
#include "Mixture/Core/Time.hpp"
#include <cstdlib>
#include "Platform/Metal/Context.hpp"
#include "Mixture/Core/Application.hpp"

namespace Mixture::Metal
{
	static Context* s_Instance = nullptr;

	Context& Context::Get()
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
		m_Recording.reset();
		m_Swapchain.reset();
		m_FramePool.reset();
		m_Device.reset();
		s_Instance = nullptr;
	}

	RHI::IGraphicsDevice& Context::GetDevice() const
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

	void Context::PrepareSlot()
	{
		if (m_Recording)
			throw std::logic_error("Metal frame already open");

		// A frame index may be reused only after its GPU work completes.
		m_FrameWaitMs = 0;
        m_LastGpuMs = 0;
        auto& pending = m_InFlight[m_CurrentFrame];
		if (pending)
		{
			Timer waitTimer;
            pending->waitUntilCompleted();
            m_FrameWaitMs = waitTimer.ElapsedMillis();
			if (pending->status() == MTL::CommandBufferStatusError)
			{
				auto* error = pending->error();
				OPAL_ERROR("Core/Metal", "Frame failed: {}",
						   error ? error->localizedDescription()->utf8String() : "unknown error");
			}
			m_LastGpuMs = pending->status() == MTL::CommandBufferStatusCompleted
							  ? (pending->GPUEndTime() - pending->GPUStartTime()) * 1000.0
							  : 0;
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

    Scope<RHI::ICommandList> Context::CreateList()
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
        return SubmitList(false);
    }

    RHI::QueueToken Context::SubmitList(bool)
    {
        Timer submitTimer;
        const auto token = m_Device->Submit(*m_Recording.get());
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
        m_Recording.reset();
        m_FramePool.reset();
    }

	uint32_t Context::GetSwapchainWidth() const
	{
		return m_Swapchain ? m_Swapchain->GetWidth() : 0;
	}

	uint32_t Context::GetSwapchainHeight() const
	{
		return m_Swapchain ? m_Swapchain->GetHeight() : 0;
	}
} // namespace Mixture::Metal

#endif
