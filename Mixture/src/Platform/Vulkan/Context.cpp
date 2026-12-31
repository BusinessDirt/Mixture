#include "mxpch.hpp"
#include "Mixture/Core/Time.hpp"
#include "Mixture/Render/RenderStats.hpp"
#include "Platform/Vulkan/Resources/AllocationPolicy.hpp"
#include "Platform/Vulkan/Context.hpp"

#include "Mixture/Core/Application.hpp"
#include "Platform/Vulkan/Definitions.hpp"
#include "Platform/Vulkan/Instance.hpp"
#include "Platform/Vulkan/Surface.hpp"
#include "Platform/Vulkan/PhysicalDevice.hpp"
#include "Platform/Vulkan/Device.hpp"
#include "Platform/Vulkan/ResourcePolicy.hpp"
#include "Platform/Vulkan/Queue.hpp"
#include "Platform/Vulkan/Swapchain.hpp"

#include "Platform/Vulkan/Command/Buffers.hpp"
#include "Platform/Vulkan/Command/List.hpp"
#include "Platform/Vulkan/Command/Pool.hpp"

#include "Platform/Vulkan/Sync/Semaphores.hpp"

#include "Platform/Vulkan/Descriptors/LayoutCache.hpp"
#include "Platform/Vulkan/Descriptors/Allocator.hpp"

#include <GLFW/glfw3.h>
#include <algorithm>
#include <cstring>
#include <numeric>
#include <stdexcept>

namespace Mixture::Vulkan
{

    struct Context::StagingBuffer
    {
        VmaAllocator Allocator;
        VkBuffer Handle{};
        VmaAllocation Allocation{};
        std::byte* Mapped = nullptr;

        const size_t Bytes;
        StagingBuffer(VmaAllocator allocator, size_t bytes) : Allocator(allocator), Bytes(bytes)
        {
            VkBufferCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            info.size = bytes;
            info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            const auto policy = AllocationPolicy::Upload(true);
            VmaAllocationInfo allocation{};
            if (vmaCreateBuffer(allocator, &info, &policy, &Handle, &Allocation, &allocation) != VK_SUCCESS)
                throw std::runtime_error("Failed to allocate Vulkan staging memory");
            Mapped = static_cast<std::byte*>(allocation.pMappedData);
            if (!Mapped)
            {
                vmaDestroyBuffer(allocator, Handle, Allocation);
                throw std::runtime_error("Vulkan staging memory is not mapped");
            }
        }

        StagingBuffer(const StagingBuffer&) = delete;
        StagingBuffer& operator=(const StagingBuffer&) = delete;
        ~StagingBuffer() { vmaDestroyBuffer(Allocator, Handle, Allocation); }
    };

	static Context* s_Instance = nullptr;

	auto Context::Get() -> Context&
	{
		if (!s_Instance)
			throw std::logic_error("No Vulkan context exists");
		return *s_Instance;
	}

    struct Context::WorkerStorage
    {
        vk::UniqueCommandPool Pool;
        vk::CommandBuffer Secondary;
        DescriptorAllocator Descriptors;

        WorkerStorage(Device& device, uint32_t family)
            : Pool(device.GetHandle().createCommandPoolUnique(vk::CommandPoolCreateInfo({}, family))),
              Secondary(device.GetHandle().allocateCommandBuffers(
                  vk::CommandBufferAllocateInfo(*Pool, vk::CommandBufferLevel::eSecondary, 1)).front()),
              Descriptors(device, 128, {})
        {
        }
    };

