#pragma once

#include "Mixture/Render/RHI/CommandBatch.hpp"
#include "Mixture/Render/RHI/Completion.hpp"

#include <stdexcept>
#include <optional>

namespace Mixture::RHI
{
    /** Application-thread state of one exclusive allocation after its last submitted use. */
    struct AccessState
    {
        ResourceState Layout;
        RGStage Stages;
        RGAccess Access;
        uint32_t Owner;
    };

    /** Explicit first import. An empty token asserts CPU readiness. The owner must
     * identify a physical queue on this device. A supplied token must already have
     * been accepted on that queue. Later imports always use the published history.
     */
    struct ExternalState
    {
        AccessState Access;
        QueueToken Submitted;

        /** A new allocation with no prior GPU owner. */
        static ExternalState HostReady()
        {
            return {{ResourceState::Undefined, RGStage::None, RGAccess::None, 0}, {}};
        }
    };

    struct ResourceHistory;
    using ResourceId = Ref<ResourceHistory>;

    /** No resource pointer is stored. Each allocation generation has a distinct
     * shared identity, so a delayed upload cannot update a recycled address.
     */
    struct ResourceHistory
    {
        std::optional<AccessState> Last;
        CompletionSet Readers;
        QueueToken Writer;
        bool Released = false;

        /** Publish after successful native submission. A release remains unusable
         * after partial failure until its paired acquire is accepted.
         */
        static void Export(const ResourceId& id, const AccessState& access, QueueToken token)
        {
            auto state = access;
            if (!id || !token.Value || token.Queue != state.Owner || token.Queue >= CompletionSet::Capacity)
                throw std::invalid_argument("Resource history requires the owner's submitted token");
            if (state.Access == RGAccess::Read)
            {
                id->Readers.Include(token);
                if (id->Last && id->Last->Access == RGAccess::Read &&
                    id->Last->Owner == state.Owner && id->Last->Layout == state.Layout)
                    state.Stages = state.Stages | id->Last->Stages;
            }
            else
            {
                id->Readers = {};
                id->Writer = token;
            }
            id->Last = state;
            id->Released = false;
        }
    };

    /** Lazy per-allocation identity. Only the application thread publishes or
     * resolves history. Transient allocations do not allocate tracking records.
     */
    class TrackedResource
    {
    public:
        ResourceId History()
        {
            if (!m_History)
                m_History = CreateRef<ResourceHistory>();
            return m_History;
        }

    protected:
        TrackedResource() = default;
        TrackedResource(const TrackedResource&) {}
        TrackedResource& operator=(const TrackedResource& other)
        {
            if (this != &other)
                m_History.reset();
            return *this;
        }

    private:
        ResourceId m_History;
    };
}
