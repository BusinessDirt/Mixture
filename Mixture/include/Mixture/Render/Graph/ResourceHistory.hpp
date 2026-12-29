#pragma once

#include "Mixture/Render/Graph/SubmissionPlan.hpp"
#include "Mixture/Render/RHI/ResourceHistory.hpp"

#include <optional>
#include <stdexcept>

namespace Mixture
{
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

        /** Patch the first transition in the frame copy, preserving widened reader masks. */
        void Resolve(const RHI::ResourceId& id, const std::optional<RHI::ExternalState>& initial,
                     RGBarrier& barrier, Vector<QueueWait>& waits)
        {
            if (id->Released)
                throw std::logic_error("Incomplete ownership transfer after rejected submission");
            if (!id->Last && !initial)
                throw std::invalid_argument("Persistent import requires initial state and readiness");
            const auto state = id->Last ? *id->Last : initial->Access;
            if (!id->Last && initial->Submitted.Value && initial->Submitted.Queue != state.Owner)
                throw std::invalid_argument("External submission token belongs to another queue");
            if (state.Access == RGAccess::None)
            {
                if (state.Layout != RHI::ResourceState::Undefined || state.Stages != RGStage::None ||
                    (!id->Last && initial->Submitted.Value))
                    throw std::invalid_argument("Unowned allocations require host readiness and undefined layout");
                return;
            }
            if (state.Stages == RGStage::None || state.Layout == RHI::ResourceState::Undefined)
                throw std::invalid_argument("Incomplete external access state");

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
            if (state.Owner != barrier.DestinationQueue)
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