    Context::Context(const ApplicationDescription& appDescription, void* windowHandle)
	{
		m_WindowHandle = windowHandle;
        s_Instance = this;
		try
		{
			m_Instance = CreateRef<Instance>(appDescription);
			m_Surface = CreateScope<Surface>(*m_Instance, windowHandle);
			m_PhysicalDevice = CreateRef<PhysicalDevice>(*m_Instance);
			m_Device = CreateRef<Device>(m_Instance, m_PhysicalDevice);
			m_Swapchain = CreateScope<Swapchain>(*m_PhysicalDevice, *m_Device, *m_Surface, appDescription.Width, appDescription.Height);

			QueueFamilyIndices indices = m_PhysicalDevice->GetQueueFamilies();
			m_GraphicsQueue = CreateScope<Queue>(*m_Device, indices.Graphics, MAX_FRAMES_IN_FLIGHT, "Graphics Queue");
			m_PresentQueue = CreateScope<Queue>(*m_Device, indices.Present, 0, "Present Queue");
			m_ComputeQueue = CreateScope<Queue>(*m_Device, indices.Compute, MAX_FRAMES_IN_FLIGHT, "Compute Queue", indices.Graphics);
            m_UploadQueue = CreateScope<Queue>(*m_Device, indices.Graphics, MAX_FRAMES_IN_FLIGHT, "Frame uploads");
			m_TransferQueue = CreateScope<Queue>(*m_Device, indices.Transfer, MAX_FRAMES_IN_FLIGHT, "Transfer Queue", indices.Graphics);

			const uint32_t imageCount = m_Swapchain->GetImageCount();
			m_ImageAvailableSemaphores = CreateScope<Semaphores>(*m_Device, MAX_FRAMES_IN_FLIGHT);
			m_RenderFinishedSemaphores = CreateScope<Semaphores>(*m_Device, imageCount);
			m_TransferFinishedSemaphores = CreateScope<Semaphores>(*m_Device, MAX_FRAMES_IN_FLIGHT);
			m_ComputeFinishedSemaphores = CreateScope<Semaphores>(*m_Device, MAX_FRAMES_IN_FLIGHT);

			m_DescriptorLayoutCache = CreateScope<DescriptorLayoutCache>(*m_Device);
			m_DescriptorAllocators = CreateScope<DescriptorAllocators>(*m_Device, MAX_FRAMES_IN_FLIGHT);
			OPAL_INFO("Core/Vulkan", "Vulkan Initialized.");
		}
		catch (...)
		{
			s_Instance = nullptr;
			throw;
		}
	}

	Context::~Context()
	{
        try
        {
            ConsumeAcquisition();
        }
        catch (const std::exception& error)
        {
            OPAL_ERROR("Core/Vulkan", "Unable to consume acquisition during teardown: {}", error.what());
        }
        try
        {
            m_Device->WaitForIdle();
        }
        catch (const std::exception& error)
        {
            OPAL_ERROR("Core/Vulkan", "Context teardown after idle failure: {}", error.what());
        }
        ClearSlotResources();
		s_Instance = nullptr;
	}

	auto Context::GetCurrentDescriptorAllocator() const -> DescriptorAllocator*
	{
		return m_DescriptorAllocators->Get(m_CurrentFrame);
	}

	auto Context::GetDescriptorLayoutCache() const -> DescriptorLayoutCache*
	{
		return m_DescriptorLayoutCache.get();
	}

    void Context::RecordTransfer(const PendingTransferUpload& upload)
    {
        const auto* staging = upload.Slice.Dedicated() ? upload.Lifetime.Dedicated.get() : m_StagingBuffer.get();
        upload.Record(m_ActiveTransferCommandBuffer, staging->Handle, upload.Slice.Offset());
    }

