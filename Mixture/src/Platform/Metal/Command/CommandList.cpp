#if defined(OPAL_PLATFORM_DARWIN)
#include "mxpch.hpp"
#include <stdexcept>
#include "Platform/Metal/Device.hpp"
#include "Platform/Metal/Command/CommandList.hpp"
#include "Platform/Metal/Pipeline/ComputePipeline.hpp"
#include "Platform/Metal/Pipeline/Pipeline.hpp"
#include "Platform/Metal/Resources/Buffer.hpp"
#include "Platform/Metal/Resources/Texture.hpp"
#include "Platform/Metal/EnumMapper.hpp"

namespace Mixture::Metal
{
	CommandList::CommandList(Device& device)
        : m_Device(&device)
	{
	}

	CommandList::~CommandList()
    {
        DiscardRecording();
    }

	void CommandList::Begin()
    {
        BeginRecording();
        m_Compute = nullptr;
        m_Storage.clear();
        m_MaterialPages.clear();
		if (m_Device)
		{
			m_CommandBuffer = m_Device->GetCommandQueue()->commandBuffer();
		}
	}

	void CommandList::End()
    {
        RequireRecording();
        if (m_Encoder)
            throw std::logic_error("EndRendering is required before ending a Metal command list");
        FinishRecording();
		if (m_Device && m_CommandBuffer)
		{
			m_Device->Submit(*m_CommandBuffer);
		}
	}

    void CommandList::ContinueWith(MTL::CommandBuffer& next)
    {
        RequireRecording();
        // Context::CreateList borrows a frame buffer. Only standalone lists
        // carry a device and submit their own buffer in End().
        if (m_Device)
            throw std::logic_error("Cannot replace a standalone Metal command buffer before submission");
        if (m_Encoder)
            throw std::logic_error("EndRendering is required before resuming a parallel Metal frame");
        m_CommandBuffer = &next;
        m_BoundPipeline = nullptr;
        m_IndexBuffer = nullptr;
        m_Material.reset();
        m_Storage.clear();
        m_Compute = nullptr;
    }

    void CommandList::InvalidateGraphicsState()
    {
        RequireRecording();
        m_BoundPipeline = nullptr;
        m_IndexBuffer = nullptr;
        m_Material.reset();
        m_Viewport.reset();
        m_Scissor.reset();
        m_VertexBuffers.fill(nullptr);
        m_FragmentBuffers.fill(nullptr);
        m_VertexTextures.fill(nullptr);
        m_FragmentTextures.fill(nullptr);
    }

    void CommandList::BeginRendering(const RHI::RenderingInfo& info)
    {
        RequireRecording();
		if (!RHI::ValidAttachments(info))
			throw std::invalid_argument("Invalid depth, sample count or color resolve attachment");
		if (!m_CommandBuffer)
			return;

		MTL::RenderPassDescriptor* passDesc = MTL::RenderPassDescriptor::renderPassDescriptor();

		uint32_t i = 0;
		for (const auto& colorAtt : info.ColorAttachments)
		{
			if (colorAtt.Image)
			{
				auto* tex = static_cast<Texture*>(colorAtt.Image);
				MTL::RenderPassColorAttachmentDescriptor* ca = passDesc->colorAttachments()->object(i++);
				ca->setTexture(tex->GetHandle());
				ca->setLoadAction(EnumMapper::MapLoadOp(colorAtt.LoadOp));
				if (colorAtt.Resolve)
				{
					ca->setResolveTexture(static_cast<Texture*>(colorAtt.Resolve)->GetHandle());
					ca->setStoreAction(colorAtt.StoreOp == RHI::StoreOp::Store
										   ? MTL::StoreActionStoreAndMultisampleResolve
										   : MTL::StoreActionMultisampleResolve);
				}
				else
					ca->setStoreAction(EnumMapper::MapStoreOp(colorAtt.StoreOp));
				ca->setClearColor(MTL::ClearColor(colorAtt.ClearColor[0], colorAtt.ClearColor[1], colorAtt.ClearColor[2], colorAtt.ClearColor[3]));
			}
		}

		if (info.DepthAttachment && info.DepthAttachment->Image)
		{
			auto* tex = static_cast<Texture*>(info.DepthAttachment->Image);
			MTL::RenderPassDepthAttachmentDescriptor* da = passDesc->depthAttachment();
			da->setTexture(tex->GetHandle());
			da->setLoadAction(EnumMapper::MapLoadOp(info.DepthAttachment->LoadOp));
			da->setStoreAction(EnumMapper::MapStoreOp(info.DepthAttachment->StoreOp));
			da->setClearDepth(info.DepthAttachment->DepthClearValue);
			if (RHI::HasStencil(tex->GetFormat()))
			{
				auto* stencil = passDesc->stencilAttachment();
				stencil->setTexture(tex->GetHandle());
				stencil->setLoadAction(EnumMapper::MapLoadOp(info.DepthAttachment->LoadOp));
				stencil->setStoreAction(EnumMapper::MapStoreOp(info.DepthAttachment->StoreOp));
				stencil->setClearStencil(info.DepthAttachment->StencilClearValue);
			}
		}

		m_Encoder = m_CommandBuffer->renderCommandEncoder(passDesc);
        if (!m_Encoder)
            throw std::runtime_error("Unable to create Metal render encoder");
        InvalidateGraphicsState();
	}

