#include "mxpch.hpp"
#include "Platform/Vulkan/Device.hpp"
#include "Platform/Vulkan/EnumMapper.hpp"

#include "Platform/Vulkan/Resources/Texture.hpp"
#include "Platform/Vulkan/ResourcePolicy.hpp"
#include "Platform/Vulkan/Resources/Buffer.hpp"

#include "Platform/Vulkan/Pipeline/Pipeline.hpp"
#include "Platform/Vulkan/Pipeline/ComputePipeline.hpp"
#include "Platform/Vulkan/Pipeline/Shader.hpp"
#include "Platform/Vulkan/Queue.hpp"

#include <algorithm>
#include <iterator>
#include <vector>
#include <set>
#include <stdexcept>

namespace Mixture::Vulkan
{
	bool Device::SupportsMaterialIndexing() const
    {
        return m_MaterialIndexing;
    }

    Device::Device(Ref<Instance> instance, Ref<PhysicalDevice> physicalDevice)
		: m_Instance(std::move(instance)), m_PhysicalDevice(std::move(physicalDevice))
	{
		if (!m_Instance || !m_PhysicalDevice)
			throw std::invalid_argument("Device requires explicit instance and physical-device ownership");

		auto indices = m_PhysicalDevice->GetQueueFamilies();

		float queuePriority = 1.0f;
		const auto queueFamilies = CollectQueueFamilyIndices(indices);
		Vector<vk::DeviceQueueCreateInfo> queueCreateInfos;
		queueCreateInfos.reserve(queueFamilies.size());
		for (const uint32_t family : queueFamilies)
			queueCreateInfos.emplace_back(vk::DeviceQueueCreateFlags(), family, 1, &queuePriority);

		Vector<const char*> deviceExtensions = {
			VK_KHR_SWAPCHAIN_EXTENSION_NAME};

		// Check for Portability Subset (MacOS / MoltenVK)
		std::vector<vk::ExtensionProperties> availableExtensions =
			m_PhysicalDevice->GetHandle().enumerateDeviceExtensionProperties();
		if (!PhysicalDevice::HasRequiredExtensions(availableExtensions))
			throw std::runtime_error("Selected Vulkan device does not support VK_KHR_swapchain");

		for (const auto& ext : availableExtensions)
		{
			if (strcmp(ext.extensionName, "VK_KHR_portability_subset") == 0)
			{
				deviceExtensions.push_back("VK_KHR_portability_subset");
				break;
			}
		}

		vk::PhysicalDeviceBufferDeviceAddressFeatures bufferDeviceAddressFeatures;
		bufferDeviceAddressFeatures.bufferDeviceAddress = VK_TRUE;

		vk::PhysicalDeviceDynamicRenderingFeatures dynamicRenderingFeatures;
		dynamicRenderingFeatures.dynamicRendering = VK_TRUE;
		dynamicRenderingFeatures.pNext = &bufferDeviceAddressFeatures;

		vk::PhysicalDeviceFeatures deviceFeatures;
		deviceFeatures.samplerAnisotropy = VK_TRUE;

		vk::PhysicalDeviceBufferDeviceAddressFeatures availableBufferDeviceAddress;
		vk::PhysicalDeviceDynamicRenderingFeatures availableDynamicRendering;
		availableDynamicRendering.pNext = &availableBufferDeviceAddress;
		vk::PhysicalDeviceFeatures2 availableFeatures;
		availableFeatures.pNext = &availableDynamicRendering;
		m_PhysicalDevice->GetHandle().getFeatures2(&availableFeatures);
		if (!PhysicalDevice::HasRequiredFeatures(availableFeatures.features.samplerAnisotropy,
												 availableDynamicRendering.dynamicRendering, availableBufferDeviceAddress.bufferDeviceAddress))
			throw std::runtime_error("Selected Vulkan device is missing required anisotropy, dynamic-rendering, or buffer-address features");

        const auto& limits = m_PhysicalDevice->GetProperties().limits;
        m_MaterialIndexing = availableFeatures.features.shaderSampledImageArrayDynamicIndexing &&
                             limits.maxBoundDescriptorSets >= 4 &&
                             limits.maxPerStageDescriptorSampledImages >= RHI::MaterialPageSize &&
                             limits.maxPerStageDescriptorSamplers >= RHI::MaterialPageSize;
        deviceFeatures.shaderSampledImageArrayDynamicIndexing = m_MaterialIndexing;
        if (queueFamilies.size() > RHI::CompletionSet::Capacity)
            throw std::runtime_error("Vulkan queue count exceeds RHI tracking capacity");
        m_Queues.reserve(queueFamilies.size());

		vk::DeviceCreateInfo createInfo;
		createInfo.setQueueCreateInfos(queueCreateInfos);
		createInfo.pEnabledFeatures = &deviceFeatures;
		createInfo.pNext = &dynamicRenderingFeatures;
		createInfo.enabledExtensionCount = static_cast<uint32_t>(deviceExtensions.size());
		createInfo.ppEnabledExtensionNames = deviceExtensions.data();

		try
		{
			m_Device = m_PhysicalDevice->GetHandle().createDevice(createInfo);
		}
		catch (vk::SystemError& err)
		{
			throw std::runtime_error(std::string("Failed to create Vulkan logical device: ") + err.what());
		}

        for (const auto family : queueFamilies)
            m_Queues.push_back(m_Device.getQueue(family, 0));

		VmaVulkanFunctions vulkanFunctions = {};
		vulkanFunctions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
		vulkanFunctions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;

		VmaAllocatorCreateInfo allocatorInfo = {};
		allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
		allocatorInfo.physicalDevice = m_PhysicalDevice->GetHandle();
		allocatorInfo.device = m_Device;
		allocatorInfo.instance = m_Instance->GetHandle();
		allocatorInfo.pVulkanFunctions = &vulkanFunctions;
		allocatorInfo.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;

		if (vmaCreateAllocator(&allocatorInfo, &m_Allocator) != VK_SUCCESS)
		{
			m_Device.destroy();
			m_Device = nullptr;
			throw std::runtime_error("Failed to create the Vulkan memory allocator");
		}

		OPAL_INFO("Core/Vulkan", "VMA Initialized.");
	}

