#include "mxpch.hpp"
#include <algorithm>
#include <span>
#include "Platform/Vulkan/Descriptors/LayoutCache.hpp"

#include "Mixture/Util/Util.hpp"

namespace Mixture::Vulkan
{
	DescriptorLayoutCache::DescriptorLayoutCache(Device& device)
		: m_Device(&device)
	{
	}

	DescriptorLayoutCache::~DescriptorLayoutCache()
	{
		// Destroy all cached layouts
		for (auto& pair : m_LayoutCache)
			m_Device->GetHandle().destroyDescriptorSetLayout(pair.second);

		m_LayoutCache.clear();
	}

	auto DescriptorLayoutCache::CreateDescriptorLayout(vk::DescriptorSetLayoutCreateInfo* info) -> vk::DescriptorSetLayout
	{
		DescriptorLayoutInfo layoutInfo;
		const std::span bindings(info->pBindings, info->bindingCount);
		layoutInfo.Bindings.assign(bindings.begin(), bindings.end());

		// Normalize cache keys independently of descriptor insertion order.
		constexpr auto binding = &vk::DescriptorSetLayoutBinding::binding;
		if (!std::ranges::is_sorted(layoutInfo.Bindings, {}, binding))
			std::ranges::sort(layoutInfo.Bindings, {}, binding);

		// Try to find in cache
		auto it = m_LayoutCache.find(layoutInfo);
		if (it != m_LayoutCache.end())
			return it->second;

		vk::DescriptorSetLayoutCreateInfo newInfo = *info;
		newInfo.pBindings = layoutInfo.Bindings.data();

		vk::DescriptorSetLayout layout;
		try
		{
			layout = m_Device->GetHandle().createDescriptorSetLayout(newInfo);
		}
		catch (vk::SystemError& err)
		{
			OPAL_ERROR("Core/Vulkan", "DescriptorLayoutCache - Failed to create Descriptor Set Layout!");
			return nullptr;
		}

		// Store in cache
		m_LayoutCache[layoutInfo] = layout;
		return layout;
	}

	auto DescriptorLayoutCache::DescriptorLayoutInfo::operator==(const DescriptorLayoutInfo& other) const -> bool
	{
		if (other.Bindings.size() != Bindings.size())
			return false;

		for (size_t i = 0; i < Bindings.size(); i++)
		{
			if (other.Bindings[i].binding != Bindings[i].binding)
				return false;
			if (other.Bindings[i].descriptorType != Bindings[i].descriptorType)
				return false;
			if (other.Bindings[i].descriptorCount != Bindings[i].descriptorCount)
				return false;
			if (other.Bindings[i].stageFlags != Bindings[i].stageFlags)
				return false;
		}
		return true;
	}

	auto DescriptorLayoutCache::DescriptorLayoutInfo::Hash() const -> size_t
	{
		std::size_t seed = 0;
		for (const auto& b : Bindings)
		{
			Util::HashCombine(seed, b.binding, static_cast<uint32_t>(b.descriptorType),
							  b.descriptorCount, static_cast<uint32_t>(b.stageFlags));
		}
		return seed;
	}
} // namespace Mixture::Vulkan
