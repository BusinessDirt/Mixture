#include "mxpch.hpp"
#include <stdexcept>
#include <thread>
#include <chrono>
#include "Mixture/Core/Time.hpp"
#include <algorithm>
#include <array>
#include <exception>
#include <iterator>
#include "Mixture/Core/Threading/TaskSystem.hpp"
#include "Mixture/Render/RHI/IGraphicsContext.hpp"

#include "Mixture/Core/Application.hpp"

#include "Platform/Vulkan/Context.hpp"

#if defined(OPAL_PLATFORM_DARWIN)
#include "Platform/Metal/Context.hpp"
#endif

namespace Mixture::RHI
{
    SlotLease::SlotLease(IGraphicsContext& owner) noexcept : m_Owner(&owner)
    {
        owner.m_Slot = this;
    }

    SlotLease::SlotLease(SlotLease&& other) noexcept
    {
        *this = std::move(other);
    }

    SlotLease& SlotLease::operator=(SlotLease&& other) noexcept
    {
        if (this != &other)
        {
            if (m_Owner)
                m_Owner->Release();
            m_Owner = std::exchange(other.m_Owner, nullptr);
            if (m_Owner)
                m_Owner->m_Slot = this;
        }
        return *this;
    }

    SlotLease::~SlotLease()
    {
        if (m_Owner)
            m_Owner->Release();
    }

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

    void ICommandList::FinishRecording()
    {
        RequireRecording();
        if (m_State != State::Standalone)
            m_State = State::Ended;
    }

    std::optional<SlotLease> IGraphicsContext::TryAdmit()
    {
        if (m_Batching || m_List || m_Lease || m_Slot)
            throw std::logic_error("Cannot reserve during an active frame");
        if (!SlotReady())
            return std::nullopt;
        PrepareSlot();
        m_SlotResources.erase(GetCurrentFrameIndex());
        return SlotLease(*this);
    }

