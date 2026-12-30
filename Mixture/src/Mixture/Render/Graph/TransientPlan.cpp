#include "mxpch.hpp"
#include "Mixture/Render/Graph/TransientPlan.hpp"
#include <algorithm>

namespace Mixture
{
    TransientPlan PlanRegions(const CompiledRenderGraph& graph, HeapLimits limits)
    {
        TransientPlan plan;
        if (!limits.ReuseColorImages || graph.Attachments.size() != graph.Lifetimes.size())
            return plan;

        // Rebind the very same native image. Exact descriptor identity preserves
        // its memory class, alignment, binding offset and allocation size.
        auto compatible = [&](RGResourceHandle a, RGResourceHandle b)
        {
            const auto& x = graph.Attachments[a.ID];
            const auto& y = graph.Attachments[b.ID];
            return x.Width == y.Width && x.Height == y.Height &&
                   x.PixelFormat == y.PixelFormat && x.Usage == y.Usage;
        };

        // Restrict the proof to one physical queue per occupant. Submission
        // order and the activation barrier then cover every earlier use.
        const auto& batches = graph.Submissions.Batches;
        Vector<bool> eligible(graph.Attachments.size());
        for (size_t i = 0; i < batches.size(); ++i)
        {
            for (const auto& use : batches[i].Uses)
            {
                const auto id = use.Resource.ID;
                const auto first = graph.Lifetimes[id].first;
                const auto& desc = graph.Attachments[id];
                if (first == static_cast<int32_t>(i))
                    eligible[id] = desc.Width && desc.Height && desc.Samples == 1 &&
                        desc.InitialState == RHI::ResourceState::Undefined &&
                        RHI::HasUsage(desc.Usage, RHI::TextureUsage::ColorAttachment) &&
                        use.Access == RGAccess::Write;
                if (first < 0 || batches[first].PhysicalQueue != batches[i].PhysicalQueue ||
                    use.State != RHI::ResourceState::RenderTarget || use.Stages != RGStage::ColorOutput)
                    eligible[id] = false;
            }
        }

        Vector<RGResourceHandle> occupants;
        for (size_t i = 0; i < batches.size(); ++i)
        {
            for (const auto& use : batches[i].Uses)
            {
                const auto next = use.Resource;
                if (!eligible[next.ID] || graph.Lifetimes[next.ID].first != static_cast<int32_t>(i))
                    continue;
                auto region = std::ranges::find_if(occupants, [&](RGResourceHandle previous)
                {
                    const auto last = graph.Lifetimes[previous.ID].second;
                    return last < static_cast<int32_t>(i) &&
                           batches[last].PhysicalQueue == batches[i].PhysicalQueue &&
                           compatible(previous, next);
                });
                if (region == occupants.end())
                    occupants.push_back(next);
                else
                {
                    plan.Aliases.push_back({*region, next});
                    *region = next;
                }
            }
        }
        return plan;
    }
}