	void CommandList::EndRendering()
    {
        RequireRecording();
        DiscardRecording();
    }

    void CommandList::DiscardRecording() noexcept
    {
		if (m_Encoder)
		{
			m_Encoder->endEncoding();
			m_Encoder = nullptr;
			m_BoundPipeline = nullptr;
		}
	}

	void CommandList::SetViewport(float x, float y, float width, float height, float minDepth, float maxDepth)
    {
        RequireRecording();
		if (m_Encoder)
		{
            const std::array values{x, y, width, height, minDepth, maxDepth};
            if (m_Viewport == values)
                return;
            m_Viewport = values;
            Stats().RecordStateCall();
            MTL::Viewport vp{.originX = x, .originY = y, .width = width, .height = height, .znear = minDepth, .zfar = maxDepth};
			m_Encoder->setViewport(vp);
		}
	}

	void CommandList::SetScissor(int32_t x, int32_t y, uint32_t width, uint32_t height)
    {
        RequireRecording();
		if (m_Encoder)
		{
			MTL::ScissorRect rect{.x = static_cast<NS::UInteger>(x > 0 ? x : 0), .y = static_cast<NS::UInteger>(y > 0 ? y : 0),
                                  .width = width, .height = height};
            if (m_Scissor && m_Scissor->x == rect.x && m_Scissor->y == rect.y &&
                m_Scissor->width == rect.width && m_Scissor->height == rect.height)
                return;
            m_Scissor = rect;
            Stats().RecordStateCall();
            m_Encoder->setScissorRect(rect);
		}
	}

    void CommandList::BindComputePipeline(RHI::IPipeline& pipeline)
    {
        RequireRecording();
        auto* compute = dynamic_cast<ComputePipeline*>(&pipeline);
        if (!m_CommandBuffer || m_Encoder || !compute || !compute->IsValid() ||
            compute->Owner->GetHandle() != m_CommandBuffer->device())
            throw std::invalid_argument("Invalid Metal compute binding or active render encoder");
        m_Compute = compute;
        m_Storage.clear();
    }

    void CommandList::SetStorageBuffer(uint32_t binding, RHI::IBuffer& resource)
    {
        RequireRecording();
        auto* buffer = dynamic_cast<Buffer*>(&resource);
        if (!m_Compute || !buffer || &buffer->Owner() != m_Compute->Owner.get() ||
            resource.GetUsage() != RHI::BufferUsage::Storage)
            throw std::invalid_argument("Expected a Metal storage buffer on the compute device");
        m_Storage[binding] = buffer;
    }

    void CommandList::Dispatch(uint32_t x, uint32_t y, uint32_t z)
    {
        RequireRecording();
        ValidateDispatch(m_Compute, m_Storage, x, y, z);
        if (m_Encoder || !m_CommandBuffer)
            throw std::logic_error("Dispatch requires an active command buffer outside rendering");
        auto* encoder = m_CommandBuffer->computeCommandEncoder();
        if (!encoder)
            throw std::runtime_error("Unable to create a Metal compute encoder");
        encoder->setComputePipelineState(m_Compute->Handle.get());
        for (const auto& binding : m_Compute->Reflection.StorageBuffers)
        {
            auto* buffer = static_cast<Buffer*>(m_Storage.at(binding.Binding));
            encoder->setBuffer(buffer->GetHandle(), 0, binding.NativeBinding.value_or(binding.Binding));
        }
        encoder->dispatchThreadgroups(MTL::Size(x, y, z), MTL::Size(1, 1, 1));
        encoder->endEncoding();
    }

