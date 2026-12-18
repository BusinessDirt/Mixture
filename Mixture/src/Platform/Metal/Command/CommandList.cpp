#if defined(OPAL_PLATFORM_DARWIN)
#include "mxpch.hpp"
#include <stdexcept>
#include "Platform/Metal/Command/CommandList.hpp"
#include "Platform/Metal/Pipeline/Pipeline.hpp"
#include "Platform/Metal/Resources/Buffer.hpp"
#include "Platform/Metal/Resources/Texture.hpp"
#include "Platform/Metal/EnumMapper.hpp"

namespace Mixture::Metal
{
    CommandList::CommandList(MTL::CommandQueue* queue)
        : m_Queue(queue)
    {
    }

    CommandList::~CommandList()
    {
    }

    void CommandList::Begin()
    {
        if (m_Queue)
        {
            m_CommandBuffer = m_Queue->commandBuffer();
        }
    }

    void CommandList::End()
    {
        if (m_Queue && m_CommandBuffer)
        {
            m_CommandBuffer->commit();
        }
    }

    void CommandList::BeginRendering(const RHI::RenderingInfo& info)
    {
        if (!RHI::ValidAttachments(info))
            throw std::invalid_argument("Invalid depth, sample count or color resolve attachment");
        if (!m_CommandBuffer) return;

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
                        ? MTL::StoreActionStoreAndMultisampleResolve : MTL::StoreActionMultisampleResolve);
                }
                else ca->setStoreAction(EnumMapper::MapStoreOp(colorAtt.StoreOp));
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
        m_BoundPipeline = nullptr;
        m_IndexBuffer = nullptr;
    }

    void CommandList::EndRendering()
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
        if (m_Encoder)
        {
            MTL::Viewport vp{ x, y, width, height, minDepth, maxDepth };
            m_Encoder->setViewport(vp);
        }
    }

    void CommandList::SetScissor(int32_t x, int32_t y, uint32_t width, uint32_t height)
    {
        if (m_Encoder)
        {
            MTL::ScissorRect rect{ static_cast<NS::UInteger>(x > 0 ? x : 0), static_cast<NS::UInteger>(y > 0 ? y : 0), width, height };
            m_Encoder->setScissorRect(rect);
        }
    }

    void CommandList::BindPipeline(RHI::IPipeline* pipeline)
    {
        if (m_Encoder && pipeline)
        {
            m_BoundPipeline = static_cast<Pipeline*>(pipeline);
            m_Encoder->setRenderPipelineState(m_BoundPipeline->GetPipelineState());
            m_Encoder->setCullMode(m_BoundPipeline->GetCullMode());
            m_Encoder->setFrontFacingWinding(m_BoundPipeline->GetWinding());
            if (m_BoundPipeline->GetDepthStencilState())
            {
                m_Encoder->setStencilReferenceValue(m_BoundPipeline->GetStencilReference());
                m_Encoder->setDepthStencilState(m_BoundPipeline->GetDepthStencilState());
            }
        }
    }

    void CommandList::BindVertexBuffer(RHI::IBuffer* buffer, uint32_t binding)
    {
        if (m_Encoder && buffer)
        {
            if (binding >= 11 || buffer->GetUsage() != RHI::BufferUsage::Vertex)
            {
                OPAL_ERROR("Core/Metal", "Invalid vertex buffer or slot {}", binding);
                return;
            }
            auto* mtlBuf = static_cast<Buffer*>(buffer);
            const uint32_t vertexSlot = 20 + binding;
            m_Encoder->setVertexBuffer(mtlBuf->GetHandle(), 0, vertexSlot);
        }
    }

    void CommandList::BindIndexBuffer(RHI::IBuffer* buffer)
    {
        if (buffer)
        {
            auto* mtlBuf = static_cast<Buffer*>(buffer);
            m_IndexBuffer = mtlBuf->GetHandle();
        }
    }

    void CommandList::PushConstants(RHI::IPipeline* pipeline, RHI::ShaderStage stage, const void* data, uint32_t size)
    {
        if (!pipeline || !m_Encoder || !data || size == 0) return;

        auto* mtlPipeline = static_cast<Pipeline*>(pipeline);
        const auto* pc = mtlPipeline->FindPushConstant(stage, size);
        if (!pc || mtlPipeline != m_BoundPipeline)
        {
            OPAL_ERROR("Core/Metal", "No matching push constants for {} ({} bytes)", RHI::ToString(stage), size);
            return;
        }
        const uint32_t binding = pc->Binding;

        if (stage == RHI::ShaderStage::Vertex)
            m_Encoder->setVertexBytes(data, size, binding);
        else if (stage == RHI::ShaderStage::Fragment)
            m_Encoder->setFragmentBytes(data, size, binding);
    }

    void CommandList::SetUniformBuffer(uint32_t binding, RHI::IBuffer* buffer, uint32_t set)
    {
        if (!m_Encoder || !buffer) return;

        auto* mtlBuf = static_cast<Buffer*>(buffer);
        if (!m_BoundPipeline) return;
        const auto slots = m_BoundPipeline->ResolveSlots(ShaderReflectionData::ResourceType::UniformBuffer, binding, set);
        if (!slots.Vertex && !slots.Fragment)
            OPAL_ERROR("Core/Metal", "Missing uniform at set {}, binding {}", set, binding);
        if (slots.Vertex) m_Encoder->setVertexBuffer(mtlBuf->GetHandle(), 0, *slots.Vertex);
        if (slots.Fragment) m_Encoder->setFragmentBuffer(mtlBuf->GetHandle(), 0, *slots.Fragment);
    }

    void CommandList::SetTexture(uint32_t binding, RHI::ITexture* texture, uint32_t set)
    {
        if (!m_Encoder || !texture || !m_BoundPipeline) return;
        auto* mtlTex = static_cast<Texture*>(texture);
        const auto slots = m_BoundPipeline->ResolveSlots(ShaderReflectionData::ResourceType::SampledImage, binding, set);
        if (!slots.Vertex && !slots.Fragment)
            OPAL_ERROR("Core/Metal", "Missing texture at set {}, binding {}", set, binding);
        if (slots.Vertex) m_Encoder->setVertexTexture(mtlTex->GetHandle(), *slots.Vertex);
        if (slots.Fragment) m_Encoder->setFragmentTexture(mtlTex->GetHandle(), *slots.Fragment);
    }

    void CommandList::Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance)
    {
        if (m_Encoder && m_BoundPipeline)
        {
            Stats().RecordDraw(vertexCount, instanceCount);
            m_Encoder->drawPrimitives(m_BoundPipeline->GetPrimitiveType(), firstVertex, vertexCount, instanceCount, firstInstance);
        }
    }

    void CommandList::DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance)
    {
        if (m_Encoder && m_BoundPipeline && m_IndexBuffer)
        {
            Stats().RecordDrawIndexed(indexCount, instanceCount);
            m_Encoder->drawIndexedPrimitives(
                m_BoundPipeline->GetPrimitiveType(),
                indexCount,
                MTL::IndexTypeUInt32,
                m_IndexBuffer,
                firstIndex * sizeof(uint32_t),
                instanceCount,
                vertexOffset,
                firstInstance
            );
        }
    }
}
#endif
