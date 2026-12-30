#include "mxpch.hpp"
#include "Mixture/Render/Graph/CompiledRenderGraph.hpp"
#include "Mixture/Core/Time.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace Mixture
{
    namespace
    {
        size_t HashWords(const Vector<uint64_t>& words)
        {
            size_t result = 0;
            for (const auto word : words)
                result ^= word + 0x9e3779b97f4a7c15ULL + (result << 6) + (result >> 2);
            return result;
        }
    }

    GraphPlanCache::GraphPlanCache(Hash hash) : m_Hash(hash ? hash : HashWords)
    {
        m_Entries.reserve(Capacity);
    }

    void GraphPlanCache::BuildKey(const GraphShape& shape)
    {
        m_Key.clear();
        auto append = [this](auto value) -> void
        { m_Key.push_back(static_cast<uint64_t>(value)); };
        append(shape.Epoch);
        append(shape.Queues.Graphics);
        append(shape.Queues.Compute);
        append(shape.Queues.Transfer);
        append(shape.Declarations.Resources.size());
        for (const auto& node : shape.Declarations.Resources)
        {
            append(node.Handle.ID);
            append(node.Type);
            append(node.TextureDesc.Width);
            append(node.TextureDesc.Height);
            append(node.TextureDesc.PixelFormat);
            append(node.TextureDesc.InitialState);
            append(node.TextureDesc.Usage);
            append(node.TextureDesc.Samples);
            append(node.BufferDesc.Size);
            append(node.BufferDesc.Usage);
        }

        const auto& passes = shape.Declarations.Passes;
        append(passes.size());
        for (const auto& pass : passes)
        {
            append(pass.ParallelRecording);
            append(pass.HasSideEffects);
            append(pass.Root);
            append(pass.Versions.size());
            for (const auto& use : pass.Versions)
            {
                append(use.Version.Resource.ID);
                append(use.Version.Producer);
                append(use.Range.Offset);
                append(use.Range.Count);
                append(use.Write);
            }
            append(pass.Queue);
            append(pass.ExplicitUses.size());
            for (const auto& use : pass.ExplicitUses)
                use.AppendKey(m_Key);
            append(pass.Reads.size());
            for (auto handle : pass.Reads)
                append(handle.ID);
            append(pass.Writes.size());
            for (const auto& write : pass.Writes)
            {
                append(write.Handle.ID);
                append(write.Resolve.ID);
                append(write.ResolveOnly);
                append(write.LoadOp);
                append(write.StoreOp);
            }
            append(pass.BufferWrites.size());
            for (auto handle : pass.BufferWrites)
                append(handle.ID);
        }
    }

    Ref<const CompiledRenderGraph> GraphPlanCache::CompilePlan(const GraphShape& shape)
    {
        RGExecutionPlan scratch;
        scratch.Resources = shape.Declarations.Resources;
        scratch.Passes.reserve(shape.Declarations.Passes.size());
        for (const auto& source : shape.Declarations.Passes)
        {
            auto& pass = scratch.Passes.emplace_back();
            pass.Name = source.Name;
            pass.Queue = source.Queue;
            pass.ExplicitUses = source.ExplicitUses;
            pass.Versions = source.Versions;
            pass.Root = source.Root;
            pass.Reads = source.Reads;
            pass.Writes = source.Writes;
            pass.BufferWrites = source.BufferWrites;
            pass.HasSideEffects = source.HasSideEffects;
        }
        scratch.Compile(shape.Queues);

        auto plan = CreateRef<CompiledRenderGraph>();
        for (auto& pass : scratch.Passes)
            plan->Passes.push_back({pass.RecordingIndex, std::move(pass.Barriers)});
        for (const auto& node : scratch.Resources)
            plan->Lifetimes.emplace_back(node.FirstPassIndex, node.LastPassIndex);
        plan->Attachments.resize(scratch.Resources.size());
        for (const auto& node : scratch.Resources)
        {
            if (node.Type != RGResourceType::Texture || node.FirstPassIndex < 0)
                continue;
            const auto& first = scratch.Passes[node.FirstPassIndex];
            // A smaller companion attachment could restrict the clear area.
            if (first.Writes.size() != 1 || first.Writes.front().Handle != node.Handle ||
                first.Writes.front().LoadOp != RHI::LoadOp::Clear || first.Writes.front().ResolveOnly)
                continue;
            auto& desc = plan->Attachments[node.Handle.ID];
            desc = node.TextureDesc;
            desc.DebugName = {};
        }
        for (const auto& pass : scratch.Passes)
            if (pass.Root == RGRoot::Export || pass.Root == RGRoot::Readback || pass.Root == RGRoot::Presentation)
                for (const auto& write : pass.Writes)
                    plan->Attachments[write.Handle.ID] = {};
        plan->Releases = std::move(scratch.Releases);
        plan->Submissions = std::move(scratch.Submissions);
        return plan;
    }

    GraphPlanCache::RenderGraphInstance GraphPlanCache::Instantiate(const CompiledRenderGraph& plan,
                                                                    FrameBindings bindings)
    {
        RenderGraphInstance instance;
        instance.Releases = plan.Releases;
        instance.Submissions = plan.Submissions;
        instance.Passes.reserve(plan.Passes.size());
        for (const auto& pass : plan.Passes)
        {
            auto& current = instance.Passes.emplace_back(std::move(bindings.Frame.Passes.at(pass.RecordingIndex)));
            current.RecordingIndex = pass.RecordingIndex;
            current.Barriers = pass.Barriers;
        }
        instance.Resources = std::move(bindings.Frame.Resources);
        for (size_t i = 0; i < instance.Resources.size(); ++i)
        {
            auto& node = instance.Resources[i];
            node.FirstPassIndex = plan.Lifetimes[i].first;
            node.LastPassIndex = plan.Lifetimes[i].second;
        }
        return instance;
    }

    GraphPlanCache::RenderGraphInstance GraphPlanCache::Resolve(RGExecutionPlan& frame, QueueMapping queues,
                                                               uint64_t epoch, GraphTimings& timings, bool& reused)
    {
        static const bool disabled = std::getenv("MIXTURE_DISABLE_PLAN_REUSE") != nullptr;
        timings.Compilation = 0;
        reused = false;
        const GraphShape shape{frame, queues, epoch};
        Timer timer;
        BuildKey(shape);
        const auto digest = m_Hash(m_Key);
        timings.Key = timer.Tick() * 1000.f;
        auto found = disabled ? m_Entries.end() : std::ranges::find_if(m_Entries, [&](const Entry& entry)
        {
            return entry.Digest == digest && entry.Key == m_Key;
        });
        reused = found != m_Entries.end();
        if (reused)
            std::rotate(found, found + 1, m_Entries.end());
        timings.Lookup = timer.Tick() * 1000.f;
        Ref<const CompiledRenderGraph> plan;
        if (reused)
            plan = m_Entries.back().Plan;
        else
        {
            plan = CompilePlan(shape);
            if (!disabled)
            {
                if (m_Entries.size() == Capacity)
                    m_Entries.erase(m_Entries.begin());
                m_Entries.push_back({digest, m_Key, plan});
            }
            timings.Compilation = timer.Tick() * 1000.f;
        }
        auto instance = Instantiate(*plan, {frame});
        instance.Plan = std::move(plan);
        timings.Instantiation = timer.ElapsedMillis();
        return instance;
    }
}