    void CommandList::CopyBuffer(RHI::IBuffer& source, RHI::IBuffer& destination, size_t bytes)
    {
        RequireRecording();
        ValidateCopy(source, destination, bytes);
        auto* from = dynamic_cast<Buffer*>(&source);
        auto* to = dynamic_cast<Buffer*>(&destination);
        if (!m_CommandBuffer || m_Encoder || !from || !to || &from->Owner() != &to->Owner() ||
            from->Owner().GetHandle() != m_CommandBuffer->device())
            throw std::invalid_argument("Invalid Metal copy resources or active render encoder");
        auto* encoder = m_CommandBuffer->blitCommandEncoder();
        if (!encoder)
            throw std::runtime_error("Unable to create a Metal copy encoder");
        encoder->copyFromBuffer(from->GetHandle(), 0, to->GetHandle(), 0, bytes);
        encoder->endEncoding();
    }

    void CommandList::Barriers(std::span<const RHI::Barrier> barriers)
    {
        RequireRecording();
        if (m_Encoder)
            throw std::logic_error("Metal graph barriers must be between encoders");
        // No untracked heaps are exposed. Serial compute/blit/render encoders
        // on one ordered queue provide tracked-resource visibility.
        for (const auto& barrier : barriers)
            if (barrier.SourceQueue || barrier.DestinationQueue || barrier.Release)
                throw std::invalid_argument("Metal currently requires collapsed queue mapping");
    }

	void CommandList::BindPipeline(RHI::IPipeline* pipeline)
    {
        RequireRecording();
        if (!pipeline)
        {
            m_BoundPipeline = nullptr;
            m_Material.reset();
            return;
        }
        if (m_Encoder)
        {
            if (m_BoundPipeline == pipeline)
                return;
            m_Material.reset();
            m_BoundPipeline = dynamic_cast<Pipeline*>(pipeline);
            if (!m_BoundPipeline)
                throw std::invalid_argument("Expected a Metal graphics pipeline");
            Stats().RecordStateCall();
            m_Encoder->setRenderPipelineState(m_BoundPipeline->GetPipelineState());
            Stats().RecordStateCall();
            m_Encoder->setCullMode(m_BoundPipeline->GetCullMode());
            Stats().RecordStateCall();
            m_Encoder->setFrontFacingWinding(m_BoundPipeline->GetWinding());
			if (m_BoundPipeline->GetDepthStencilState())
			{
                Stats().RecordStateCall();
                m_Encoder->setStencilReferenceValue(m_BoundPipeline->GetStencilReference());
                Stats().RecordStateCall();
                m_Encoder->setDepthStencilState(m_BoundPipeline->GetDepthStencilState());
            }
		}
	}

	void CommandList::BindVertexBuffer(RHI::IBuffer* buffer, uint32_t binding)
    {
        RequireRecording();
		if (m_Encoder && buffer)
		{
			if (binding >= 11 || buffer->GetUsage() != RHI::BufferUsage::Vertex)
			{
				OPAL_ERROR("Core/Metal", "Invalid vertex buffer or slot {}", binding);
				return;
			}
			auto* mtlBuf = static_cast<Buffer*>(buffer);
			const uint32_t vertexSlot = 20 + binding;
            if (m_VertexBuffers[vertexSlot] == mtlBuf->GetHandle())
                return;
            m_VertexBuffers[vertexSlot] = mtlBuf->GetHandle();
            Stats().RecordStateCall();
            m_Encoder->setVertexBuffer(mtlBuf->GetHandle(), 0, vertexSlot);
		}
	}

	void CommandList::BindIndexBuffer(RHI::IBuffer* buffer)
    {
        RequireRecording();
		if (buffer)
		{
			auto* mtlBuf = static_cast<Buffer*>(buffer);
			m_IndexBuffer = mtlBuf->GetHandle();
		}
	}

