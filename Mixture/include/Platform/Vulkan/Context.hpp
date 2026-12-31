#pragma once

/**
 * @file Context.hpp
 * @brief Vulkan implementation of the Graphics Context.
 */

#include "Mixture/Render/RHI/RHI.hpp"
#include "Mixture/Render/RHI/UploadArena.hpp"
#include <span>
#include "Platform/Vulkan/Definitions.hpp"
#include "Platform/Vulkan/FrameSubmission.hpp"

#include <vector>
#include <optional>
#include <array>
#include <functional>

namespace Mixture::Vulkan
{
	class Instance;
	class Surface;
	class PhysicalDevice;
	class Device;
	class Swapchain;

	class Queue;

	class CommandBuffers;
	class CommandList;
	class CommandPool;

	class Semaphores;

	class DescriptorLayoutCache;
	class DescriptorAllocators;
	class DescriptorAllocator;

	/**
	 * @brief Vulkan implementation of the Graphics Context.
	 *
	 * Manages the Vulkan instance, physical device, and logical device.
	 */
	class Context : public RHI::IGraphicsContext
	{
	public:
		/**
		 * @brief Constructor.
		 *
		 * @param appDescription Description of the application.
		 */
		Context(const ApplicationDescription& appDescription, void* windowHandle);
		~Context();

		RHI::GraphicsAPI GetAPI() const override
		{
			return RHI::GraphicsAPI::Vulkan;
		}

		/**
		 * @brief Gets the Vulkan Device implementation.
		 *
		 * @return RHI::IGraphicsDevice& The device.
		 */
		RHI::IGraphicsDevice& GetDevice() const override;

		/**
		 * @brief Handles window resize events.
		 *
		 * @param width New width.
		 * @param height New height.
		 */
		void OnResize(uint32_t width, uint32_t height) override;

		/**
		 * @brief Gets the swapchain width.
		 *
		 * @return uint32_t The width.
		 */
		uint32_t GetSwapchainWidth() const override;

		/**
		 * @brief Gets the swapchain height.
		 *
		 * @return uint32_t The height.
		 */
		uint32_t GetSwapchainHeight() const override;

		/**
		 * @brief Gets the Vulkan instance.
		 *
		 * @return Ref<Instance> Reference to the instance wrapper.
		 */
		Instance& GetInstance() const
		{
			return *m_Instance;
		}

		/**
		 * @brief Gets the Vulkan Window Surface.
		 *
		 * @return Ref<Surface> Reference to the window surface wrapper.
		 */
		Surface& GetSurface() const
		{
			return *m_Surface;
		}

		/**
		 * @brief Gets the Vulkan physical device.
		 *
		 * @return Ref<PhysicalDevice> Reference to the physical device wrapper.
		 */
		PhysicalDevice& GetPhysicalDevice() const
		{
			return *m_PhysicalDevice;
		}

		/**
		 * @brief Gets the Vulkan logical device.
		 *
		 * @return Ref<Device> Reference to the device wrapper.
		 */
		Device& GetLogicalDevice() const
		{
			return *m_Device;
		}

		/**
		 * @brief Gets the Vulkan swapchain.
		 *
		 * @return Ref<Swapchain> Reference to the swapchain wrapper.
		 */
		Swapchain& GetSwapchain() const
		{
			return *m_Swapchain;
		}

		/**
		 * @brief Gets the graphics queue.
		 *
		 * @return vk::Queue The graphics queue.
		 */
		Queue& GetGraphicsQueue() const
		{
			return *m_GraphicsQueue;
		}

		/**
		 * @brief Gets the transfer queue.
		 *
		 * @return vk::Queue The transfer queue.
		 */
		Queue& GetTransferQueue() const
		{
			return *m_TransferQueue;
		}

		/**
		 * @brief Gets the present queue.
		 *
		 * @return vk::Queue The present queue.
		 */
		Queue& GetPresentQueue() const
		{
			return *m_PresentQueue;
		}

		/**
		 * @brief Gets the compute queue.
		 *
		 * @return vk::Queue The compute queue.
		 */
		Queue& GetComputeQueue() const
		{
			return *m_ComputeQueue;
		}

		std::optional<uint32_t> CompletedFrameSlot() const override
		{
			if (!m_IsFrameStarted)
				return std::nullopt;
			return m_CurrentFrame;
		}

		uint32_t GetCurrentFrameIndex() const override
		{
			return m_CurrentFrame;
		}

		DescriptorAllocator* GetCurrentDescriptorAllocator() const;
		DescriptorLayoutCache* GetDescriptorLayoutCache() const;

        /** Copy bytes immediately. Keep the destination and reservation alive
         * through command recording retries and successful submission.
         */
        using RecordUpload = std::function<void(vk::CommandBuffer, vk::Buffer, vk::DeviceSize)>;
        void EnqueueTransferUpload(RHI::ResourceId id, RHI::ResourceState layout,
                                   std::span<const std::byte> bytes, size_t texelBytes,
                                   Ref<void> destination, RecordUpload record);
		void BeginTransferUploads(vk::CommandBuffer commandBuffer);
		void EndTransferUploads();

