#pragma once

#include "Mixture/Render/Graph/RenderGraphHandle.hpp"
#include "Mixture/Render/RHI/ResourceStates.hpp"

#include <cstddef>
#include <cstdint>

namespace Mixture
{
    enum class QueueKind : uint8_t { Graphics, Compute, Transfer };

    /** Device-local physical queue IDs. The default serializes all work on graphics. */
    struct QueueMapping
    {
        uint32_t Graphics = 0;
        uint32_t Compute = 0;
        uint32_t Transfer = 0;

        /** Reject unknown queues instead of falling back to a different capability. */
        uint32_t Resolve(QueueKind queue) const;
    };

    enum class RGAccess : uint8_t { None, Read, Write, ReadWrite };

    /** Pipeline stage mask. Multiple consumers may contribute to the same wait. */
    enum class RGStage : uint32_t
    {
        None = 0,
        Transfer = 1 << 0,
        Compute = 1 << 1,
        VertexInput = 1 << 2,
        Vertex = 1 << 3,
        Fragment = 1 << 4,
        ColorOutput = 1 << 5,
        DepthStencil = 1 << 6
    };

    constexpr RGStage operator|(RGStage a, RGStage b)
    {
        return static_cast<RGStage>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
    }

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

    struct QueueWait
    {
        size_t Producer;
        RGStage Stages;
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
