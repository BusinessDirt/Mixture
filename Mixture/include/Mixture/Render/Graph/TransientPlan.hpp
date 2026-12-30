#pragma once

#include "Mixture/Render/Graph/CompiledRenderGraph.hpp"

namespace Mixture
{
    struct HeapLimits
    {
        bool ReuseColorImages = false;
    };

    struct TransientPlan
    {
        struct Alias
        {
            RGResourceHandle Previous;
            RGResourceHandle Next;
        };
        Vector<Alias> Aliases;
    };

    /** Whole-image regions only. Every activation consumes the prior attachment
     * state and must clear the entire image before any read. */
    TransientPlan PlanRegions(const CompiledRenderGraph& graph, HeapLimits limits);
}
