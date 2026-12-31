#include "mxpch.hpp"
#include "Mixture/Assets/ResidencyManager.hpp"

#include <algorithm>
#include <utility>
#include <unordered_set>

namespace Mixture
{
    namespace
    {
        ResidencyStatus Validate(const Demand& demand)
        {
            const auto [kind, first, count] = demand.Desired;
            if (!demand.ID.IsValid() || !count || first > UINT32_MAX - count)
                return ResidencyStatus::Invalid;
            if (kind == DetailKind::Whole)
                return demand.Desired == ResidencyDetail{} ? ResidencyStatus::Pending : ResidencyStatus::Invalid;
            if (kind != DetailKind::Mips && !(kind == DetailKind::MeshLOD && count == 1))
                return ResidencyStatus::Invalid;
            return demand.Fallback == FallbackPolicy::Whole ? ResidencyStatus::Pending : ResidencyStatus::Unsupported;
        }
    }

    struct ResidencyManager::Request
    {
        explicit Request(Demand demand) : Target(demand), Priority(demand.Priority) {}
        Demand Target;
        std::atomic<uint32_t> Priority;
        std::atomic<bool> Released = false;
        std::atomic<ResidencyStatus> Result = ResidencyStatus::Pending;
        bool Collected = false;
    };

    ResidencyManager::Ticket::Ticket(Ref<Request> request) : m_Request(std::move(request)) {}

    ResidencyManager::Ticket::~Ticket()
    {
        CancelRequest(*this);
    }

    auto ResidencyManager::Ticket::operator=(Ticket&& other) noexcept -> Ticket&
    {
        if (this != &other)
        {
            CancelRequest(*this);
            m_Request = std::move(other.m_Request);
        }
        return *this;
    }

    ResidencyStatus ResidencyManager::Ticket::Status() const
    {
        return m_Request ? m_Request->Result.load() : ResidencyStatus::Invalid;
    }

    std::optional<ResidencyDetail> ResidencyManager::Ticket::Effective() const
    {
        switch (Status())
        {
            case ResidencyStatus::Invalid:
            case ResidencyStatus::Unsupported:
            case ResidencyStatus::Stopped:
                return std::nullopt;
            default:
                return ResidencyDetail{};
        }
    }

    auto ResidencyManager::RequestResidency(UUID id, ResidencyDetail target, uint32_t priority, FallbackPolicy fallback) -> Ticket
    {
        auto request = CreateRef<Request>(Demand{id, target, priority, fallback});
        request->Result = Validate(request->Target);
        std::scoped_lock lock(m_Mutex);
        if (!m_Running)
            request->Result = ResidencyStatus::Stopped;
        else if (request->Result == ResidencyStatus::Pending)
            m_Requests.push_back(request);
        return Ticket(std::move(request));
    }

    auto ResidencyManager::RequestAsset(UUID id, uint32_t priority) -> Ticket
    {
        return RequestResidency(id, {}, priority, FallbackPolicy::Reject);
    }

    auto ResidencyManager::RequestMipRange(UUID id, uint32_t first, uint32_t count, uint32_t priority,
                                           FallbackPolicy fallback) -> Ticket
    {
        return RequestResidency(id, {DetailKind::Mips, first, count}, priority, fallback);
    }

    auto ResidencyManager::RequestMeshLOD(UUID id, uint32_t lod, uint32_t priority, FallbackPolicy fallback) -> Ticket
    {
        return RequestResidency(id, {DetailKind::MeshLOD, lod, 1}, priority, fallback);
    }

    void ResidencyManager::SetStreamingPriority(const Ticket& ticket, uint32_t priority)
    {
        if (ticket.m_Request)
            ticket.m_Request->Priority = priority;
    }

    void ResidencyManager::CancelRequest(const Ticket& ticket)
    {
        if (ticket.m_Request)
            ticket.m_Request->Released = true;
    }

    auto ResidencyManager::RegisterDemandProvider(Provider provider) -> Subscription
    {
        if (!provider || !m_Running)
            return {};
        auto subscription = std::make_shared<const Provider>(std::move(provider));
        m_Providers.emplace_back(subscription);
        return subscription;
    }

    void ResidencyManager::StartResidency()
    {
        std::scoped_lock lock(m_Mutex);
        m_Running = true;
    }

    void ResidencyManager::StopResidency()
    {
        std::scoped_lock lock(m_Mutex);
        m_Running = false;
        for (auto& request : m_Requests)
            if (request->Result == ResidencyStatus::Pending)
                request->Result = ResidencyStatus::Cancelled;
        m_Requests.clear();
        m_Providers.clear();
        m_Demand.clear();
    }

