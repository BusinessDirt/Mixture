#include "mxpch.hpp"
#include <stdexcept>
#include "Mixture/Render/RHI/IGraphicsContext.hpp"

#include "Mixture/Core/Application.hpp"

#include "Platform/Vulkan/Context.hpp"

#if defined(OPAL_PLATFORM_DARWIN)
#include "Platform/Metal/Context.hpp"
#endif

namespace Mixture::RHI
{
    FrameLease::FrameLease(IGraphicsContext& owner, ITexture& image) noexcept
        : m_Owner(&owner), m_Image(&image)
    {
        owner.m_Lease = this;
    }

    FrameLease::FrameLease(FrameLease&& other) noexcept
    {
        *this = std::move(other);
    }

    FrameLease& FrameLease::operator=(FrameLease&& other) noexcept
    {
        if (this != &other)
        {
            if (m_Owner)
                m_Owner->Release();
            m_Owner = std::exchange(other.m_Owner, nullptr);
            m_Image = std::exchange(other.m_Image, nullptr);
            if (m_Owner)
                m_Owner->m_Lease = this;
        }
        return *this;
    }

    FrameLease::~FrameLease()
    {
        if (m_Owner)
            m_Owner->Release();
    }

    ICommandList::~ICommandList()
    {
        if (m_Owner)
            m_Owner->Release();
    }

    void ICommandList::BeginRecording()
    {
        if (m_State == State::Standalone)
            return;
        if (m_State != State::Ready)
            throw std::logic_error("Command list is not ready to record");
        m_State = State::Recording;
    }

    void ICommandList::RequireRecording() const
    {
        if (m_State != State::Standalone && m_State != State::Recording)
            throw std::logic_error("Command list is not recording");
    }

    void ICommandList::FinishRecording()
    {
        RequireRecording();
        if (m_State != State::Standalone)
            m_State = State::Ended;
    }

    std::optional<FrameLease> IGraphicsContext::Acquire()
    {
        if (m_List || m_Lease)
            throw std::logic_error("Cannot acquire during an active frame");
        PrepareSlot();
        try
        {
            if (auto* image = AcquireImage())
                return FrameLease(*this, *image);
        }
        catch (...)
        {
            Release();
            throw;
        }
        Release();
        return std::nullopt;
    }

    Scope<ICommandList> IGraphicsContext::GetCommandBuffer()
    {
        if (m_List || m_Submitted)
            throw std::logic_error("Only one command list per frame is supported");
        if (!m_Lease)
            PrepareSlot();
        Scope<ICommandList> list;
        try
        {
            list = CreateList();
        }
        catch (...)
        {
            Release();
            throw;
        }
        if (!list)
        {
            Release();
            return nullptr;
        }
        m_List = list.get();
        m_List->m_Owner = this;
        m_List->m_State = ICommandList::State::Ready;
        return list;
    }

    QueueToken IGraphicsContext::Submit(ICommandList& commands)
    {
        if (m_List != &commands || commands.m_State != ICommandList::State::Ended)
            throw std::logic_error("Submit requires this context's ended command list");
        try
        {
            const auto token = SubmitList(HasLease());
            m_Submitted = true;
            commands.m_Owner = nullptr;
            commands.m_State = ICommandList::State::Retired;
            m_List = nullptr;
            if (!m_Lease)
                Release();
            return token;
        }
        catch (...)
        {
            Release();
            throw;
        }
    }

    void IGraphicsContext::Present(FrameLease&& frame)
    {
        if (m_Lease != &frame || !m_Submitted)
            throw std::logic_error("Present requires this context's submitted frame");
        try
        {
            PresentImage();
            Release(true);
        }
        catch (...)
        {
            Release();
            throw;
        }
    }

    void IGraphicsContext::Release(bool presented) noexcept
    {
        if (m_List)
        {
            m_List->DiscardRecording();
            m_List->m_Owner = nullptr;
            m_List->m_State = ICommandList::State::Retired;
            m_List = nullptr;
        }
        ReleaseFrame(presented);
        if (m_Lease)
        {
            m_Lease->m_Owner = nullptr;
            m_Lease->m_Image = nullptr;
            m_Lease = nullptr;
        }
        m_Submitted = false;
    }

	Scope<IGraphicsContext> IGraphicsContext::Create(const ApplicationDescription& appDescription, void* windowHandle)
	{
		switch (appDescription.API)
		{
		case GraphicsAPI::None:
			return nullptr;

		case GraphicsAPI::Vulkan:
			return CreateScope<Vulkan::Context>(appDescription, windowHandle);

#if defined(OPAL_PLATFORM_WINDOWS)
		case GraphicsAPI::D3D12:
			OPAL_ERROR("Core", "D3D12 is not supported yet!");
			return nullptr;
#else
		case GraphicsAPI::D3D12:
			OPAL_ERROR("Core", "D3D12 is not supported on this platform!");
			return nullptr;
#endif

#if defined(OPAL_PLATFORM_DARWIN)
		case GraphicsAPI::Metal:
			return CreateScope<Metal::Context>(appDescription, windowHandle);
#else
		case GraphicsAPI::Metal:
			OPAL_ERROR("Core", "Metal is not supported on this platform!");
			return nullptr;
#endif
		}

		return nullptr;
	}
} // namespace Mixture::RHI
