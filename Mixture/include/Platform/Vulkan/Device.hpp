#pragma once

/**
 * @file Device.hpp
 * @brief Vulkan logical device wrapper.
 */

#include "Platform/Vulkan/Definitions.hpp"
#include "Platform/Vulkan/Instance.hpp"
#include "Platform/Vulkan/PhysicalDevice.hpp"

#include "Mixture/Render/RHI/IGraphicsDevice.hpp"

#include <vma/vk_mem_alloc.h>
#include <mutex>
#include <vector>

namespace Mixture::Tests { class VulkanGraphicsTests; }

namespace Mixture::Vulkan
{
	/**
	 * @brief Wrapper around a Vulkan logical device.
	 */
	class Device : public RHI::IGraphicsDevice, public std::enable_shared_from_this<Device>
	{
	public:
        bool SupportsMaterialIndexing() const override;
		/**
		 * @brief Constructor.
		 *
		 * @param instance The vulkan instance
		 * @param physicalDevice The physical device to create the logical device from.
		 */
		Device(Ref<Instance> instance, Ref<PhysicalDevice> physicalDevice);
		~Device();

		/**
		 * @brief Gets the Vulkan device handle.
		 *
		 * @return vk::Device The raw handle.
		 */
		vk::Device GetHandle() const
		{
			return m_Device;
		}

		/**
		 * @brief Gets the handle of the Vulkan Memory Allocator.
		 *
		 * @return VmaAllocator The vulkan handle of the allocator.
		 */
		VmaAllocator GetAllocator() const
		{
			return m_Allocator;
		}

		/** @brief Gets the physical device retained by this logical device. */
		PhysicalDevice& GetPhysicalDevice() const
		{
			return *m_PhysicalDevice;
		}

        /** Serialize native submissions, including legacy upload workers sharing this queue. */
        RHI::QueueToken Submit(vk::Queue queue, const vk::SubmitInfo& submitInfo);

        /** Serialize presentation against submissions to the same physical queue. */
        vk::Result Present(vk::Queue queue, const vk::PresentInfoKHR& info);

        /** Wait for a token issued by this device. Throws on device loss. */
        void Wait(RHI::QueueToken token);
        bool HasSubmitted(RHI::QueueToken token) const override
        {
            std::lock_guard lock(m_QueueMutex);
            return m_Completion.HasSubmitted(token);
        }

        bool IsComplete(const RHI::CompletionSet& uses) const override;

		/**
		 * @brief Creates a Vulkan shader module.
		 *
		 * @param data Pointer to the shader bytecode.
		 * @param size Size of the bytecode in bytes.
		 * @param stage The shader stage.
		 * @param identity Stable logical identity and code version.
		 * @return Ref<RHI::IShader> The created shader.
		 */
		Ref<RHI::IShader> CreateShader(const void* data, size_t size, RHI::ShaderStage stage,
									   RHI::ShaderIdentity identity, const ShaderReflectionData& reflection) override;

		/**
		 * @brief Creates a Vulkan buffer.
		 *
		 * @param desc The buffer description.
		 * @param initialData Optional pointer to data to upload.
		 * @return Ref<RHI::IBuffer> The created buffer.
		 */
		Ref<RHI::IBuffer> CreateBuffer(const RHI::BufferDesc& desc,
									   std::span<const std::byte> initialData = {}) override;

        Ref<ColorRegion> CreateColorRegion(const RHI::TextureDesc& desc, size_t count) override;
        bool SupportsColorImageReuse() const override { return true; }

		/**
		 * @brief Creates a Vulkan texture.
		 *
		 * @param desc The texture description.
		 * @param initialData Optional pointer to raw pixel data.
		 * @return Ref<RHI::ITexture> The created texture.
		 */
		uint32_t AttachmentSamples(RHI::Format format) const override;
		Ref<RHI::ITexture> CreateTexture(const RHI::TextureDesc& desc,
										 std::span<const std::byte> initialData = {}) override;

		/**
		 * @brief Creates a Vulkan pipeline.
		 *
		 * @param desc The pipeline description.
		 * @return Ref<RHI::IPipeline> The created pipeline.
		 */
		Ref<RHI::IPipeline> CreatePipeline(const RHI::PipelineDesc& desc) override;
        Ref<RHI::IPipeline> CreateComputePipeline(RHI::IShader& shader) override;

        void WaitForIdle() override;

	private:
        friend class Mixture::Tests::VulkanGraphicsTests;
        struct Submission
        {
            Ref<vk::UniqueFence> Fence;
            RHI::QueueToken Token;
        };

        void PollLocked() const;
        mutable std::mutex m_QueueMutex;
        mutable RHI::CompletionFrontier m_Completion;
        mutable std::vector<Submission> m_Submissions;
        bool m_MaterialIndexing = false;
        std::vector<vk::Queue> m_Queues;

		Ref<Instance> m_Instance;
		Ref<PhysicalDevice> m_PhysicalDevice;
		vk::Device m_Device = nullptr;

		VmaAllocator m_Allocator = nullptr;
	};
} // namespace Mixture::Vulkan
