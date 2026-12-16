#pragma once

/**
 * @file Context.hpp
 * @brief Vulkan implementation of the Graphics Context.
 */

#include "Mixture/Render/RHI/RHI.hpp"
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

    class Fences;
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

        RHI::GraphicsAPI GetAPI() const override { return RHI::GraphicsAPI::Vulkan; }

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
         * @brief Begins the frame and acquires the next image.
         *
         * @return RHI::ITexture* The backbuffer texture.
         */
        RHI::ITexture* BeginFrame() override;

        /**
         * @brief Ends the frame and presents the image.
         */
        void EndFrame() override;

        /**
         * @brief Gets a command buffer for the current frame.
         *
         * @return Scope<RHI::ICommandList> The command buffer.
         */
        Scope<RHI::ICommandList> GetCommandBuffer() override;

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
        Instance& GetInstance() const { return *m_Instance; }

        /**
         * @brief Gets the Vulkan Window Surface.
         *
         * @return Ref<Surface> Reference to the window surface wrapper.
         */
        Surface& GetSurface() const { return *m_Surface; }

        /**
         * @brief Gets the Vulkan physical device.
         *
         * @return Ref<PhysicalDevice> Reference to the physical device wrapper.
         */
        PhysicalDevice& GetPhysicalDevice() const { return *m_PhysicalDevice; }

        /**
         * @brief Gets the Vulkan logical device.
         *
         * @return Ref<Device> Reference to the device wrapper.
         */
        Device& GetLogicalDevice() const { return *m_Device; }

        /**
         * @brief Gets the Vulkan swapchain.
         *
         * @return Ref<Swapchain> Reference to the swapchain wrapper.
         */
        Swapchain& GetSwapchain() const { return *m_Swapchain; }

        /**
         * @brief Gets the graphics queue.
         *
         * @return vk::Queue The graphics queue.
         */
		Queue& GetGraphicsQueue() const { return *m_GraphicsQueue; }

        /**
         * @brief Gets the transfer queue.
         *
         * @return vk::Queue The transfer queue.
         */
		Queue& GetTransferQueue() const { return *m_TransferQueue; }

        /**
         * @brief Gets the present queue.
         *
         * @return vk::Queue The present queue.
         */
		Queue& GetPresentQueue() const { return *m_PresentQueue; }

        /**
         * @brief Gets the compute queue.
         *
         * @return vk::Queue The compute queue.
         */
		Queue& GetComputeQueue() const { return *m_ComputeQueue; }

        std::optional<uint32_t> CompletedFrameSlot() const override
        {
            if (!m_IsFrameStarted) return std::nullopt;
            return m_CurrentFrame;
        }

        uint32_t GetCurrentFrameIndex() const override { return m_CurrentFrame; }

        DescriptorAllocator* GetCurrentDescriptorAllocator() const;
        DescriptorLayoutCache* GetDescriptorLayoutCache() const;

        /** Queues a transfer copy for the active frame, or the next frame if none is recording. */
        void EnqueueTransferUpload(std::function<void(vk::CommandBuffer)> record, std::function<void()> cleanup);
        void BeginTransferUploads(vk::CommandBuffer commandBuffer);
        void EndTransferUploads();

        /**
         * @brief Gets the singleton context instance.
         *
         * @return Context& Reference to the context.
         */
        static Context& Get();
    private:
        bool RecreateSwapchain(uint32_t width, uint32_t height);
        bool RecreateSwapchainFromWindow();

        Ref<Instance> m_Instance;
        Scope<Surface> m_Surface;
        Ref<PhysicalDevice> m_PhysicalDevice;
        Ref<Device> m_Device;
        Scope<Swapchain> m_Swapchain;

        Scope<Queue> m_GraphicsQueue;
        Scope<Queue> m_TransferQueue;
		Scope<Queue> m_PresentQueue;
		Scope<Queue> m_ComputeQueue;

        Scope<Semaphores> m_ImageAvailableSemaphores;
        Scope<Semaphores> m_RenderFinishedSemaphores;
        Scope<Semaphores> m_TransferFinishedSemaphores;
        Scope<Semaphores> m_ComputeFinishedSemaphores;
        Scope<Fences> m_InFlightFences;

        Scope<DescriptorAllocators> m_DescriptorAllocators;
        Scope<DescriptorLayoutCache> m_DescriptorLayoutCache;

        uint32_t m_CurrentFrame = 0;
        uint32_t m_ImageIndex = 0;
        bool m_IsFrameStarted = false;
        std::array<FrameQueueActivity, 2> m_QueueActivity{};
        struct PendingTransferUpload
        {
            std::function<void(vk::CommandBuffer)> Record;
            std::function<void()> Cleanup;
        };
        Vector<PendingTransferUpload> m_PendingTransferUploads;
        std::array<Vector<std::function<void()>>, 2> m_TransferCleanups;
        vk::CommandBuffer m_ActiveTransferCommandBuffer;
    };
}
