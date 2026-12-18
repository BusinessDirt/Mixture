#pragma once

/**
 * @file AllocationPolicy.hpp
 * @brief VMA allocation policies shared by Vulkan resources.
 */

#include <vma/vk_mem_alloc.h>

namespace Mixture::Vulkan::AllocationPolicy
{
    /**
     * @brief Selects device-local memory without forcing a dedicated allocation.
     *
     * vmaCreateBuffer and vmaCreateImage query Vulkan's dedicated-allocation
     * requirements and may still use dedicated memory when the driver requires
     * or recommends it. Ordinary resources remain eligible for suballocation.
     */
    inline VmaAllocationCreateInfo DeviceLocal()
    {
        VmaAllocationCreateInfo info = {};
        info.usage = VMA_MEMORY_USAGE_AUTO;
        return info;
    }

    /** Prefer direct writes only for initialized uniforms on integrated GPUs.
     * VMA may fall back to unmapped device memory, in which case staging is required.
     */
    inline VmaAllocationCreateInfo UniformUpload(VkPhysicalDeviceType type)
    {
        auto info = DeviceLocal();
        if (type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU)
        {
            info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
                | VMA_ALLOCATION_CREATE_HOST_ACCESS_ALLOW_TRANSFER_INSTEAD_BIT
                | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            info.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        }
        return info;
    }

    /** @brief Selects host-visible sequential-write memory for upload buffers. */
    inline VmaAllocationCreateInfo Upload(bool persistentlyMapped = false)
    {
        VmaAllocationCreateInfo info = {};
        info.usage = VMA_MEMORY_USAGE_AUTO;
        info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        if (persistentlyMapped)
            info.flags |= VMA_ALLOCATION_CREATE_MAPPED_BIT;
        return info;
    }
}