	Device::~Device()
	{
		if (!m_Device)
			return;

        try
        {
            WaitForIdle();
        }
        catch (const std::exception& error)
        {
            OPAL_ERROR("Core/Vulkan", "Device teardown after idle failure: {}", error.what());
        }
        m_Submissions.clear();
		if (m_Allocator)
			vmaDestroyAllocator(m_Allocator);
		m_Device.destroy();
	}

    void Device::PollLocked() const
    {
        m_Completion.CheckActive();
        for (auto& submission : m_Submissions)
        {
            if (!submission.Token.Value || m_Device.getFenceStatus(**submission.Fence) != vk::Result::eSuccess)
                continue;
            m_Completion.Signal(submission.Token);
            submission.Token = {};
        }
    }

    RHI::QueueToken Device::Submit(vk::Queue queue, const vk::SubmitInfo& submitInfo)
    try
    {
        std::lock_guard lock(m_QueueMutex);
        const auto found = std::find(m_Queues.begin(), m_Queues.end(), queue);
        if (found == m_Queues.end())
            throw std::invalid_argument("Submission requires a queue owned by this Vulkan device");
        const auto index = static_cast<uint32_t>(found - m_Queues.begin());
        m_Completion.CheckActive();
        const auto available = [](const Submission& item)
        {
            // A waiter may still be returning from vkWaitForFences outside the mutex.
            return !item.Token.Value && item.Fence.use_count() == 1;
        };
        auto slot = std::find_if(m_Submissions.begin(), m_Submissions.end(), available);
        if (slot == m_Submissions.end())
        {
            PollLocked();
            slot = std::find_if(m_Submissions.begin(), m_Submissions.end(), available);
        }
        if (slot == m_Submissions.end())
        {
            m_Submissions.push_back({CreateRef<vk::UniqueFence>(m_Device.createFenceUnique({})), {}});
            slot = std::prev(m_Submissions.end());
        }
        else
            m_Device.resetFences(**slot->Fence);

        slot->Token = m_Completion.Submit(index, [&](RHI::QueueToken)
        {
            queue.submit(submitInfo, **slot->Fence);
        });
        return slot->Token;
    }
    catch (const vk::DeviceLostError&)
    {
        m_Completion.Cancel();
        throw;
    }

