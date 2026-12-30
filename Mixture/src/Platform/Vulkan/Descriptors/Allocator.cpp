#include "mxpch.hpp"
#include "Platform/Vulkan/Descriptors/Allocator.hpp"

#include <utility>

namespace Mixture::Vulkan
{
	DescriptorAllocator::DescriptorAllocator(Device& device, uint32_t maxSets, Vector<PoolSizeRatio> poolRatios)
		: m_Device(&device), m_SetsPerPool(maxSets), m_Ratios(std::move(poolRatios))
	{
		// Default ratios if none provided (Standard engine usage)
		if (m_Ratios.empty())
		{
			m_Ratios =
				{
					{.Type = vk::DescriptorType::eSampler, .Ratio = static_cast<float>(RHI::MaterialPageSize)},
					{.Type = vk::DescriptorType::eCombinedImageSampler, .Ratio = 4.0f},
					{.Type = vk::DescriptorType::eSampledImage, .Ratio = static_cast<float>(RHI::MaterialPageSize)},
					{.Type = vk::DescriptorType::eStorageImage, .Ratio = 1.0f},
					{.Type = vk::DescriptorType::eUniformTexelBuffer, .Ratio = 1.0f},
					{.Type = vk::DescriptorType::eStorageTexelBuffer, .Ratio = 1.0f},
					{.Type = vk::DescriptorType::eUniformBuffer, .Ratio = 2.0f},
					{.Type = vk::DescriptorType::eStorageBuffer, .Ratio = 2.0f},
					{.Type = vk::DescriptorType::eUniformBufferDynamic, .Ratio = 1.0f},
					{.Type = vk::DescriptorType::eStorageBufferDynamic, .Ratio = 1.0f},
					{.Type = vk::DescriptorType::eInputAttachment, .Ratio = 0.5f}};
		}
	}

	DescriptorAllocator::~DescriptorAllocator()
	{
		// Destroy all pools
		for (auto p : m_FreePools)
			m_Device->GetHandle().destroyDescriptorPool(p);
		for (auto p : m_UsedPools)
			m_Device->GetHandle().destroyDescriptorPool(p);
		if (m_CurrentPool)
			m_Device->GetHandle().destroyDescriptorPool(m_CurrentPool);
	}

	auto DescriptorAllocator::CreatePool(uint32_t count, vk::DescriptorPoolCreateFlags flags) -> vk::DescriptorPool
	{
		std::vector<vk::DescriptorPoolSize> sizes;
		sizes.reserve(m_Ratios.size());

		for (auto& ratio : m_Ratios)
			sizes.emplace_back(ratio.Type, static_cast<uint32_t>(ratio.Ratio * count));

		vk::DescriptorPoolCreateInfo poolInfo;
		poolInfo.flags = flags;
		poolInfo.maxSets = count;
		poolInfo.poolSizeCount = static_cast<uint32_t>(sizes.size());
		poolInfo.pPoolSizes = sizes.data();

		return m_Device->GetHandle().createDescriptorPool(poolInfo);
	}

	auto DescriptorAllocator::GetPool() -> vk::DescriptorPool
	{
		// If we have a fresh pool available, use it
		if (m_FreePools.size() > 0)
		{
			vk::DescriptorPool pool = m_FreePools.back();
			m_FreePools.pop_back();
			return pool;
		}

		// Otherwise create a new one
		return CreatePool(m_SetsPerPool, {});
	}

	auto DescriptorAllocator::Allocate(vk::DescriptorSetLayout layout, vk::DescriptorSet& outSet) -> bool
	{
		if (!m_CurrentPool)
			m_CurrentPool = GetPool();

		vk::DescriptorSetAllocateInfo allocInfo;
		allocInfo.descriptorPool = m_CurrentPool;
		allocInfo.descriptorSetCount = 1;
		allocInfo.pSetLayouts = &layout;

		// Try to allocate
		vk::Result result = m_Device->GetHandle().allocateDescriptorSets(&allocInfo, &outSet);
		if (result == vk::Result::eSuccess)
			return true;

		// If failed (OOM or Pool Fragmented), move current pool to "Used" and get a new one
		if (result == vk::Result::eErrorFragmentedPool || result == vk::Result::eErrorOutOfPoolMemory)
		{
			m_UsedPools.push_back(m_CurrentPool);
			m_CurrentPool = GetPool();

			// Retry allocation with new pool
			allocInfo.descriptorPool = m_CurrentPool;
			result = m_Device->GetHandle().allocateDescriptorSets(&allocInfo, &outSet);

			return (result == vk::Result::eSuccess);
		}

		return false; // Fatal error
	}

	void DescriptorAllocator::ResetPools()
	{
		// Reset every pool and move them to "Free"
		for (auto p : m_UsedPools)
		{
			m_Device->GetHandle().resetDescriptorPool(p);
			m_FreePools.push_back(p);
		}

		m_UsedPools.clear();

		if (m_CurrentPool)
		{
			m_Device->GetHandle().resetDescriptorPool(m_CurrentPool);
			m_FreePools.push_back(m_CurrentPool);
			m_CurrentPool = nullptr;
		}
	}

	DescriptorAllocators::DescriptorAllocators(Device& device, uint32_t count, uint32_t maxSets, Vector<PoolSizeRatio> poolRatios)
	{
		m_Allocators.resize(count);
		for (auto& allocator : m_Allocators)
			allocator = CreateScope<DescriptorAllocator>(device, maxSets, poolRatios);
	}

	DescriptorAllocators::~DescriptorAllocators()
	{
		for (auto& allocator : m_Allocators)
			allocator.reset();
	}
} // namespace Mixture::Vulkan