    void Context::EnqueueTransferUpload(RHI::ResourceId id, RHI::ResourceState layout,
                                        std::span<const std::byte> bytes, size_t texelBytes,
                                        Ref<void> destination, RecordUpload record)
    {
        if (!id || !destination || !record || !texelBytes || texelBytes > 16)
            throw std::invalid_argument("Invalid Vulkan transfer upload or texel size");
        // Don't share a noncoherent atom between CPU writes and GPU reads.
        // RGB formats additionally need a texel-aligned offset, even for 3/6/12-byte blocks.
        const auto atom = static_cast<size_t>(m_PhysicalDevice->GetProperties().limits.nonCoherentAtomSize);
        const auto alignment = std::lcm(std::max<size_t>(4, atom), texelBytes);
        auto slice = m_UploadArena.Reserve(bytes.size(), alignment);
        if (slice.Dedicated() && bytes.size() <= UploadCapacity)
        {
            m_UploadArena.Collect(*m_Device);
            slice = m_UploadArena.Reserve(bytes.size(), alignment);
        }

        id->UploadDestination = destination;
        UploadLifetime lifetime{std::move(destination), {}};
        if (slice.Dedicated())
        {
            // A small copy can spill too, due to alignment or a busy ring. Account
            // actual allocations including unsubmitted work and unfinished slots.
            size_t available = RHI::UploadArena::DedicatedCapacity;
            if (bytes.size() > available)
                throw std::length_error("Upload exceeds dedicated staging capacity");
            for (const auto& pending : m_PendingTransferUploads)
                if (pending.Lifetime.Dedicated)
                    available -= pending.Lifetime.Dedicated->Bytes;
            for (size_t i = 0; i < m_TransferLifetimes.size(); ++i)
            {
                if (m_Device->IsComplete(m_TransferUses[i]))
                    m_TransferLifetimes[i].clear();
                for (const auto& pin : m_TransferLifetimes[i])
                    if (pin.Dedicated)
                        available -= pin.Dedicated->Bytes;
            }
            if (bytes.size() > available)
                throw RHI::UploadBusy();
            lifetime.Dedicated = CreateRef<StagingBuffer>(m_Device->GetAllocator(), bytes.size());
        }
        else if (!m_StagingBuffer)
            m_StagingBuffer = CreateScope<StagingBuffer>(m_Device->GetAllocator(), UploadCapacity);
        auto& staging = slice.Dedicated() ? *lifetime.Dedicated : *m_StagingBuffer;
        std::memcpy(staging.Mapped + slice.Offset(), bytes.data(), bytes.size());
        if (vmaFlushAllocation(staging.Allocator, staging.Allocation, slice.Offset(), bytes.size()) != VK_SUCCESS)
            throw std::runtime_error("Failed to flush Vulkan staging memory");
        RenderStats::RecordStaging(bytes.size());

        // Abandoning a list must preserve reservations for replay.
        m_PendingTransferUploads.push_back({std::move(record), std::move(slice), std::move(lifetime), std::move(id), layout});
        if (m_ActiveTransferCommandBuffer)
        {
            RecordTransfer(m_PendingTransferUploads.back());
            ++m_RecordedUploadCount;
            m_QueueActivity[m_CurrentFrame].Transfer = true;
        }
    }

    void Context::FlushUploads()
    {
        if (HasLease())
            throw std::logic_error("Offscreen upload submission requires an idle context");
        if (m_PendingTransferUploads.empty())
            return;
        // Use the regular offscreen path so cleanup and replay follow the same
        // slot and failure rules. This submits the uploads without waiting idle.
        auto list = GetCommandBuffer();
        list->Begin();
        list->End();
        Submit(*list);
    }

    RHI::QueueToken Context::FlushFrameUploads()
    {
        if (!HasLease() || m_RecordedUploadCount)
            throw std::logic_error("Frame uploads require an unrecorded drawable");
        if (m_PendingTransferUploads.empty())
            return {};
        return SubmitCopies();
    }

    RHI::QueueToken Context::SubmitCopies()
    try
    {
        if (m_SubmissionFailed)
            throw std::runtime_error("Vulkan submission failed. Recreate the context before recording");
        // Uploads use the graphics queue. The first graph batch on that
        // queue follows this submission, including any ownership releases.
        auto buffer = m_UploadQueue->GetBuffer(m_CurrentFrame);
        buffer.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
        BeginTransferUploads(buffer);
        EndTransferUploads();
        buffer.end();
        return SubmitUploads({});
    }
    catch (...)
    {
        // The publisher rejects this batch. Preserve its native pins for teardown
        // but never let a subsequent graph or frame replay the rejected copies.
        m_SubmissionFailed = true;
        throw;
    }