    vk::Result Device::Present(vk::Queue queue, const vk::PresentInfoKHR& info)
    try
    {
        std::lock_guard lock(m_QueueMutex);
        m_Completion.CheckActive();
        return queue.presentKHR(info);
    }
    catch (const vk::DeviceLostError&)
    {
        m_Completion.Cancel();
        throw;
    }

    bool Device::IsComplete(const RHI::CompletionSet& uses) const
    try
    {
        if (m_Completion.IsComplete(uses))
            return true;
        std::lock_guard lock(m_QueueMutex);
        PollLocked();
        return m_Completion.IsComplete(uses);
    }
    catch (const vk::DeviceLostError&)
    {
        m_Completion.Cancel();
        throw;
    }

    void Device::Wait(RHI::QueueToken token)
    try
    {
        RHI::CompletionSet required;
        required.Include(token);
        Ref<vk::UniqueFence> fence;
        size_t slot = 0;
        {
            std::lock_guard lock(m_QueueMutex);
            if (m_Completion.IsComplete(required))
                return;
            for (; slot < m_Submissions.size(); ++slot)
            {
                const auto& submission = m_Submissions[slot];
                if (submission.Token.Queue == token.Queue && submission.Token.Value == token.Value)
                {
                    fence = submission.Fence;
                    break;
                }
            }
        }
        if (!fence)
            throw std::invalid_argument("Cannot wait on an unknown Vulkan submission");
        // Periodically observe cancellation without holding the submission lock.
        while (m_Device.waitForFences(**fence, VK_TRUE, 100000000) == vk::Result::eTimeout)
            m_Completion.CheckActive();
        std::lock_guard lock(m_QueueMutex);
        m_Completion.CheckActive();
        m_Completion.Signal(token);
        // Slots can move when the vector grows, but never change index. Our
        // fence reference prevents reuse even if another waiter polled first.
        m_Submissions[slot].Token = {};
        fence.reset();
    }
    catch (const vk::DeviceLostError&)
    {
        m_Completion.Cancel();
        throw;
    }

    void Device::WaitForIdle()
    try
    {
        std::lock_guard lock(m_QueueMutex);
        m_Completion.CheckActive();
        m_Device.waitIdle();
        PollLocked();
    }
    catch (const vk::DeviceLostError&)
    {
        m_Completion.Cancel();
        throw;
    }

	auto Device::CreateShader(const void* data, size_t size, RHI::ShaderStage stage,
										   RHI::ShaderIdentity identity, const ShaderReflectionData& reflection) -> Ref<RHI::IShader>
	{
		return CreateRef<Shader>(shared_from_this(), data, size, stage, identity, reflection);
	}

	auto Device::CreateBuffer(const RHI::BufferDesc& desc, std::span<const std::byte> initialData) -> Ref<RHI::IBuffer>
	{
		if (!RHI::IsBufferUploadValid(desc, initialData))
		{
			OPAL_ERROR("Core/Vulkan", "Rejected buffer '{}' with invalid size or initial-data length", desc.DebugName);
			return nullptr;
		}
		return CreateRef<Buffer>(shared_from_this(), desc, initialData);
	}

