#include "mxpch.hpp"
#include "Mixture/Render/RenderStats.hpp"
#include "Platform/Vulkan/Resources/Buffer.hpp"
#include "Platform/Vulkan/Resources/AllocationPolicy.hpp"

#include "Platform/Vulkan/Device.hpp"
#include "Platform/Vulkan/Queue.hpp"
#include "Platform/Vulkan/Context.hpp"

#include <stdexcept>
#include <cstring>

namespace Mixture::Vulkan
{
	Buffer::Buffer(Ref<Device> device, const RHI::BufferDesc& desc, std::span<const std::byte> initialData)
		: m_Device(std::move(device)), m_Desc(desc)
	{
		if (!m_Device)
			throw std::invalid_argument("Buffer requires an owning device");
		auto allocator = m_Device->GetAllocator();

		// Create the GPU Buffer
		// We generally allocate GPU_ONLY for best performance.
		vk::BufferCreateInfo bufferInfo = {};
		bufferInfo.size = desc.Size;
		bufferInfo.usage = EnumMapper::MapBufferUsage(desc.Usage) |= vk::BufferUsageFlagBits::eTransferDst;
		bufferInfo.sharingMode = vk::SharingMode::eExclusive;

		VmaAllocationCreateInfo allocInfo = AllocationPolicy::DeviceLocal();
		if (desc.Usage == RHI::BufferUsage::Uniform && !initialData.empty())
			allocInfo = AllocationPolicy::UniformUpload(
				static_cast<VkPhysicalDeviceType>(m_Device->GetPhysicalDevice().GetProperties().deviceType));
        // Self-contained batch inputs must be ready before any queue records.
        if (desc.Usage == RHI::BufferUsage::TransferSrc)
            allocInfo = AllocationPolicy::Upload(true);
        if (desc.Usage == RHI::BufferUsage::TransferDst)
            allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
		VmaAllocationInfo allocation{};

		VkBuffer rawBuffer;
		if (vmaCreateBuffer(allocator, reinterpret_cast<VkBufferCreateInfo*>(&bufferInfo), &allocInfo, &rawBuffer, &m_Allocation, &allocation) != VK_SUCCESS)
		{
			throw std::runtime_error("Failed to allocate Vulkan buffer");
		}

		m_Buffer = rawBuffer;

		// Each buffer owns an immutable upload. Never overwrite an in-flight allocation.
		if (allocation.pMappedData && !initialData.empty())
		{
			std::memcpy(allocation.pMappedData, initialData.data(), initialData.size());
			if (vmaFlushAllocation(allocator, m_Allocation, 0, initialData.size()) != VK_SUCCESS)
			{
				vmaDestroyBuffer(allocator, m_Buffer, m_Allocation);
				throw std::runtime_error("Failed to flush Vulkan uniform buffer");
			}
			return;
		}

		if (!initialData.empty())
		{
			// Create Staging Buffer (CPU Visible)
			VkBufferCreateInfo stagingInfo = {};
			stagingInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
			stagingInfo.size = desc.Size;
			stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

			VmaAllocationCreateInfo stagingAllocInfo = AllocationPolicy::Upload();

			VkBuffer stagingBuffer;
			VmaAllocation stagingAlloc;
			if (vmaCreateBuffer(allocator, &stagingInfo, &stagingAllocInfo, &stagingBuffer, &stagingAlloc, nullptr) != VK_SUCCESS)
			{
				vmaDestroyBuffer(allocator, m_Buffer, m_Allocation);
				m_Buffer = nullptr;
				m_Allocation = nullptr;
				throw std::runtime_error("Failed to allocate Vulkan buffer upload staging memory");
			}

			// Map & Copy
			void* mappedData;
			if (vmaMapMemory(allocator, stagingAlloc, &mappedData) != VK_SUCCESS || !mappedData)
			{
				vmaDestroyBuffer(allocator, stagingBuffer, stagingAlloc);
				vmaDestroyBuffer(allocator, m_Buffer, m_Allocation);
				m_Buffer = nullptr;
				m_Allocation = nullptr;
				throw std::runtime_error("Failed to map Vulkan buffer upload staging memory");
			}
			memcpy(mappedData, initialData.data(), initialData.size());
			const auto flushed = vmaFlushAllocation(allocator, stagingAlloc, 0, initialData.size());
			vmaUnmapMemory(allocator, stagingAlloc);
            RenderStats::RecordStaging(initialData.size());
			if (flushed != VK_SUCCESS)
			{
				vmaDestroyBuffer(allocator, stagingBuffer, stagingAlloc);
				vmaDestroyBuffer(allocator, m_Buffer, m_Allocation);
				throw std::runtime_error("Failed to flush Vulkan staging buffer");
			}

			const vk::Buffer destination = m_Buffer;
			m_UploadDestination = Ref<VmaAllocation_T>(m_Allocation,
                [allocator, handle = m_Buffer](VmaAllocation allocation)
                {
                    vmaDestroyBuffer(allocator, handle, allocation);
                });
            Context::Get().EnqueueTransferUpload(History(), RHI::ResourceState::CopyDest,
				[stagingBuffer, destination, size = desc.Size](vk::CommandBuffer cmd)
				{
					vk::BufferCopy copyRegion;
					copyRegion.size = size;
					cmd.copyBuffer(stagingBuffer, destination, 1, &copyRegion);
				},
				[destinationLifetime = m_UploadDestination, allocator, stagingBuffer, stagingAlloc]()
				{ vmaDestroyBuffer(allocator, stagingBuffer, stagingAlloc); });
		}
	}

    void Buffer::Readback(std::span<std::byte> output) const
    {
        if (GetUsage() != RHI::BufferUsage::TransferDst || output.empty() || output.size() > GetSize())
            throw std::invalid_argument("Invalid Vulkan readback range or usage");
        VmaAllocationInfo allocation{};
        auto allocator = m_Device->GetAllocator();
        vmaGetAllocationInfo(allocator, m_Allocation, &allocation);
        if (!allocation.pMappedData || vmaInvalidateAllocation(allocator, m_Allocation, 0, output.size()) != VK_SUCCESS)
            throw std::runtime_error("Unable to map or invalidate Vulkan readback range");
        std::memcpy(output.data(), allocation.pMappedData, output.size());
    }

	Buffer::~Buffer()
	{
		if (m_Buffer && !m_UploadDestination)
		{
			vmaDestroyBuffer(m_Device->GetAllocator(), m_Buffer, m_Allocation);
		}
	}
} // namespace Mixture::Vulkan