    RHI::QueueToken Context::SubmitUploads(Vector<vk::Semaphore> signals)
    {
        auto& lifetimes = m_TransferLifetimes[m_CurrentFrame];
        lifetimes.reserve(m_RecordedUploadCount);
        const auto token = m_UploadQueue->Submit(m_CurrentFrame, std::move(signals));
        m_Batches[m_CurrentFrame].Pending.Include(token);
        m_TransferUses[m_CurrentFrame].Include(token);
        for (size_t i = 0; i < m_RecordedUploadCount; ++i)
        {
            auto& upload = m_PendingTransferUploads[i];
            const auto stages = upload.Layout == RHI::ResourceState::CopyDest ? RGStage::Transfer : RGStage::AllCommands;
            RHI::ResourceHistory::Export(upload.Identity, {upload.Layout, stages, RGAccess::Write, token.Queue}, token);
            upload.Slice.Submit(token);
            lifetimes.push_back(std::move(upload.Lifetime));
        }
        m_PendingTransferUploads.erase(m_PendingTransferUploads.begin(), m_PendingTransferUploads.begin() + m_RecordedUploadCount);
        return token;
    }

    void Context::BeginTransferUploads(vk::CommandBuffer commandBuffer)
    {
        m_ActiveTransferCommandBuffer = commandBuffer;
        for (auto& upload : m_PendingTransferUploads)
            RecordTransfer(upload);
        m_RecordedUploadCount = m_PendingTransferUploads.size();
        m_QueueActivity[m_CurrentFrame].Transfer = m_RecordedUploadCount != 0;
    }

	void Context::EndTransferUploads()
	{
		m_ActiveTransferCommandBuffer = nullptr;
	}

	auto Context::GetSwapchainWidth() const -> uint32_t
	{
		return m_Swapchain->GetExtent().width;
	}

	auto Context::GetSwapchainHeight() const -> uint32_t
	{
		return m_Swapchain->GetExtent().height;
	}

	auto Context::GetDevice() const -> RHI::IGraphicsDevice&
	{
		return *m_Device;
	}

	void Context::OnResize(uint32_t width, uint32_t height)
	{
        if (HasLease())
            m_NeedsRecreate = true;
        else
            RecreateSwapchain(width, height);
	}

	auto Context::RecreateSwapchain(uint32_t width, uint32_t height) -> bool
	{
		if (!m_Swapchain || width == 0 || height == 0)
			return false;
        ConsumeAcquisition();
        m_Device->WaitForIdle();
        m_Swapchain->Recreate(width, height);
        m_NeedsRecreate = false;
		m_RenderFinishedSemaphores = CreateScope<Semaphores>(*m_Device, m_Swapchain->GetImageCount());
		OPAL_LOG_DEBUG("Core/Vulkan", "Swapchain Resized to {} x {}", width, height);
		return true;
	}

