#if defined(OPAL_PLATFORM_DARWIN)
#include "mxpch.hpp"
#include "Platform/Metal/Resources/Buffer.hpp"
#include "Platform/Metal/Device.hpp"

#include <cstring>
#include <utility>

namespace Mixture::Metal
{
	Buffer::Buffer(Ref<Device> device, const RHI::BufferDesc& desc, std::span<const std::byte> initialData)
		: m_Device(std::move(device)), m_Desc(desc)
	{
		if (!m_Device || !m_Device->GetHandle())
		{
			OPAL_ERROR("Core/Metal", "Cannot create buffer '{}' without a Metal device.", desc.DebugName);
			return;
		}
		MTL::ResourceOptions options = MTL::ResourceStorageModeShared;
		if (!initialData.empty())
		{
			m_Buffer = m_Device->GetHandle()->newBuffer(initialData.data(), desc.Size, options);
		}
		else
		{
			m_Buffer = m_Device->GetHandle()->newBuffer(desc.Size, options);
		}
		if (!m_Buffer)
			OPAL_ERROR("Core/Metal", "Failed to allocate buffer '{}' ({} bytes).", desc.DebugName, desc.Size);
	}

    void Buffer::Readback(std::span<std::byte> output) const
    {
        if (GetUsage() != RHI::BufferUsage::TransferDst || output.empty() || output.size() > GetSize())
            throw std::invalid_argument("Invalid Metal readback range or usage");
        std::memcpy(output.data(), m_Buffer->contents(), output.size());
    }

	Buffer::~Buffer()
	{
		if (m_Buffer)
		{
			m_Buffer->release();
			m_Buffer = nullptr;
		}
	}
} // namespace Mixture::Metal
#endif