	void CommandList::PushConstants(RHI::IPipeline* pipeline, RHI::ShaderStage stage, const void* data, uint32_t size)
    {
        RequireRecording();
		if (!pipeline || !m_Encoder || !data || size == 0)
			return;

		auto* mtlPipeline = dynamic_cast<Pipeline*>(pipeline);
        if (!mtlPipeline)
            throw std::invalid_argument("Expected a Metal graphics pipeline");
		const auto* pc = mtlPipeline->FindPushConstant(stage, size);
		if (!pc || mtlPipeline != m_BoundPipeline)
		{
			OPAL_ERROR("Core/Metal", "No matching push constants for {} ({} bytes)", RHI::ToString(stage), size);
			return;
		}
		const uint32_t binding = pc->Binding;
        if (binding >= m_VertexBuffers.size())
            throw std::invalid_argument("Invalid Metal push constant slot");
        if (stage == RHI::ShaderStage::Vertex)
            m_VertexBuffers[binding] = nullptr;
        else if (stage == RHI::ShaderStage::Fragment)
            m_FragmentBuffers[binding] = nullptr;

		if (stage == RHI::ShaderStage::Vertex)
			m_Encoder->setVertexBytes(data, size, binding);
		else if (stage == RHI::ShaderStage::Fragment)
			m_Encoder->setFragmentBytes(data, size, binding);
	}

	void CommandList::SetUniformBuffer(uint32_t binding, RHI::IBuffer* buffer, uint32_t set)
    {
        RequireRecording();
        if (m_BoundPipeline && m_BoundPipeline->Material().ReservesSet(set))
            throw std::invalid_argument("Set 3 is reserved for BindMaterial on this pipeline");
		if (!m_Encoder || !buffer)
			return;

		auto* mtlBuf = static_cast<Buffer*>(buffer);
		if (!m_BoundPipeline)
			return;
		const auto slots = m_BoundPipeline->ResolveSlots(ShaderReflectionData::ResourceType::UniformBuffer, binding, set);
		if (!slots.Vertex && !slots.Fragment)
			OPAL_ERROR("Core/Metal", "Missing uniform at set {}, binding {}", set, binding);
        if (slots.Vertex && m_VertexBuffers.at(*slots.Vertex) != mtlBuf->GetHandle())
        {
            m_VertexBuffers[*slots.Vertex] = mtlBuf->GetHandle();
            Stats().RecordStateCall();
            m_Encoder->setVertexBuffer(mtlBuf->GetHandle(), 0, *slots.Vertex);
        }
        if (slots.Fragment && m_FragmentBuffers.at(*slots.Fragment) != mtlBuf->GetHandle())
        {
            m_FragmentBuffers[*slots.Fragment] = mtlBuf->GetHandle();
            Stats().RecordStateCall();
            m_Encoder->setFragmentBuffer(mtlBuf->GetHandle(), 0, *slots.Fragment);
        }
	}

	void CommandList::BindMaterial(const RHI::MaterialSnapshot& material)
    {
        RequireRecording();
        if (!m_Encoder || !m_BoundPipeline || !material)
            throw std::logic_error("Material binding requires a render pass, pipeline and pinned textures");
        const auto& layout = m_BoundPipeline->Material();
        const bool indexed = layout.Mode == RHI::MaterialMode::Indexed;
        if (layout.Mode == RHI::MaterialMode::None || material.Mode(indexed) != layout.Mode)
            throw std::invalid_argument("Material does not match the Metal shader variant");
        if (m_Material == material.Retain() && (indexed || m_SelectedIndex == material.Index()))
            return;

        auto native = [&](RHI::ITexture* image)
        {
            auto* texture = dynamic_cast<Texture*>(image);
            if (!texture || !texture->GetHandle() || texture->GetHandle()->device() != m_CommandBuffer->device() ||
                !(texture->GetHandle()->usage() & MTL::TextureUsageShaderRead))
                throw std::invalid_argument("Material needs a sampled texture from the Metal device");
            return texture->GetHandle();
        };
        auto* sampler = m_BoundPipeline->MaterialSampler();
        if (!indexed)
        {
            auto* image = native(material.Selected());
            m_FragmentTextures.at(layout.NativeSlot) = image;
            Stats().RecordStateCall();
            m_Encoder->setFragmentTexture(image, layout.NativeSlot);
            Stats().RecordStateCall();
            m_Encoder->setFragmentSamplerState(sampler, layout.SamplerSlot);
        }
        else
        {
            const auto key = std::make_pair(m_BoundPipeline, material.Retain());
            auto found = m_MaterialPages.find(key);
            if (found == m_MaterialPages.end())
            {
                auto encoder = NS::TransferPtr(m_BoundPipeline->MaterialFunction()->newArgumentEncoder(layout.NativeSlot));
                if (!encoder)
                    throw std::runtime_error("Cannot reflect Metal material argument buffer");
                auto page = NS::TransferPtr(m_CommandBuffer->device()->newBuffer(encoder->encodedLength(), MTL::ResourceStorageModeShared));
                if (!page)
                    throw std::runtime_error("Cannot allocate Metal material argument buffer");
                encoder->setArgumentBuffer(page.get(), 0);
                for (uint32_t i = 0; i < RHI::MaterialPageSize; ++i)
                {
                    auto* image = i < material.Images().size() ? material.Images()[i].get() : material.Selected();
                    encoder->setTexture(native(image), i);
                    encoder->setSamplerState(sampler, i + RHI::MaterialPageSize);
                }
                found = m_MaterialPages.emplace(key, std::move(page)).first;
            }
            // Argument buffer references are indirect. Declare residency for each encoder.
            for (const auto& image : material.Images())
                m_Encoder->useResource(native(image.get()), MTL::ResourceUsageRead, MTL::RenderStageFragment);
            m_FragmentBuffers.at(layout.NativeSlot) = found->second.get();
            Stats().RecordStateCall();
            m_Encoder->setFragmentBuffer(found->second.get(), 0, layout.NativeSlot);
        }
        m_Material = material.Retain();
        m_SelectedIndex = material.Index();
    }