    void ResidencyManager::CollectDemand(const std::function<Admission(UUID, uint32_t)>& start,
                           const std::function<void(UUID)>& release,
                           const std::function<void(std::vector<Demand>&)>& expand)
    {
        decltype(m_Demand) next;
        std::unordered_set<UUID> fresh;
        std::unordered_multimap<UUID, Ref<Request>> outstanding;
        auto add = [&](Demand demand)
        {
            if (Validate(demand) != ResidencyStatus::Pending)
                return;
            auto& entry = next[demand.ID];
            ++entry.DemandCount;
            entry.Priority = std::max(entry.Priority, demand.Priority);
            entry.Desired.push_back(demand.Desired);
            entry.Effective = ResidencyDetail{};
        };

        std::erase_if(m_Providers, [](const auto& provider) { return provider.expired(); });
        const auto providers = m_Providers;
        for (const auto& weak : providers)
            if (auto provider = weak.lock())
                for (const auto& demand : (*provider)())
                    add(demand);

        {
            std::scoped_lock lock(m_Mutex);
            std::erase_if(m_Requests, [&](const auto& request)
            {
                if (request->Released)
                {
                    if (request->Result == ResidencyStatus::Pending)
                        request->Result = ResidencyStatus::Cancelled;
                    return true;
                }
                auto demand = request->Target;
                demand.Priority = request->Priority;
                add(demand);
                if (!request->Collected)
                    fresh.insert(demand.ID);
                else if (request->Result == ResidencyStatus::Pending)
                    outstanding.emplace(demand.ID, request);
                request->Collected = true;
                return false;
            });
        }

        // Expand after aggregating live roots, before releasing last frame's work.
        std::vector<Demand> demands;
        for (const auto& [id, entry] : next)
            demands.push_back({id, {}, entry.Priority});
        const auto roots = demands.size();
        expand(demands);
        for (size_t i = roots; i < demands.size(); ++i)
        {
            const auto& demand = demands[i];
            add(demand);
        }

        for (const auto& [id, previous] : m_Demand)
            if (!next.contains(id))
                release(id);

        std::vector<UUID> order;
        for (const auto& [id, entry] : next)
            order.push_back(id);
        std::sort(order.begin(), order.end(), [&](UUID a, UUID b)
        {
            return next.at(a).Priority > next.at(b).Priority;
        });
        for (UUID id : order)
        {
            const auto prior = m_Demand.find(id);
            if (!fresh.contains(id) && prior != m_Demand.end() && (prior->second.Pending || prior->second.Failed))
                continue;

            const auto admission = start(id, next.at(id).Priority);
            next.at(id).Failed = admission == Admission::Failed;
            if (admission == Admission::Existing)
                continue;

            // No job or resident survived from the last boundary. A replacement
            // read belongs to the new tickets alone, even if it completes inline.
            const auto [begin, end] = outstanding.equal_range(id);
            for (auto it = begin; it != end; ++it)
            {
                const auto& request = it->second;
                request->Result = request->Released ? ResidencyStatus::Cancelled : ResidencyStatus::Failed;
            }
        }

        std::scoped_lock lock(m_Mutex);
        m_Demand.swap(next);
    }

    void ResidencyManager::CompleteDemand(const std::function<ResidencyStatus(UUID)>& observe)
    {
        std::unordered_map<UUID, ResidencyStatus> results;
        // Only the application thread mutates the collected set.
        for (const auto& [id, entry] : m_Demand)
            results[id] = entry.Failed ? ResidencyStatus::Failed : observe(id);

        std::scoped_lock lock(m_Mutex);
        for (auto [id, status] : results)
        {
            auto& entry = m_Demand.at(id);
            entry.Failed = status == ResidencyStatus::Failed;
            if (status == ResidencyStatus::Pending)
                entry.Pending = ResidencyDetail{};
        }
        for (const auto& request : m_Requests)
            if (request->Collected && request->Result == ResidencyStatus::Pending)
                request->Result = request->Released ? ResidencyStatus::Cancelled : results.at(request->Target.ID);
    }

    ResidencySnapshot ResidencyManager::DemandSnapshot(UUID id) const
    {
        std::scoped_lock lock(m_Mutex);
        auto it = m_Demand.find(id);
        return it == m_Demand.end() ? ResidencySnapshot{} : it->second;
    }
}