	auto Device::AttachmentSamples(RHI::Format format) const -> uint32_t
	{
		const auto native = EnumMapper::MapFormat(format);
		if (native == vk::Format::eUndefined)
			return 0;
		const auto usage = RHI::IsDepthFormat(format) ? vk::ImageUsageFlagBits::eDepthStencilAttachment
													  : vk::ImageUsageFlagBits::eColorAttachment;
		vk::ImageFormatProperties properties;
		const auto result = m_PhysicalDevice->GetHandle().getImageFormatProperties(native, vk::ImageType::e2D,
																				   vk::ImageTiling::eOptimal, usage, {}, &properties);
		return result == vk::Result::eSuccess ? static_cast<uint32_t>(properties.sampleCounts) : 0;
	}

    auto Device::CreateColorRegion(const RHI::TextureDesc& desc, size_t count) -> Ref<ColorRegion>
    {
        using Usage = RHI::TextureUsage;
        if (count < 2 || RHI::IsDepthFormat(desc.PixelFormat) || desc.Samples != 1 || desc.InitialState != RHI::ResourceState::Undefined ||
            (desc.Usage != Usage::ColorAttachment && desc.Usage != (Usage::ColorAttachment | Usage::TransferSource)) ||
            !RHI::IsTextureUploadValid(desc, {}))
            return {};

        vk::ImageCreateInfo info;
        info.flags = vk::ImageCreateFlagBits::eAlias;
        info.imageType = vk::ImageType::e2D;
        info.format = EnumMapper::MapFormat(desc.PixelFormat);
        info.extent = vk::Extent3D(desc.Width, desc.Height, 1);
        info.mipLevels = info.arrayLayers = 1;
        info.samples = vk::SampleCountFlagBits::e1;
        info.tiling = vk::ImageTiling::eOptimal;
        info.usage = MapTextureUsage(desc.Usage);
        vk::ImageFormatProperties supported;
        if (m_PhysicalDevice->GetHandle().getImageFormatProperties(info.format, info.imageType,
                info.tiling, info.usage, info.flags, &supported) != vk::Result::eSuccess ||
            desc.Width > supported.maxExtent.width || desc.Height > supported.maxExtent.height)
            return {};

        // Reverse destruction releases views and images before the shared
        // allocation. Keep the allocator and logical device alive until last.
        struct Storage
        {
            Ref<Device> Owner;
            Ref<VmaAllocation_T> Memory;
            Vector<vk::UniqueImage> Images;
            Vector<vk::UniqueImageView> Views;
        };
        auto storage = CreateRef<Storage>();
        storage->Owner = shared_from_this();
        auto device = GetHandle();
        VkMemoryRequirements common{0, 1, UINT32_MAX};
        for (size_t i = 0; i < count; ++i)
        {
            const auto& image = storage->Images.emplace_back(device.createImageUnique(info));
            auto requirements = device.getImageMemoryRequirements2<vk::MemoryRequirements2,
                vk::MemoryDedicatedRequirements>(vk::ImageMemoryRequirementsInfo2(*image));
            if (requirements.get<vk::MemoryDedicatedRequirements>().requiresDedicatedAllocation)
                return {};
            const auto& req = requirements.get<vk::MemoryRequirements2>().memoryRequirements;
            common.memoryTypeBits &= req.memoryTypeBits;
            common.size = std::max(common.size, req.size);
            // Vulkan alignments are powers of two.
            common.alignment = std::max(common.alignment, req.alignment);
        }
        if (!common.memoryTypeBits)
            return {};
        VmaAllocationCreateInfo policy{};
        policy.flags = VMA_ALLOCATION_CREATE_CAN_ALIAS_BIT;
        policy.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        VmaAllocation allocation{};
        auto allocator = GetAllocator();
        if (vmaAllocateMemory(allocator, &common, &policy, &allocation, nullptr) != VK_SUCCESS)
            return {};
        storage->Memory = Ref<VmaAllocation_T>(allocation,
            [allocator](VmaAllocation memory) { vmaFreeMemory(allocator, memory); });

        auto region = CreateRef<ColorRegion>();
        region->Storage = storage;
        for (const auto& image : storage->Images)
        {
            if (vmaBindImageMemory(allocator, allocation, *image) != VK_SUCCESS)
                return {};
            vk::ImageViewCreateInfo view;
            view.image = *image;
            view.viewType = vk::ImageViewType::e2D;
            view.format = info.format;
            view.subresourceRange = vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
            auto& handle = storage->Views.emplace_back(device.createImageViewUnique(view));
            region->Images.push_back(CreateScope<Texture>(storage->Owner, info.format, *image, *handle,
                                                          desc.Width, desc.Height));
        }
        return region;
    }