    SlotLease IGraphicsContext::WaitForSlot()
    {
        Timer timer;
        for (;;)
        {
            if (auto slot = TryAdmit())
            {
                m_FrameWaitMs = timer.ElapsedMillis();
                return std::move(*slot);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    bool IGraphicsContext::CanSubmitUploads()
    {
        return !m_Lease && !m_List && !m_Batching && !m_Submitted && (m_Slot || SlotReady());
    }

    QueueToken IGraphicsContext::SubmitPendingUploads()
    {
        if (!CanSubmitUploads())
            throw std::logic_error("No slot available for upload submission");
        if (!HasPendingCopies())
            return {};
        std::optional<SlotLease> local;
        if (!m_Slot)
        {
            local = TryAdmit();
            if (!local)
                throw std::logic_error("Upload slot unavailable");
        }
        ConsumeSlot();
        try
        {
            auto token = SubmitCopies();
            m_Submitted = true;
            Release();
            return token;
        }
        catch (...)
        {
            Release(ReleaseReason::SubmissionFailed);
            throw;
        }
    }

    void IGraphicsContext::BeginOffscreen()
    {
        std::optional<SlotLease> local;
        if (!m_Slot)
            local.emplace(WaitForSlot());
        ConsumeSlot();
    }

    void IGraphicsContext::ConsumeSlot() noexcept
    {
        if (m_Slot)
        {
            m_Slot->m_Owner = nullptr;
            m_Slot = nullptr;
        }
    }

    std::optional<FrameLease> IGraphicsContext::Acquire()
    {
        return Acquire(WaitForSlot());
    }

    std::optional<FrameLease> IGraphicsContext::Acquire(SlotLease&& slot)
    {
        if (m_Slot != &slot)
            throw std::logic_error("Acquire requires this context's active slot");
        ConsumeSlot();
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
        if (m_Batching || m_List || m_Submitted)
            throw std::logic_error("Only one command list per frame is supported");
        if (!m_Lease)
        {
            BeginOffscreen();
        }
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

    bool IGraphicsContext::RecordParallel(ICommandList& primary, size_t passes,
                                          const std::function<void(ICommandList&, size_t, size_t)>& record)
    {
        if (passes < 2 || &primary != m_List || !TaskSystem::IsInitialized())
            return false;
        constexpr size_t MaxWorkers = 4;
        const size_t count = std::min(passes, MaxWorkers);
        try
        {
            primary.RequireRecording();
            auto group = PrepareParallel(count);
            if (!group.Record)
                return false;

            std::array<RenderStats, MaxWorkers> counters;
            std::array<JobToken, MaxWorkers> jobs;
            size_t scheduled = 0;
            std::exception_ptr failure;
            try
            {
                for (size_t lane = 0; lane < count; ++lane)
                {
                    jobs[lane] = TaskSystem::Submit([&, lane]
                    {
                        group.Record(lane, [&](ICommandList& list)
                        {
                            list.SetStats(counters[lane]);
                            list.Begin();
                            const size_t width = passes / count;
                            const size_t extra = passes % count;
                            const size_t begin = width * lane + std::min(lane, extra);
                            record(list, begin, begin + width + (lane < extra));
                            list.End();
                        });
                    }, Priority::Critical);
                    ++scheduled;
                }
            }
            catch (...)
            {
                // Scheduling itself may fail after earlier workers have started.
                failure = std::current_exception();
            }
            // Lane-local counters are stack scratch. Drain even after rejection or
            // exceptions before unwinding the group or invalidating any borrowed data.
            bool incomplete = false;
            using Milliseconds = std::chrono::duration<double, std::milli>;
            for (size_t lane = 0; lane < scheduled; ++lane)
            {
                const auto result = TaskSystem::Join(jobs[lane]);
                primary.Stats().RecordJoin(Milliseconds(result.JoinTime).count(),
                    Milliseconds(result.QueueDelay).count(), sizeof(counters) + sizeof(jobs));
                if (!failure && result.Error)
                    failure = result.Error;
                incomplete |= result.Status != JobStatus::Completed;
            }
            if (failure)
                std::rethrow_exception(failure);

            if (incomplete)
                throw std::runtime_error("Recording job rejected or cancelled");
            group.Append();
            for (size_t lane = 0; lane < count; ++lane)
                primary.Stats().MergeRecording(counters[lane]);
            return true;
        }
        catch (...)
        {
            Release();
            throw;
        }
    }

    void IGraphicsContext::RetainRecording(ICommandList& commands, Vector<Ref<void>> resources)
    {
        if (m_List != &commands)
            throw std::logic_error("Recording pins require this context's active command list");
        commands.RequireRecording();
        if (resources.empty())
            return;
        auto& pins = m_SlotResources[GetCurrentFrameIndex()];
        if (pins.empty())
            pins = std::move(resources);
        else
            pins.insert(pins.end(), std::make_move_iterator(resources.begin()), std::make_move_iterator(resources.end()));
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
            Release(ReleaseReason::SubmissionFailed);
            throw;
        }
    }

    Vector<QueueToken> IGraphicsContext::Submit(std::span<const CommandBatch> batches, Vector<Ref<void>> retained,
                                               bool presenting)
    {
        if (m_List || HasLease() != presenting || m_Batching || m_Submitted)
            throw std::logic_error("Invalid batch recording or drawable lease state");
        if (batches.empty())
            return {};
        const auto queues = Queues();
        for (size_t i = 0; i < batches.size(); ++i)
        {
            const auto& batch = batches[i];
            if (!batch.Record || (batch.PhysicalQueue != queues.Resolve(batch.Kind) && batch.PhysicalQueue != queues.Graphics))
                throw std::invalid_argument("Batch does not match this device's queue mapping");
            if ((batch.NeedsCompute || batch.Kind == QueueKind::Compute) && !SupportsCompute(batch.PhysicalQueue))
                throw std::logic_error("Compute is unavailable on the requested queue");
            for (auto wait : batch.Waits)
                if (wait.Producer >= i || batches[wait.Producer].PhysicalQueue == batch.PhysicalQueue || wait.Stages == RGStage::None)
                    throw std::invalid_argument("Invalid cross-queue batch dependency");
        }

        Vector<QueueToken> accepted;
        accepted.reserve(batches.size());
        if (!presenting)
            BeginOffscreen();
        else if (std::ranges::none_of(batches, [&](const auto& batch) { return batch.PhysicalQueue == queues.Graphics; }))
            throw std::logic_error("Presentation requires a graphics batch");
        m_SubmissionMs = 0;
        m_Batching = true;
        try
        {
            m_SlotResources[GetCurrentFrameIndex()] = std::move(retained);
            for (const auto& batch : batches)
            {
                auto token = SubmitBatch(batches, accepted);
                m_Submitted = true;
                if (!token.Value || token.Queue != batch.PhysicalQueue)
                    throw std::logic_error("Backend returned an invalid batch token");
                accepted.push_back(token);
                if (batch.Accepted)
                    batch.Accepted(token);
            }
        }
        catch (...)
        {
            if (!m_Submitted)
                m_SlotResources.erase(GetCurrentFrameIndex());
            Release();
            throw;
        }
        if (!presenting)
            Release();
        else
            m_Batching = false;
        return accepted;
    }

    void IGraphicsContext::Present(FrameLease&& frame)
    {
        if (m_Lease != &frame || !m_Submitted)
            throw std::logic_error("Present requires this context's submitted frame");
        try
        {
            PresentImage();
            Release(ReleaseReason::Presented);
        }
        catch (...)
        {
            Release();
            throw;
        }
    }

    void IGraphicsContext::Release(ReleaseReason reason) noexcept
    {
        if (m_List)
        {
            m_List->DiscardRecording();
            // A failed native submission may have queued a prefix. Keep its
            // resources until the next successful slot wait or device teardown.
            if (reason != ReleaseReason::SubmissionFailed)
                m_SlotResources.erase(GetCurrentFrameIndex());
            m_List->m_Owner = nullptr;
            m_List->m_State = ICommandList::State::Retired;
            m_List = nullptr;
        }
        ConsumeSlot();
        ReleaseFrame(reason == ReleaseReason::Presented);
        m_Batching = false;
        if (m_Lease)
        {
            m_Lease->m_Owner = nullptr;
            m_Lease->m_Image = nullptr;
            m_Lease = nullptr;
        }
        m_Submitted = false;
    }

	auto IGraphicsContext::Create(const ApplicationDescription& appDescription, void* windowHandle) -> Scope<IGraphicsContext>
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
