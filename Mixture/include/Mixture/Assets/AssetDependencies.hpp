#pragma once

#include "Mixture/Assets/RuntimeAssets.hpp"
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Mixture
{
    struct ActivationSet
    {
        uint64_t Revision = 0;
        std::vector<AssetDependency> Edges;
        std::vector<UUID> Cycle;
    };

    /** Application-owned graph. Keep staged edges separate until publication. */
    class AssetDependencies
    {
    public:
        /** Replace all outgoing runtime edges. Empty removes the record. */
        void Replace(UUID id, uint64_t revision, std::vector<AssetDependency> edges);
        /** Keep unchanged edges when a dependency replacement advances a material. */
        void AdvanceRevision(UUID id, uint64_t revision)
        {
            m_Forward.at(id).Revision = revision;
        }
        /** Return direct bindings and a closed required-cycle path if invalid.
         * Missing or superseded records return revision zero. */
        ActivationSet ResolveDependencies(UUID id, uint64_t revision) const;
        /** Borrow until the next mutation. */
        const std::unordered_set<UUID>& Dependents(UUID id) const;
        /** Borrow runtime edges until the next mutation. */
        const std::vector<AssetDependency>& Edges(UUID id) const;

    private:
        std::unordered_map<UUID, ActivationSet> m_Forward;
        std::unordered_map<UUID, std::unordered_set<UUID>> m_Reverse;
    };
}
