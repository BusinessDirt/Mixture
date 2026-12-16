#if defined(OPAL_PLATFORM_DARWIN)
#include "mxpch.hpp"
#include "Platform/Metal/Context.hpp"
#include "Mixture/Core/Application.hpp"

namespace Mixture::Metal
{
    static Context* s_Instance = nullptr;

    Context& Context::Get()
    {
        if (!s_Instance) throw std::logic_error("No Metal context exists");
        return *s_Instance;
    }

    Context::Context(const ApplicationDescription& appDescription, void* windowHandle)
    {
        m_Device = CreateRef<Device>();
        if (!m_Device->GetCommandQueue())
            throw std::runtime_error("Metal command queue unavailable");
        m_Swapchain = CreateScope<Swapchain>(*m_Device, windowHandle, appDescription.Width, appDescription.Height);
        s_Instance = this;
    }

    Context::~Context()
    {
        for (auto& pending : m_InFlight)
            if (pending) pending->waitUntilCompleted();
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

    RHI::ITexture* Context::BeginFrame()
    {
        if (m_Recording) throw std::logic_error("Metal frame already open");

        // A frame index may be reused only after its GPU work completes.
        auto& pending = m_InFlight[m_CurrentFrame];
        if (pending)
        {
            pending->waitUntilCompleted();
            if (pending->status() == MTL::CommandBufferStatusError)
            {
                auto* error = pending->error();
                OPAL_ERROR("Core/Metal", "Frame failed: {}",
                    error ? error->localizedDescription()->utf8String() : "unknown error");
            }
            m_LastGpuMs = pending->status() == MTL::CommandBufferStatusCompleted
                ? (pending->GPUEndTime() - pending->GPUStartTime()) * 1000.0 : 0;
            pending.reset();
        }

        auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
        auto* submission = m_Device->GetCommandQueue()->commandBuffer();
        if (!submission) return nullptr;
        auto* target = m_Swapchain->AcquireNextTexture();
        if (!target) return nullptr;
        m_FramePool = std::move(pool);
        m_Recording = NS::RetainPtr(submission);
        return target;
    }

    void Context::EndFrame()
    {
        if (!m_Recording) return;
        m_Swapchain->SchedulePresentation(*m_Recording.get());
        m_Recording->commit();
        m_InFlight[m_CurrentFrame] = std::move(m_Recording);
        m_CurrentFrame = (m_CurrentFrame + 1) % m_InFlight.size();
        m_FramePool.reset();
    }

    Scope<RHI::ICommandList> Context::GetCommandBuffer()
    {
        if (!m_Recording) return nullptr;
        return CreateScope<CommandList>(*m_Recording.get());
    }

    uint32_t Context::GetSwapchainWidth() const
    {
        return m_Swapchain ? m_Swapchain->GetWidth() : 0;
    }

    uint32_t Context::GetSwapchainHeight() const
    {
        return m_Swapchain ? m_Swapchain->GetHeight() : 0;
    }
}

#endif
