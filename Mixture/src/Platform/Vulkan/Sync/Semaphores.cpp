#include "mxpch.hpp"
#include "Platform/Vulkan/Sync/Semaphores.hpp"

namespace Mixture::Vulkan
{
	Semaphores::Semaphores(Device& device, uint32_t count)
		: m_Device(&device)
	{
		vk::SemaphoreCreateInfo semaphoreInfo;

		m_Handles.resize(count);
		for (auto& handle : m_Handles)
			handle = m_Device->GetHandle().createSemaphore(semaphoreInfo);
	}

	Semaphores::~Semaphores()
	{
		for (const auto handle : m_Handles)
		{
			if (handle)
				m_Device->GetHandle().destroySemaphore(handle);
		}
	}
} // namespace Mixture::Vulkan
