#if defined(OPAL_PLATFORM_DARWIN)
#include "mxpch.hpp"
#include "Platform/Metal/Device.hpp"
#include <stdexcept>
#include "Platform/Metal/EnumMapper.hpp"
#include "Platform/Metal/Pipeline/ComputePipeline.hpp"
#include "Platform/Metal/Pipeline/Shader.hpp"
#include "Platform/Metal/Resources/Buffer.hpp"
#include "Platform/Metal/Resources/Texture.hpp"
#include "Platform/Metal/Pipeline/Pipeline.hpp"

#include <algorithm>

namespace Mixture::Metal
{
	bool Device::SupportsMaterialIndexing() const
    {
        return m_Device && m_Device->argumentBuffersSupport() == MTL::ArgumentBuffersTier2;
    }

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

    RHI::QueueToken Device::Submit(MTL::CommandBuffer& buffer)
    {
        if (buffer.commandQueue() != m_CommandQueue || buffer.status() != MTL::CommandBufferStatusNotEnqueued)
            throw std::invalid_argument("Metal submission requires an uncommitted buffer from this device");
        return m_Completion->Submit(0, [&](RHI::QueueToken token)
        {
            buffer.addCompletedHandler(MTL::HandlerFunction([completion = m_Completion, token](MTL::CommandBuffer* done)
            {
                if (done->status() == MTL::CommandBufferStatusCompleted)
                    completion->Signal(token);
                else
                    completion->Cancel();
            }));
            buffer.commit();
        });
    }

    bool Device::IsComplete(const RHI::CompletionSet& uses) const
    {
        return m_Completion->IsComplete(uses);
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
        // A prior callback can cancel token publication while later accepted work is still pending.
        m_Completion->Drain([&]
        {
            marker->commit();
            marker->waitUntilCompleted();
            if (marker->status() != MTL::CommandBufferStatusCompleted)
            {
                m_Completion->Cancel();
                throw std::runtime_error("Metal idle marker failed");
            }
        });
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

    Ref<RHI::IPipeline> Device::CreateComputePipeline(RHI::IShader& source)
    {
        auto* shader = dynamic_cast<Shader*>(&source);
        if (!shader || shader->GetStage() != RHI::ShaderStage::Compute || !shader->GetFunction() ||
            shader->GetFunction()->device() != m_Device || shader->GetFunction()->functionType() != MTL::FunctionTypeKernel)
            throw std::invalid_argument("Expected a compute function on this Metal device");
        RHI::ValidateComputeBindings(*shader->GetReflectionData());
        auto pipeline = CreateRef<ComputePipeline>();
        pipeline->Owner = shared_from_this();
        pipeline->Reflection = *shader->GetReflectionData();
        NS::Error* error = nullptr;
        pipeline->Handle = NS::TransferPtr(m_Device->newComputePipelineState(shader->GetFunction(), &error));
        if (!pipeline->Handle)
            throw std::runtime_error(error ? error->localizedDescription()->utf8String() : "Cannot create Metal compute pipeline");
        return pipeline;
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
