#if defined(OPAL_PLATFORM_DARWIN)
#include "mxpch.hpp"
#include "Platform/Metal/Device.hpp"
#include "Platform/Metal/EnumMapper.hpp"
#include "Platform/Metal/Pipeline/Shader.hpp"
#include "Platform/Metal/Resources/Buffer.hpp"
#include "Platform/Metal/Resources/Texture.hpp"
#include "Platform/Metal/Pipeline/Pipeline.hpp"

#include <algorithm>

namespace Mixture::Metal
{
	Device::Device()
	{
		m_Device = MTL::CreateSystemDefaultDevice();
		if (!m_Device)
		{
			OPAL_ERROR("Core/Metal", "Failed to create the system Metal device.");
			return;
		}

		OPAL_INFO("Core/Metal", "Using Metal device: {}", m_Device->name()->utf8String());
		m_CommandQueue = m_Device->newCommandQueue();
		if (!m_CommandQueue)
			OPAL_ERROR("Core/Metal", "Failed to create a Metal command queue.");
	}

	Device::~Device()
	{
		if (m_CommandQueue)
		{
			m_CommandQueue->release();
			m_CommandQueue = nullptr;
		}
		if (m_Device)
		{
			m_Device->release();
			m_Device = nullptr;
		}
	}

	void Device::WaitForIdle()
	{
		if (!m_CommandQueue)
			return;
		// A marker on the only queue completes after all prior submissions.
		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		auto* marker = m_CommandQueue->commandBuffer();
		if (!marker)
			throw std::runtime_error("Metal could not allocate an idle marker");
		marker->commit();
		marker->waitUntilCompleted();
	}

	auto Device::CreateShader(const void* data, size_t size, RHI::ShaderStage stage,
										   RHI::ShaderIdentity identity, const ShaderReflectionData& reflection) -> Ref<RHI::IShader>
	{
		OPAL_LOG_DEBUG("Core/Metal", "Creating {} shader ({} bytes).", RHI::ToString(stage), size);
		if (!identity || identity.Stage != stage)
		{
			OPAL_ERROR("Core/Metal", "Invalid shader identity for {}", RHI::ToString(stage));
			return nullptr;
		}
		auto shader = CreateRef<Shader>(shared_from_this(), data, size, stage, identity, reflection);
		return shader->IsValid() ? shader : nullptr;
	}

	auto Device::CreateBuffer(const RHI::BufferDesc& desc, std::span<const std::byte> initialData) -> Ref<RHI::IBuffer>
	{
		OPAL_LOG_DEBUG("Core/Metal", "Creating {} buffer '{}' ({} bytes).", RHI::ToString(desc.Usage), desc.DebugName, desc.Size);
		if (!m_Device || !RHI::IsBufferUploadValid(desc, initialData) || desc.Size > m_Device->maxBufferLength())
		{
			OPAL_ERROR("Core/Metal", "Rejected buffer '{}' with invalid size or initial-data length", desc.DebugName);
			return nullptr;
		}
		auto resource = CreateRef<Buffer>(shared_from_this(), desc, initialData);
		return resource->GetHandle() ? resource : nullptr;
	}

	auto Device::SupportsFormat(RHI::Format format) const -> bool
	{
		if (!m_Device || EnumMapper::MapFormat(format) == MTL::PixelFormatInvalid)
			return false;
		return format != RHI::Format::D24_UNORM_S8_UINT || m_Device->isDepth24Stencil8PixelFormatSupported();
	}

	auto Device::AttachmentSamples(RHI::Format format) const -> uint32_t
	{
		if (!SupportsFormat(format))
			return 0;
		uint32_t mask = 1;
		for (uint32_t count : {2u, 4u, 8u, 16u})
			if (m_Device->supportsTextureSampleCount(count))
				mask |= count;
		return mask;
	}

	auto Device::CreateTexture(const RHI::TextureDesc& desc, std::span<const std::byte> initialData) -> Ref<RHI::ITexture>
	{
		OPAL_LOG_DEBUG("Core/Metal", "Creating texture '{}' ({}x{}).", desc.DebugName, desc.Width, desc.Height);
		if (!SupportsFormat(desc.PixelFormat) || !RHI::IsTextureUploadValid(desc, initialData) || (desc.Samples > 1 && !(AttachmentSamples(desc.PixelFormat) & desc.Samples)))
		{
			OPAL_ERROR("Core/Metal", "Rejected texture '{}' with invalid dimensions, format, or initial-data length", desc.DebugName);
			return nullptr;
		}
		auto resource = CreateRef<Texture>(shared_from_this(), desc, initialData);
		return resource->GetHandle() ? resource : nullptr;
	}

	auto Device::CreatePipeline(const RHI::PipelineDesc& desc) -> Ref<RHI::IPipeline>
	{
		if (!desc.Samples || ChooseSamples(desc.Samples, desc.ColorAttachmentFormats, desc.DepthAttachmentFormat) != desc.Samples)
		{
			OPAL_ERROR("Core/Render", "Unsupported sample count {} for pipeline '{}'", desc.Samples, desc.DebugName);
			return nullptr;
		}
		OPAL_LOG_DEBUG("Core/Metal", "Creating render pipeline '{}'.", desc.DebugName);
		auto validShader = [this](RHI::IShader* shader, RHI::ShaderStage stage) -> bool
		{
			auto* metal = dynamic_cast<Shader*>(shader);
			return metal && metal->IsValid() && metal->GetStage() == stage && metal->GetFunction()->device() == m_Device;
		};
		if (!validShader(desc.VertexShader, RHI::ShaderStage::Vertex) || (desc.FragmentShader && !validShader(desc.FragmentShader, RHI::ShaderStage::Fragment)))
		{
			OPAL_ERROR("Core/Metal", "Pipeline '{}' has invalid shader stages or device", desc.DebugName);
			return nullptr;
		}
		if ((desc.DepthStencil.stencilTest && !RHI::HasStencil(desc.DepthAttachmentFormat)) || desc.ColorAttachmentFormats.size() > 8 || std::ranges::any_of(desc.ColorAttachmentFormats, [this, &desc](auto format) -> bool
																																					 { return !SupportsFormat(format) || RHI::IsDepthFormat(format) || (desc.Blend.enabled && !RHI::IsBlendable(format)); }) ||
			(desc.DepthAttachmentFormat != RHI::Format::Undefined && (!SupportsFormat(desc.DepthAttachmentFormat) || !RHI::IsDepthFormat(desc.DepthAttachmentFormat))))
		{
			OPAL_ERROR("Core/Metal", "Pipeline '{}' has invalid attachment count or formats", desc.DebugName);
			return nullptr;
		}
		auto pipeline = CreateRef<Pipeline>(shared_from_this(), desc);
		return pipeline->IsValid() ? pipeline : nullptr;
	}
} // namespace Mixture::Metal

#endif // defined(OPAL_PLATFORM_DARWIN)