	auto Context::RecreateSwapchainFromWindow() -> bool
	{
		int width = 0;
		int height = 0;
		glfwGetFramebufferSize(static_cast<GLFWwindow*>(m_WindowHandle), &width, &height);
		if (width <= 0 || height <= 0)
			return false;
		return RecreateSwapchain(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
	}

    void Context::ConsumeAcquisition()
    {
        if (!m_AcquirePending)
            return;
        // The WSI signal may still be pending even when all queues are idle.
        // Drain it explicitly before destroying or reusing the binary semaphore.
        vk::SubmitInfo drain;
        const auto available = m_ImageAvailableSemaphores->Get(m_AcquireSlot);
        const vk::PipelineStageFlags stage = vk::PipelineStageFlagBits::eAllCommands;
        drain.setWaitSemaphores(available);
        drain.setWaitDstStageMask(stage);
        const auto token = m_Device->Submit(m_GraphicsQueue->GetHandle(), drain);
        m_AcquirePending = false;
        m_InFlight[m_AcquireSlot] = token;
    }

    bool Context::SlotReady()
    {
        if (m_SubmissionFailed)
            throw std::runtime_error("Vulkan submission failed. Recreate the context before recording");
        ConsumeAcquisition();
        auto pending = m_Batches[m_CurrentFrame].Pending;
        pending.Include(m_InFlight[m_CurrentFrame]);
        return m_Device->IsComplete(pending);
    }

    void Context::PrepareSlot()
    {
        m_Batches[m_CurrentFrame] = {};
        m_NextWorker = 0;
        m_TransferLifetimes[m_CurrentFrame].clear();
        m_TransferUses[m_CurrentFrame] = {};
        m_UploadArena.Collect(*m_Device);

		m_DescriptorAllocators->Get(m_CurrentFrame)->ResetPools();

		m_GraphicsQueue->ResetBuffer(m_CurrentFrame);
		m_UploadQueue->ResetBuffer(m_CurrentFrame);
		m_ComputeQueue->ResetBuffer(m_CurrentFrame);
		m_QueueActivity[m_CurrentFrame] = {};

		m_IsFrameStarted = true;
    }

    RHI::ITexture* Context::AcquireImage()
    {
        if (m_NeedsRecreate && !RecreateSwapchainFromWindow())
            return nullptr;
        if (!m_Swapchain->AcquireNextImage(&m_ImageIndex, m_ImageAvailableSemaphores->Get(m_CurrentFrame), m_NeedsRecreate))
            return nullptr;
        m_AcquireSlot = m_CurrentFrame;
        m_AcquirePending = true;
        return m_Swapchain->GetTexture(m_ImageIndex);
    }

    QueueMapping Context::Queues() const
    {
        // Device::Submit uses the same sorted, deduplicated family order.
        const auto families = CollectQueueFamilyIndices(m_PhysicalDevice->GetQueueFamilies());
        auto index = [&](const Queue& queue)
        {
            return static_cast<uint32_t>(std::find(families.begin(), families.end(), queue.GetFamilyIndex()) - families.begin());
        };
        return {index(*m_GraphicsQueue), index(*m_ComputeQueue), index(*m_TransferQueue)};
    }

    Queue& Context::PhysicalQueue(uint32_t index) const
    {
        const auto queues = Queues();
        if (index == queues.Graphics) return *m_GraphicsQueue;
        if (index == queues.Compute) return *m_ComputeQueue;
        if (index == queues.Transfer) return *m_TransferQueue;
        throw std::invalid_argument("Unknown Vulkan command queue");
    }

    bool Context::SupportsCompute(uint32_t queue) const
    {
        const auto family = PhysicalQueue(queue).GetFamilyIndex();
        const auto properties = m_PhysicalDevice->GetHandle().getQueueFamilyProperties();
        return static_cast<bool>(properties.at(family).queueFlags & vk::QueueFlagBits::eCompute);
    }

    RHI::QueueToken Context::SubmitBatch(std::span<const RHI::CommandBatch> batches,
                                         std::span<const RHI::QueueToken> accepted)
    {
        auto& slot = m_Batches[m_CurrentFrame];
        const size_t index = accepted.size();
        if (index == 0)
        {
            // Binary semaphores have a single consumer. Allocate a distinct
            // signal for each edge before submitting any of its producers.
            for (size_t consumer = 0; consumer < batches.size(); ++consumer)
                for (const auto& wait : batches[consumer].Waits)
                    slot.Edges.push_back({wait.Producer, consumer, BatchStages(wait.Stages),
                                          m_Device->GetHandle().createSemaphoreUnique({})});
        }

        const auto& batch = batches[index];
        auto& queue = PhysicalQueue(batch.PhysicalQueue);
        const vk::CommandBufferAllocateInfo allocation(queue.GetPool().GetHandle(), vk::CommandBufferLevel::ePrimary, 1);
        auto commands = m_Device->GetHandle().allocateCommandBuffersUnique(allocation);
        const auto buffer = *commands.front();
        slot.Buffers.push_back(std::move(commands.front()));
        FrameCommandContext frame{};
        frame.graphicsCommandBuffer = buffer;
        frame.PhysicalQueue = batch.PhysicalQueue;
        const auto graphics = Queues().Graphics;
        const bool drawable = HasLease() && batch.PhysicalQueue == graphics;
        frame.BeginDrawable = drawable && m_AcquirePending;
        frame.EndDrawable = drawable && std::ranges::none_of(batches.subspan(index + 1),
            [graphics](const auto& next) { return next.PhysicalQueue == graphics; });
        CommandList list(frame, drawable ? m_Swapchain->GetImages()[m_ImageIndex] : vk::Image{});
        list.Begin();
        batch.Record(list);
        list.End();

        Vector<vk::Semaphore> signals, waits;
        Vector<vk::PipelineStageFlags> stages;
        if (frame.BeginDrawable)
        {
            waits.push_back(m_ImageAvailableSemaphores->Get(m_CurrentFrame));
            stages.push_back(vk::PipelineStageFlagBits::eColorAttachmentOutput);
        }
        if (frame.EndDrawable)
            signals.push_back(m_RenderFinishedSemaphores->Get(m_ImageIndex));
        for (const auto& edge : slot.Edges)
        {
            if (edge.Producer == index)
                signals.push_back(*edge.Semaphore);
            if (edge.Consumer == index)
            {
                if (accepted[edge.Producer].Queue != batches[edge.Producer].PhysicalQueue)
                    throw std::logic_error("Unresolved batch predecessor");
                waits.push_back(*edge.Semaphore);
                // Legacy queue-family acquire operations execute at ALL_COMMANDS.
                stages.push_back(edge.Stages | vk::PipelineStageFlagBits::eAllCommands);
            }
        }
        vk::SubmitInfo submit;
        submit.setCommandBuffers(buffer).setSignalSemaphores(signals).setWaitSemaphores(waits).setWaitDstStageMask(stages);
        Timer submitTimer;
        const auto token = m_Device->Submit(queue.GetHandle(), submit);
        m_SubmissionMs += submitTimer.ElapsedMillis();
        if (frame.BeginDrawable)
            m_AcquirePending = false;
        slot.Pending.Include(token);
        return token;
    }

    RHI::QueueToken Context::SubmitList(bool presenting)
    try
    {
        Timer submitTimer;
        const auto plan = BuildFrameSubmissionPlan(m_QueueActivity[m_CurrentFrame]);
        if (plan.SubmitTransfer)
        {
            SubmitUploads({m_TransferFinishedSemaphores->Get(m_CurrentFrame)});
        }
        if (plan.SubmitCompute)
            m_Batches[m_CurrentFrame].Pending.Include(
                m_ComputeQueue->Submit(m_CurrentFrame, {m_ComputeFinishedSemaphores->Get(m_CurrentFrame)}));

        Vector<vk::Semaphore> signals;
        Vector<vk::Semaphore> waitSemaphores;
        Vector<vk::PipelineStageFlags> waitStages;
        if (presenting)
        {
            waitSemaphores.push_back(m_ImageAvailableSemaphores->Get(m_CurrentFrame));
            waitStages.push_back(vk::PipelineStageFlagBits::eColorAttachmentOutput);
            signals.push_back(m_RenderFinishedSemaphores->Get(m_ImageIndex));
        }
		if (plan.WaitForTransfer)
		{
			waitSemaphores.push_back(m_TransferFinishedSemaphores->Get(m_CurrentFrame));
			waitStages.emplace_back(vk::PipelineStageFlagBits::eAllCommands);
		}
		if (plan.WaitForCompute)
		{
			waitSemaphores.push_back(m_ComputeFinishedSemaphores->Get(m_CurrentFrame));
			waitStages.emplace_back(vk::PipelineStageFlagBits::eVertexInput);
		}

        m_InFlight[m_CurrentFrame] = m_GraphicsQueue->Submit(
            m_CurrentFrame, std::move(signals), std::move(waitSemaphores), std::move(waitStages));
        m_AcquirePending = false;
        m_IsFrameStarted = false;
        m_SubmissionMs = submitTimer.ElapsedMillis();
        return m_InFlight[m_CurrentFrame];
    }
    catch (...)
    {
        // A transfer or compute submission may already own slot memory. Only
        // teardown can safely drain those queues after a partial failure.
        m_SubmissionFailed = true;
        throw;
    }

    void Context::PresentImage()
    {
        if (!m_Swapchain->Present(m_ImageIndex, m_RenderFinishedSemaphores->Get(m_ImageIndex), m_PresentQueue->GetHandle()))
            m_NeedsRecreate = true;
    }

    void Context::ReleaseFrame(bool presented) noexcept
    {
        if (HasLease() && !presented)
            m_NeedsRecreate = true;
        if (WasSubmitted())
            m_CurrentFrame = (m_CurrentFrame + 1) % MAX_FRAMES_IN_FLIGHT;
        m_IsFrameStarted = false;
        m_RecordedUploadCount = 0;
        EndTransferUploads();
    }

    Context::RecordingGroup Context::PrepareParallel(size_t count)
    {
        // Each secondary contains whole rendering scopes. No worker inherits an
        // active render pass or touches the primary descriptor allocator.
        // Bound the per-slot high water mark even on heavily interleaved graphs.
        if (m_NextWorker + count > 32)
            return {};
        auto& workers = m_Workers[m_CurrentFrame];
        const auto first = m_NextWorker;
        const auto graphics = Queues().Graphics;
        Vector<vk::CommandBuffer> buffers;
        buffers.reserve(count);
        for (size_t lane = 0; lane < count; ++lane)
        {
            if (m_NextWorker == workers.size())
                workers.push_back(CreateScope<WorkerStorage>(*m_Device, m_GraphicsQueue->GetFamilyIndex()));
            auto& storage = *workers.at(m_NextWorker++);
            m_Device->GetHandle().resetCommandPool(*storage.Pool);
            storage.Descriptors.ResetPools();
            buffers.push_back(storage.Secondary);
        }
        return {
            [&workers, first, graphics](size_t lane, const RecordCommands& record)
            {
                auto& storage = *workers.at(first + lane);
                FrameCommandContext frame{};
                frame.graphicsCommandBuffer = storage.Secondary;
                frame.PhysicalQueue = graphics;
                frame.WorkerDescriptors = &storage.Descriptors;
                CommandList list(frame, {});
                record(list);
            },
            [this, buffers = std::move(buffers)]
            {
                static_cast<CommandList&>(PrimaryList()).AppendWorkers(buffers);
            }};
    }

    auto Context::CreateList() -> Scope<RHI::ICommandList>
    {
		return CreateScope<CommandList>(
			FrameCommandContext{
				.graphicsCommandBuffer = m_GraphicsQueue->GetBuffer(m_CurrentFrame),
				.transferCommandBuffer = m_UploadQueue->GetBuffer(m_CurrentFrame),
				.computeCommandBuffer = m_ComputeQueue->GetBuffer(m_CurrentFrame),
				.Activity = &m_QueueActivity[m_CurrentFrame],
			},
			HasLease() ? m_Swapchain->GetImages()[m_ImageIndex] : vk::Image{});
	}
} // namespace Mixture::Vulkan
