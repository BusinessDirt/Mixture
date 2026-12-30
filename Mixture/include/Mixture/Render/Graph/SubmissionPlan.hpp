#pragma once

#include "Mixture/Render/Graph/RenderGraphHandle.hpp"
#include "Mixture/Render/RHI/CommandBatch.hpp"

#include <cstddef>
#include <cstdint>

namespace Mixture
{
    /** Half-open range in buffer bytes or texture mip levels. The default covers the remaining extent. */
    struct UseRange
    {
        uint64_t Offset = 0;
        uint64_t Count = UINT64_MAX;
    };

    /** Frame-local write identity. Producer indexes declaration order before culling. */
    struct ResourceVersion
    {
        RGResourceHandle Resource;
        size_t Producer = SIZE_MAX;
    };

    struct RGUsage
    {
        RGResourceHandle Resource;
        RGStage Stages;
        RGAccess Access;
        RHI::ResourceState State;
        UseRange Range{};
        size_t Producer = SIZE_MAX;

        /** Append every structural field, including an explicitly selected producer and range. */
        void AppendKey(Vector<uint64_t>& key) const;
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
        UseRange Range{};
        bool CrossesQueue() const { return SourceQueue != DestinationQueue; }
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
        /** Growth allocations in the compiler's contiguous dependency edge array. */
        size_t AdjacencyAllocations = 0;
    };
}
