#pragma once

#include "Mixture/Render/Graph/SubmissionPlan.hpp"
#include "Mixture/Render/RHI/ResourceHistory.hpp"

#include <optional>
#include <stdexcept>

namespace Mixture
{
    struct RGResourceNode;
    namespace RHI { class IGraphicsContext; }

    /** Frame-local specialization of a structural plan. Binary semaphores cannot
     * be attached retroactively to a producer, so enqueue one ordered signal
     * batch per prior queue. Include ownership releases there when required.
     */
    class ResourceHandoffs
    {
    public:
        struct Source
        {
            QueueKind Queue;
            uint32_t Physical;
            Vector<RGBarrier> Releases;
        };

        explicit ResourceHandoffs(QueueMapping queues) : m_Queues(queues) {}

        /** Check caller-supplied readiness before flushing uploads or issuing releases.
         * Internally published states, including post-upload layouts, are authoritative.
         */
        void ValidateExternal(const RHI::ExternalState& initial, const RGResourceNode& node,
                              const RHI::IGraphicsContext& context) const;

        /** Patch the first transition in the frame copy, preserving widened reader masks. */
        void Resolve(const RHI::RangeHistory* id, const std::optional<RHI::ExternalState>& initial,
                     RGBarrier& barrier, Vector<QueueWait>& waits)
        {
            if (id->Released && (id->Released->Destination.Owner != barrier.DestinationQueue ||
                id->Released->Destination.Layout != barrier.After))
                throw std::logic_error("Retry the pending acquire on its original queue and layout");
            if (!id->Released && !id->Last && !initial)
                throw std::invalid_argument("Persistent import requires initial state and readiness");
            const auto state = id->Released ? id->Released->Source :
                (id->Last ? *id->Last : initial->Access);
            if (state.Access == RGAccess::None)
                return;

            barrier.Before = state.Layout;
            barrier.SourceStages = state.Stages;
            barrier.SourceAccess = state.Access;
            barrier.SourceQueue = state.Owner;
            auto depend = [&](uint32_t queue) -> Source&
            {
                auto index = SourceIndex(queue);
                for (auto& wait : waits)
                {
                    if (wait.Producer == index)
                    {
                        wait.Stages = wait.Stages | barrier.DestinationStages;
                        return Sources[index];
                    }
                }
                waits.push_back({index, barrier.DestinationStages});
                return Sources[index];
            };
            if (id->Released)
                depend(id->Released->Token.Queue); // Ordered signal only. Never release twice.
            else if (barrier.CrossesQueue())
                depend(state.Owner).Releases.push_back(barrier);

            // A queue signal follows every previously accepted value on that
            // queue. Local dependencies use the incoming memory barrier only.
            if (id->Writer.Value && id->Writer.Queue != barrier.DestinationQueue)
                depend(id->Writer.Queue);
            if (barrier.DestinationAccess != RGAccess::Read)
                for (uint32_t queue = 0; queue < RHI::CompletionSet::Capacity; ++queue)
                    if (queue != barrier.DestinationQueue && id->Readers.Value(queue))
                        depend(queue);
        }

        Vector<Source> Sources;

    private:
        size_t SourceIndex(uint32_t queue)
        {
            for (size_t i = 0; i < Sources.size(); ++i)
                if (Sources[i].Physical == queue)
                    return i;
            for (auto kind : {QueueKind::Graphics, QueueKind::Compute, QueueKind::Transfer})
            {
                if (m_Queues.Resolve(kind) != queue)
                    continue;
                Sources.push_back({kind, queue, {}});
                return Sources.size() - 1;
            }
            throw std::invalid_argument("External resource owner is not a command queue");
        }

        QueueMapping m_Queues;
    };
}
