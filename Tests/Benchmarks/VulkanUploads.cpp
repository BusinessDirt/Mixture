// Standalone, single-queue upload benchmark. See Tests/GRAPHICS.md.
#define VMA_IMPLEMENTATION
#include "Platform/Vulkan/Resources/AllocationPolicy.hpp"
#include <vulkan/vulkan.hpp>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <memory>
#include <string>

namespace
{
    namespace Policy = Mixture::Vulkan::AllocationPolicy;
    constexpr uint32_t Bytes = 256 * 256;

    void Check(VkResult result)
    {
        if (result != VK_SUCCESS) throw std::runtime_error("Vulkan upload benchmark failed: " + std::to_string(result));
    }

    struct Allocation
    {
        VmaAllocator Allocator;
        VkBuffer Buffer{};
        VmaAllocation Memory{};
        VmaAllocationInfo Info{};

        Allocation(VmaAllocator allocator, VmaAllocationCreateInfo policy)
            : Allocator(allocator)
        {
            VkBufferCreateInfo desc{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
            desc.size = Bytes;
            desc.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            Check(vmaCreateBuffer(Allocator, &desc, &policy, &Buffer, &Memory, &Info));
        }

        Allocation(const Allocation&) = delete;
        Allocation& operator=(const Allocation&) = delete;
        ~Allocation() { vmaDestroyBuffer(Allocator, Buffer, Memory); }
    };

    void Measure(vk::Device device, uint32_t family, VmaAllocator allocator, bool staged, float period)
    {
        Allocation upload(allocator, Policy::Upload(true));
        Allocation local(allocator, Policy::DeviceLocal());
        Allocation readback(allocator, Policy::Upload(true));
        auto queue = device.getQueue(family, 0);
        auto pool = device.createCommandPoolUnique({ {}, family });
        auto commands = device.allocateCommandBuffersUnique({ *pool, vk::CommandBufferLevel::ePrimary, 1 });
        auto fence = device.createFenceUnique({});
        auto queries = device.createQueryPoolUnique({ {}, vk::QueryType::eTimestamp, 2 });
        auto cmd = *commands.front();
        cmd.begin(vk::CommandBufferBeginInfo{});
        cmd.resetQueryPool(*queries, 0, 2);
        cmd.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, *queries, 0);
        const vk::BufferCopy copy(0, 0, Bytes);
        if (staged)
        {
            cmd.copyBuffer(upload.Buffer, local.Buffer, copy);
            vk::MemoryBarrier barrier(vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eTransferRead);
            cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eTransfer,
                {}, barrier, {}, {});
        }
        cmd.copyBuffer(staged ? local.Buffer : upload.Buffer, readback.Buffer, copy);
        vk::MemoryBarrier host(vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eHostRead);
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eHost, {}, host, {}, {});
        cmd.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, *queries, 1);
        cmd.end();
        vk::SubmitInfo submit;
        submit.setCommandBuffers(cmd);
        using Clock = std::chrono::steady_clock;
        double cpu = 0, wait = 0, gpu = 0;
        constexpr int rounds = 500;
        std::array<unsigned char, Bytes> data{};
        for (int i = -50; i < rounds; ++i)
        {
            data.fill(static_cast<unsigned char>(i));
            device.resetFences(*fence);
            auto start = Clock::now();
            std::memcpy(upload.Info.pMappedData, data.data(), Bytes);
            Check(vmaFlushAllocation(allocator, upload.Memory, 0, Bytes));
            queue.submit(submit, *fence);
            auto submitted = Clock::now();
            Check(static_cast<VkResult>(device.waitForFences(*fence, true, UINT64_MAX)));
            auto end = Clock::now();
            uint64_t stamps[2]{};
            Check(vkGetQueryPoolResults(device, *queries, 0, 2, sizeof(stamps), stamps, sizeof(uint64_t),
                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
            Check(vmaInvalidateAllocation(allocator, readback.Memory, 0, Bytes));
            if (std::memcmp(data.data(), readback.Info.pMappedData, Bytes)) throw std::runtime_error("Readback mismatch");
            if (i < 0) continue;
            cpu += std::chrono::duration<double, std::micro>(submitted - start).count();
            wait += std::chrono::duration<double, std::micro>(end - submitted).count();
            gpu += (stamps[1] - stamps[0]) * double(period) / 1000;
        }
        std::printf("%s CPU %.2f us, fence wait %.2f us, GPU %.2f us\n",
            staged ? "staged" : "mapped", cpu / rounds, wait / rounds, gpu / rounds);
    }
}

int main()
{
    vk::ApplicationInfo app("Upload benchmark", 1, nullptr, 0, VK_API_VERSION_1_2);
    vk::InstanceCreateInfo info({}, &app);
#ifdef __APPLE__
    const char* portability = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
    info.setFlags(vk::InstanceCreateFlagBits::eEnumeratePortabilityKHR).setPEnabledExtensionNames(portability);
#endif
    auto instance = vk::createInstanceUnique(info);
    for (auto physical : instance->enumeratePhysicalDevices())
    {
        auto props = physical.getProperties();
        auto families = physical.getQueueFamilyProperties();
        for (uint32_t i = 0; i < families.size(); ++i)
        {
            if (!(families[i].queueFlags & vk::QueueFlagBits::eGraphics) || families[i].timestampValidBits != 64) continue;
            std::puts(props.deviceName.data());
            float priority = 1;
            vk::DeviceQueueCreateInfo queue({}, i, 1, &priority);
            vk::DeviceCreateInfo create({}, 1, &queue);
            const char* subset = "VK_KHR_portability_subset";
            for (const auto& extension : physical.enumerateDeviceExtensionProperties())
                if (std::strcmp(extension.extensionName.data(), subset) == 0) create.setPEnabledExtensionNames(subset);
            auto device = physical.createDeviceUnique(create);
            VmaAllocatorCreateInfo config{};
            config.instance = *instance;
            config.physicalDevice = physical;
            config.device = *device;
            config.vulkanApiVersion = VK_API_VERSION_1_2;
            VmaAllocator allocator{};
            Check(vmaCreateAllocator(&config, &allocator));
            std::unique_ptr<VmaAllocator_T, decltype(&vmaDestroyAllocator)> owner(allocator, vmaDestroyAllocator);
            for (bool staged : { false, true, true, false, false, true })
                Measure(*device, i, allocator, staged, props.limits.timestampPeriod);
            return 0;
        }
    }
    std::puts("No graphics queue with 64-bit timestamps");
    return 1;
}
