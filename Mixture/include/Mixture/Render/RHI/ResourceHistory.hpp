#pragma once

#include "Mixture/Render/RHI/CommandBatch.hpp"
#include "Mixture/Render/RHI/Completion.hpp"

#include <stdexcept>
#include <optional>
#include <map>
#include <memory>
#include <iterator>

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

    struct PendingAcquire
    {
        AccessState Source;
        AccessState Destination;
        QueueToken Token;
        // Vulkan requires the acquire to match this exact release, even if
        // the history table contains older boundaries inside the interval.
        uint64_t Offset;
        uint64_t Count;
    };

    struct RangeHistory
    {
        std::optional<AccessState> Last;
        CompletionSet Readers;
        QueueToken Writer;
        std::optional<PendingAcquire> Released;

        /** Publish an accepted use. Callers preallocate every affected segment. */
        void Publish(AccessState state, QueueToken token)
        {
            if (state.Access == RGAccess::Read)
            {
                Readers.Include(token);
                if (Last && Last->Access == RGAccess::Read &&
                    Last->Owner == state.Owner && Last->Layout == state.Layout)
                    state.Stages = state.Stages | Last->Stages;
            }
            else
            {
                Readers = {};
                Writer = token;
            }
            Last = state;
            Released.reset();
        }
    };

    /** One identity per allocation generation. The base covers byte zero and
     * each additional boundary starts a disjoint interval of identical history.
     */
    struct ResourceHistory : RangeHistory
    {
        // Optional allocation owner for transfers retained independently of the RHI wrapper.
        std::weak_ptr<void> UploadDestination;
        std::map<uint64_t, RangeHistory> Boundaries;

        void Split(uint64_t offset)
        {
            if (offset)
            {
                auto next = Boundaries.lower_bound(offset);
                if (next == Boundaries.end() || next->first != offset)
                    Boundaries.emplace_hint(next, offset, next == Boundaries.begin()
                        ? static_cast<const RangeHistory&>(*this) : std::prev(next)->second);
            }
        }

        /** Visit intersections with a nonempty half-open range. Split before publishing. */
        void Visit(uint64_t offset, uint64_t count, auto visit)
        {
            auto next = Boundaries.upper_bound(offset);
            RangeHistory* current = next == Boundaries.begin() ? this : &std::prev(next)->second;
            const auto end = offset + count;
            while (next != Boundaries.end() && next->first < end)
            {
                visit(*current, offset, next->first - offset);
                offset = next->first;
                current = &next++->second;
            }
            visit(*current, offset, end - offset);
        }

        /** Whole-allocation publication by a native uploader. */
        static void Export(const ResourceId& id, const AccessState& state, QueueToken token)
        {
            if (!id || !token.Value || token.Queue != state.Owner || token.Queue >= CompletionSet::Capacity)
                throw std::invalid_argument("Resource history requires the owner's submitted token");
            id->Boundaries.clear();
            id->Publish(state, token);
        }
    };

    /** Lazy per-allocation identity. Only the application thread publishes or
     * resolves history. Transient allocations do not allocate tracking records.
     */
    class TrackedResource
    {
    public:
        /** Observe native upload retention without allocating history or extending lifetime. */
        std::weak_ptr<void> UploadDestination() const
        {
            return m_History ? m_History->UploadDestination : std::weak_ptr<void>{};
        }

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
