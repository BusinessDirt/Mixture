#pragma once

/**
 * @file Buffer.hpp
 * @brief Vulkan implementation of the Buffer interface.
 */

#include "Mixture/Core/Base.hpp"

#include "Mixture/Render/RHI/IBuffer.hpp"
#include <vulkan/vulkan.hpp>
#include <vma/vk_mem_alloc.h>

namespace Mixture::Vulkan
{
	class Device;

	/**
	 * @brief Vulkan implementation of a GPU buffer.
	 *
	 * Manages a VkBuffer and its memory allocation via VMA.
	 */
	class Buffer : public RHI::IBuffer
	{
	public:
		/**
		 * @brief Constructs a Vulkan Buffer.
		 *
		 * @param device Shared ownership of the creating device.
		 * @param desc The buffer description.
		 * @param initialData Optional pointer to data to upload on creation.
		 */
		Buffer(Ref<Device> device, const RHI::BufferDesc& desc, std::span<const std::byte> initialData = {});
		virtual ~Buffer();

		// IBuffer Interface
		virtual uint64_t GetSize() const override
		{
			return m_Desc.Size;
		}

		virtual RHI::BufferUsage GetUsage() const override
		{
			return m_Desc.Usage;
		}

		/**
		 * @brief Gets the Vulkan Buffer handle.
		 *
		 * @return vk::Buffer The raw handle.
		 */
		vk::Buffer GetHandle() const
		{
			return m_Buffer;
		}

        Device& Owner() const { return *m_Device; }
        void Readback(std::span<std::byte> output) const override;

	private:
		Ref<Device> m_Device;
		RHI::BufferDesc m_Desc;
		vk::Buffer m_Buffer = nullptr;
		VmaAllocation m_Allocation = nullptr;
        // Shared only while a staged upload can be replayed or is in flight.
        Ref<VmaAllocation_T> m_UploadDestination;
	};
} // namespace Mixture::Vulkan
