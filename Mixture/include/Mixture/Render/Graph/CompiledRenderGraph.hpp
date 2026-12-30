#pragma once

#include "Mixture/Render/Graph/RenderGraphDefinitions.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace Mixture
{
    /** Owner-thread timings in milliseconds. Declaration spans first declaration to Compile. */
    struct GraphTimings
    {
        float Declaration = 0;
        float Key = 0;
        float Lookup = 0;
        float Compilation = 0;
        float Instantiation = 0;
    };

    /** Structural data only. No imported pointers, arena storage or executable closures. */
    struct CompiledRenderGraph
    {
        struct Pass
        {
            size_t RecordingIndex;
            Vector<RGBarrier> Barriers;
        };

        Vector<Pass> Passes;
        SubmissionPlan Submissions;
        /** Eligible whole-image clears only. Empty descriptors exclude pinned and imported resources. */
        Vector<RHI::TextureDesc> Attachments;
        Vector<std::pair<int32_t, int32_t>> Lifetimes;
        Vector<Vector<RGResourceHandle>> Releases;
    };

    /** Owner-thread LRU. Returned instances retain their plans independently of eviction. */
    class GraphPlanCache
    {
    public:
        using Hash = size_t (*)(const Vector<uint64_t>&);
        explicit GraphPlanCache(Hash hash = nullptr);

        struct RenderGraphInstance : RGExecutionPlan
        {
            Ref<const CompiledRenderGraph> Plan;
        };

        /** Consume current declarations, propagating validation errors before insertion. */
        RenderGraphInstance Resolve(RGExecutionPlan& frame, QueueMapping queues, uint64_t epoch,
                                    GraphTimings& timings, bool& reused);

    private:
        struct GraphShape
        {
            const RGExecutionPlan& Declarations;
            QueueMapping Queues;
            uint64_t Epoch;
        };

        struct FrameBindings
        {
            RGExecutionPlan& Frame;
        };

        struct Entry
        {
            size_t Digest;
            Vector<uint64_t> Key;
            Ref<const CompiledRenderGraph> Plan;
        };

        void BuildKey(const GraphShape& shape);
        static Ref<const CompiledRenderGraph> CompilePlan(const GraphShape& shape);
        static RenderGraphInstance Instantiate(const CompiledRenderGraph& plan, FrameBindings bindings);

        static constexpr size_t Capacity = 8;
        Hash m_Hash;
        Vector<uint64_t> m_Key;
        Vector<Entry> m_Entries;
    };
}
