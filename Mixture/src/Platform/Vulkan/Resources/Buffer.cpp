#include "mxpch.hpp"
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
            m_UploadDestination = Ref<VmaAllocation_T>(m_Allocation,
                [allocator, handle = m_Buffer](VmaAllocation allocation)
                {
                    vmaDestroyBuffer(allocator, handle, allocation);
                });
            Context::Get().EnqueueTransferUpload(History(), RHI::ResourceState::CopyDest, initialData, 1,
                m_UploadDestination, [destination = m_Buffer, size = initialData.size()]
                (vk::CommandBuffer cmd, vk::Buffer source, vk::DeviceSize offset)
                {
                    vk::BufferCopy copyRegion{offset, 0, size};
                    cmd.copyBuffer(source, destination, 1, &copyRegion);
                });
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