		/**
		 * @brief Gets the singleton context instance.
		 *
		 * @return Context& Reference to the context.
		 */
		static Context& Get();

        void FlushUploads() override;
        RHI::QueueToken FlushFrameUploads() override;
        QueueMapping Queues() const override;
        Queue& PhysicalQueue(uint32_t index) const;
        bool SupportsCompute(uint32_t queue) const override;
    private:
        struct WorkerStorage;
        RecordingGroup PrepareParallel(size_t count) override;
        RHI::QueueToken SubmitBatch(std::span<const RHI::CommandBatch> batches, std::span<const RHI::QueueToken> accepted) override;
        bool SlotReady() override;
        void PrepareSlot() override;
        RHI::ITexture* AcquireImage() override;
        Scope<RHI::ICommandList> CreateList() override;
        RHI::QueueToken SubmitList(bool presenting) override;
        void PresentImage() override;
        void ReleaseFrame(bool presented) noexcept override;

        static constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;

		bool RecreateSwapchain(uint32_t width, uint32_t height);
        void ConsumeAcquisition();
		bool RecreateSwapchainFromWindow();

		Ref<Instance> m_Instance;
		Scope<Surface> m_Surface;
		Ref<PhysicalDevice> m_PhysicalDevice;
		Ref<Device> m_Device;
		Scope<Swapchain> m_Swapchain;

		Scope<Queue> m_GraphicsQueue;
        // Legacy uploads lack explicit ownership transitions. Keep them on
        // the graphics family using an independent recording pool.
        Scope<Queue> m_UploadQueue;
		Scope<Queue> m_TransferQueue;
		Scope<Queue> m_PresentQueue;
		Scope<Queue> m_ComputeQueue;

		Scope<Semaphores> m_ImageAvailableSemaphores;
		Scope<Semaphores> m_RenderFinishedSemaphores;
		Scope<Semaphores> m_TransferFinishedSemaphores;
		Scope<Semaphores> m_ComputeFinishedSemaphores;
        struct BatchSlot
        {
            struct Edge
            {
                size_t Producer;
                size_t Consumer;
                vk::PipelineStageFlags Stages;
                vk::UniqueSemaphore Semaphore;
            };
            Vector<Edge> Edges;
            Vector<vk::UniqueCommandBuffer> Buffers;
            RHI::CompletionSet Pending;
        };
        std::array<BatchSlot, MAX_FRAMES_IN_FLIGHT> m_Batches;
        std::array<Vector<Scope<WorkerStorage>>, MAX_FRAMES_IN_FLIGHT> m_Workers;
        size_t m_NextWorker = 0;
        std::array<RHI::QueueToken, MAX_FRAMES_IN_FLIGHT> m_InFlight{};

		Scope<DescriptorAllocators> m_DescriptorAllocators;
		Scope<DescriptorLayoutCache> m_DescriptorLayoutCache;

		uint32_t m_CurrentFrame = 0;
		uint32_t m_ImageIndex = 0;
        void* m_WindowHandle = nullptr; // GLFW window outlives this context.
        bool m_NeedsRecreate = false;
        bool m_AcquirePending = false;
        uint32_t m_AcquireSlot = 0;
        bool m_SubmissionFailed = false;
        size_t m_RecordedUploadCount = 0;
		bool m_IsFrameStarted = false;
		std::array<FrameQueueActivity, MAX_FRAMES_IN_FLIGHT> m_QueueActivity{};

        struct StagingBuffer;
        struct UploadLifetime
        {
            Ref<void> Destination;
            Ref<StagingBuffer> Dedicated;
        };

        struct PendingTransferUpload
        {
            RecordUpload Record;
            RHI::UploadSlice Slice;
            UploadLifetime Lifetime;
            RHI::ResourceId Identity;
            RHI::ResourceState Layout;
        };

        bool HasPendingCopies() const override { return !m_PendingTransferUploads.empty(); }
        RHI::QueueToken SubmitCopies() override;
        RHI::QueueToken SubmitUploads(Vector<vk::Semaphore> signals);
        void RecordTransfer(const PendingTransferUpload& upload);
        static constexpr size_t UploadCapacity = RHI::UploadArena::DefaultCapacity;
        RHI::UploadArena m_UploadArena{UploadCapacity};
        Scope<StagingBuffer> m_StagingBuffer;
        Vector<PendingTransferUpload> m_PendingTransferUploads;
        std::array<Vector<UploadLifetime>, MAX_FRAMES_IN_FLIGHT> m_TransferLifetimes;
        std::array<RHI::CompletionSet, MAX_FRAMES_IN_FLIGHT> m_TransferUses;
		vk::CommandBuffer m_ActiveTransferCommandBuffer;
	};
} // namespace Mixture::Vulkan
