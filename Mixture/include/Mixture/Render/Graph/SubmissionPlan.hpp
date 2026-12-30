#pragma once

#include "Mixture/Render/Graph/RenderGraphHandle.hpp"
#include "Mixture/Render/RHI/CommandBatch.hpp"

#include <cstddef>
#include <cstdint>

namespace Mixture
{
    struct RGUsage
    {
        RGResourceHandle Resource;
        RGStage Stages;
        RGAccess Access;
        RHI::ResourceState State;
    };

    /** A cross-queue transition appears in both producer releases and consumer barriers. */
    struct RGBarrier
    {
        RGResourceHandle Resource;
        RHI::ResourceState Before;
        RHI::ResourceState After;
        RGStage SourceStages;
        RGStage DestinationStages;
        RGAccess SourceAccess;
        RGAccess DestinationAccess;
        uint32_t SourceQueue;
        uint32_t DestinationQueue;
    };

    /** One batch per sorted pass. Predecessors include same-queue hazards.
     * Waits only reference earlier batches on other physical queues.
     * Apply RGPassNode::Barriers before this pass and Releases after it.
     */
    struct SubmissionBatch
    {
        uint32_t PhysicalQueue = 0;
        Vector<RGUsage> Uses;
        Vector<size_t> Predecessors;
        Vector<QueueWait> Waits;
        Vector<RGBarrier> Releases;
    };

    /** Structural submission data only. Indices refer to live passes after culling. */
    struct SubmissionPlan
    {
        Vector<SubmissionBatch> Batches;
    };
}
