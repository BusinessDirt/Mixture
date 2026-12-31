#pragma once

#include "Mixture/Render/Graph/RenderGraph.hpp"
#include "Mixture/Render/Graph/RenderGraphRegistry.hpp"
#include "Mixture/Render/RHI/IGraphicsContext.hpp"
#include <array>

namespace Mixture::Tests
{
    // Graph and recording must outlive the borrowed readback targets.
    inline auto RecordClears(RenderGraph& graph, RHI::IGraphicsContext& context,
                             RHI::ICommandList& commands, bool reuse)
    {
        graph.SetTransientReuse(reuse);
        RHI::TextureDesc desc;
        desc.Width = desc.Height = 4;
        desc.Usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::TransferSource;
        std::array<RHI::ITexture*, 2> targets{};
        for (size_t i = 0; i < targets.size(); ++i)
        {
            auto handle = graph.CreateResource(i ? "Green" : "Red", desc);
            graph.AddPass<int>("Clear", [=](RenderGraphBuilder& builder, int&)
            {
                RGAttachmentInfo output;
                output.Handle = handle;
                output.ClearColor[i] = 1;
                builder.Write(output);
                builder.SetSideEffect();
            }, [&, i, handle](const RenderGraphRegistry& registry, const int&, RHI::ICommandList*)
            {
                targets[i] = registry.GetTexture(handle);
            });
        }
        graph.Compile();
        graph.Execute(&commands, &context);
        return targets;
    }
}
