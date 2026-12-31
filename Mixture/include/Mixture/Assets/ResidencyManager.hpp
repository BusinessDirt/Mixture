#pragma once

#include "Mixture/Assets/IAsset.hpp"
#include "Mixture/Render/Material.hpp"
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace Mixture
{
    enum class DetailKind { Whole, Mips, MeshLOD };
    struct ResidencyDetail
    {
        DetailKind Kind = DetailKind::Whole;
        uint32_t First = 0, Count = 1;
        bool operator==(const ResidencyDetail&) const = default;
    };
    enum class FallbackPolicy { Reject, Whole };
    enum class ResidencyStatus { Pending, Published, Cancelled, Failed, Unsupported, Invalid, Stopped };
    struct StreamingCapabilities
    {
        bool Whole = true, MipRanges = false, MeshLOD = false;
    };
    struct Demand
    {
        UUID ID;
        ResidencyDetail Desired{};
        uint32_t Priority = 0;
        FallbackPolicy Fallback = FallbackPolicy::Reject;
    };
    /** Application-thread limits. Each preparation and callback is non-preemptive. */
    struct PublicationBudget
    {
        size_t Candidates = 8;
        std::chrono::microseconds Preparation{2000};
        std::chrono::microseconds Notifications{500};
    };

    struct PublicationReport
    {
        size_t Published = 0, Notified = 0, Deferred = 0;
        size_t AdmissionScans = 0;
        bool Pressure = false;
    };

    /** Strong pin on a selected revision. Empty for a nonresident UUID.
     * Release before device destruction. For materials use the captured Bindings
     * below. The live material object follows later dependency replacements.
     */
    struct RevisionPin
    {
        Ref<const IAsset> Asset;
        uint64_t Generation = 0, Revision = 0;
        MaterialBindings Bindings{};
    };

    struct ResidencySnapshot
    {
        size_t DemandCount = 0;
        uint32_t Priority = 0;
        std::vector<ResidencyDetail> Desired;
        std::optional<ResidencyDetail> Effective, Pending, Active;
        bool Failed = false;
        uint64_t Revision = 0;
        Ref<const IAsset> Pin;
        /** Dependencies pinned at Revision, independent of subsequent material updates. */
        MaterialBindings Bindings{};
    };

    /** Independent whole-asset requests. The owning AssetManager pumps them at publication. */
    class ResidencyManager
    {
        struct Request;

    public:
        /** Move-only demand. Destruction releases demand even after publication.
         * Poll Status from any thread. Admission errors are immediate, accepted
         * tickets transition once on the application thread, including shutdown.
         */
        class Ticket
        {
            friend class ResidencyManager;
            Ref<Request> m_Request;
            explicit Ticket(Ref<Request> request);

        public:
            Ticket(Ticket&&) noexcept = default;
            Ticket& operator=(Ticket&& other) noexcept;
            ~Ticket();
            ResidencyStatus Status() const;
            std::optional<ResidencyDetail> Effective() const;
        };

        /** Thread-safe. Higher priority wins. Partial targets require explicit whole fallback. */
        [[nodiscard]] Ticket RequestResidency(UUID id, ResidencyDetail target, uint32_t priority, FallbackPolicy fallback);
        /** Thread-safe whole request. Unknown catalog entries fail at publication. */
        [[nodiscard]] Ticket RequestAsset(UUID id, uint32_t priority = 0);
        /** Thread-safe zero-based range. Zero count and overflowing ranges are invalid. */
        [[nodiscard]] Ticket RequestMipRange(UUID id, uint32_t first, uint32_t count, uint32_t priority = 0,
                                             FallbackPolicy fallback = FallbackPolicy::Reject);
        /** Thread-safe zero-based LOD request. UINT32_MAX is reserved. */
        [[nodiscard]] Ticket RequestMeshLOD(UUID id, uint32_t lod, uint32_t priority = 0,
                                            FallbackPolicy fallback = FallbackPolicy::Reject);
        /** Thread-safe support snapshot for this implementation. */
        static StreamingCapabilities GetStreamingCapabilities() { return {}; }
        /** Thread-safe update for the next collection. */
        static void SetStreamingPriority(const Ticket& ticket, uint32_t priority);
        /** Thread-safe, idempotent release of this demand only. Pins remain valid. */
        static void CancelRequest(const Ticket& ticket);

        using Provider = std::function<std::vector<Demand>()>;
        using Subscription = std::shared_ptr<const Provider>;
        /** Register and release on the application thread. Reset before destroying
         * captures. Providers supply a fresh demand set at each publication boundary.
         */
        [[nodiscard]] Subscription RegisterDemandProvider(Provider provider);

    protected:
        void StartResidency();
        void StopResidency();
        enum class Admission { Existing, Started, Failed };
        void CollectDemand(const std::function<Admission(UUID, uint32_t)>& start,
                           const std::function<void(UUID)>& release,
                           const std::function<void(std::vector<Demand>&)>& expand);
        void CompleteDemand(const std::function<ResidencyStatus(UUID)>& observe);
        ResidencySnapshot DemandSnapshot(UUID id) const;

    private:
        mutable std::mutex m_Mutex;
        bool m_Running = false;
        std::vector<Ref<Request>> m_Requests;
        std::vector<std::weak_ptr<const Provider>> m_Providers;
        std::unordered_map<UUID, ResidencySnapshot> m_Demand;
    };
}