    void CommandList::SetTexture(uint32_t binding, RHI::ITexture* texture, uint32_t set)
    {
        RequireRecording();
        if (m_BoundPipeline && m_BoundPipeline->Material().ReservesSet(set))
            throw std::invalid_argument("Set 3 is reserved for BindMaterial on this pipeline");
		if (!m_Encoder || !texture || !m_BoundPipeline)
			return;
		auto* mtlTex = static_cast<Texture*>(texture);
		const auto slots = m_BoundPipeline->ResolveSlots(ShaderReflectionData::ResourceType::SampledImage, binding, set);
		if (!slots.Vertex && !slots.Fragment)
			OPAL_ERROR("Core/Metal", "Missing texture at set {}, binding {}", set, binding);
        if (slots.Vertex && m_VertexTextures.at(*slots.Vertex) != mtlTex->GetHandle())
        {
            m_VertexTextures[*slots.Vertex] = mtlTex->GetHandle();
            Stats().RecordStateCall();
            m_Encoder->setVertexTexture(mtlTex->GetHandle(), *slots.Vertex);
        }
        if (slots.Fragment && m_FragmentTextures.at(*slots.Fragment) != mtlTex->GetHandle())
        {
            m_FragmentTextures[*slots.Fragment] = mtlTex->GetHandle();
            Stats().RecordStateCall();
            m_Encoder->setFragmentTexture(mtlTex->GetHandle(), *slots.Fragment);
        }
	}

	void CommandList::Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance)
    {
        RequireRecording();
        if (!m_Encoder || !m_BoundPipeline)
            throw std::logic_error("Metal draw requires active rendering and a bound graphics pipeline");
        if (m_BoundPipeline->Material().Mode != RHI::MaterialMode::None && !m_Material)
            throw std::logic_error("Missing Metal material binding");
        Stats().RecordDraw(vertexCount, instanceCount);
        m_Encoder->drawPrimitives(m_BoundPipeline->GetPrimitiveType(), firstVertex, vertexCount, instanceCount, firstInstance);
    }

    void CommandList::DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance)
    {
        RequireRecording();
        if (!m_Encoder || !m_BoundPipeline)
            throw std::logic_error("Metal draw requires active rendering and a bound graphics pipeline");
        if (m_BoundPipeline->Material().Mode != RHI::MaterialMode::None && !m_Material)
            throw std::logic_error("Missing Metal material binding");
        if (!m_IndexBuffer)
            throw std::logic_error("Metal indexed draw requires an index buffer");
        Stats().RecordDrawIndexed(indexCount, instanceCount);
        m_Encoder->drawIndexedPrimitives(
            m_BoundPipeline->GetPrimitiveType(),
            indexCount,
            MTL::IndexTypeUInt32,
            m_IndexBuffer,
            firstIndex * sizeof(uint32_t),
            instanceCount,
            vertexOffset,
            firstInstance);
    }
} // namespace Mixture::Metal
#endif
