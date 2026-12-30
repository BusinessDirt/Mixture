#include "mxpch.hpp"
#include "Platform/Vulkan/Sync/Fences.hpp"

namespace Mixture::Vulkan
{
	Fences::Fences(Device& device, uint32_t count, bool signaled)
		: m_Device(&device)
	{
		vk::FenceCreateFlags flags = signaled ? vk::FenceCreateFlagBits::eSignaled : vk::FenceCreateFlags();
		vk::FenceCreateInfo fenceInfo(flags);

		m_Handles.resize(count);
		for (auto& handle : m_Handles)
			handle = m_Device->GetHandle().createFence(fenceInfo);
	}

	Fences::~Fences()
	{
		for (const auto handle : m_Handles)
		{
			if (handle)
				m_Device->GetHandle().destroyFence(handle);
		}
	}

	auto Fences::Wait(uint32_t index) -> vk::Result
	{
		return m_Device->GetHandle().waitForFences(1, &m_Handles[index], VK_TRUE, UINT64_MAX);
	}

	auto Fences::Reset(uint32_t index) -> vk::Result
	{
		return m_Device->GetHandle().resetFences(1, &m_Handles[index]);
	}
} // namespace Mixture::Vulkan
