#pragma once

#include "Mixture/Render/RHI/ICommandList.hpp"
#include "Mixture/Render/RenderStats.hpp"

namespace Mixture::Tests
{
    struct RecordingList final : RHI::ICommandList
    {
        Vector<uint32_t> Draws;
        Vector<RHI::Barrier>* Transitions = nullptr;
        void Barriers(std::span<const RHI::Barrier> barriers) override
        {
            if (Transitions)
                Transitions->insert(Transitions->end(), barriers.begin(), barriers.end());
            else
                RHI::ICommandList::Barriers(barriers);
        }
        void Begin() override { BeginRecording(); }
        void End() override { FinishRecording(); }
        void BeginRendering(const RHI::RenderingInfo&) override {}
        void EndRendering() override {}
        void SetViewport(float, float, float, float, float, float) override {}
        void SetScissor(int32_t, int32_t, uint32_t, uint32_t) override {}
        void BindPipeline(RHI::IPipeline*) override {}
        void BindVertexBuffer(RHI::IBuffer*, uint32_t) override {}
        void BindIndexBuffer(RHI::IBuffer*) override {}
        void PipelineBarrier(RHI::ITexture*, RHI::ResourceState, RHI::ResourceState) override {}
        void PipelineBarrier(RHI::IBuffer*, RHI::ResourceState, RHI::ResourceState) override {}
        void PushConstants(RHI::IPipeline*, RHI::ShaderStage, const void*, uint32_t) override {}
        void SetUniformBuffer(uint32_t, RHI::IBuffer*, uint32_t) override {}
        void SetTexture(uint32_t, RHI::ITexture*, uint32_t) override {}
        void Draw(uint32_t vertices, uint32_t count, uint32_t, uint32_t) override
        {
            Stats().RecordDraw(vertices, count);
            Draws.push_back(vertices);
        }
        void DrawIndexed(uint32_t, uint32_t, uint32_t, int32_t, uint32_t) override {}
    };

}