	auto Device::CreateTexture(const RHI::TextureDesc& desc, std::span<const std::byte> initialData) -> Ref<RHI::ITexture>
	{
		if (!RHI::IsTextureUploadValid(desc, initialData) || (desc.Samples > 1 && !(AttachmentSamples(desc.PixelFormat) & desc.Samples)))
		{
			OPAL_ERROR("Core/Vulkan", "Rejected texture '{}' with invalid dimensions, format, or initial-data length", desc.DebugName);
			return nullptr;
		}
		return CreateRef<Texture>(shared_from_this(), desc, initialData);
	}

    Ref<RHI::IPipeline> Device::CreateComputePipeline(RHI::IShader& source)
    {
        auto* shader = dynamic_cast<Shader*>(&source);
        if (!shader || shader->GetStage() != RHI::ShaderStage::Compute || &shader->GetDevice() != this)
            throw std::invalid_argument("Expected a compute shader on this Vulkan device");
        if (!shader->HasUnitWorkgroup())
            throw std::invalid_argument("Compute requires a verifiable fixed 1x1x1 workgroup");
        const auto& reflection = shader->GetReflectionData();
        RHI::ValidateComputeBindings(reflection);
        if (reflection.StorageBuffers.size() > m_PhysicalDevice->GetProperties().limits.maxPerStageDescriptorStorageBuffers)
            throw std::invalid_argument("Compute storage descriptor limit exceeded");

        auto pipeline = CreateRef<ComputePipeline>();
        pipeline->Owner = shared_from_this();
        pipeline->Reflection = reflection;
        Vector<vk::DescriptorSetLayoutBinding> bindings;
        for (const auto& resource : reflection.StorageBuffers)
            bindings.emplace_back(resource.Binding, vk::DescriptorType::eStorageBuffer, 1, vk::ShaderStageFlagBits::eCompute);
        pipeline->Set = m_Device.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(bindings));
        pipeline->Layout = m_Device.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo{}.setSetLayouts(*pipeline->Set));
        vk::ComputePipelineCreateInfo info;
        info.stage = shader->CreateInfo();
        info.layout = *pipeline->Layout;
        auto result = m_Device.createComputePipelineUnique({}, info);
        if (result.result != vk::Result::eSuccess || !result.value)
            throw std::runtime_error("Failed to create Vulkan compute pipeline");
        pipeline->Handle = std::move(result.value);
        return pipeline;
    }

	auto Device::CreatePipeline(const RHI::PipelineDesc& desc) -> Ref<RHI::IPipeline>
	{
		if (!desc.Samples || ChooseSamples(desc.Samples, desc.ColorAttachmentFormats, desc.DepthAttachmentFormat) != desc.Samples)
		{
			OPAL_ERROR("Core/Render", "Unsupported sample count {} for pipeline '{}'", desc.Samples, desc.DebugName);
			return nullptr;
		}
		return CreateRef<Pipeline>(shared_from_this(), desc);
	}
} // namespace Mixture::Vulkan
