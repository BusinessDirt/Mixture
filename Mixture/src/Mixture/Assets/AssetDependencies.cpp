#include "mxpch.hpp"
#include "Mixture/Assets/AssetDependencies.hpp"

#include <algorithm>
#include <utility>

namespace Mixture
{
    void AssetDependencies::Replace(UUID id, uint64_t revision, std::vector<AssetDependency> edges)
    {
        for (const auto& edge : Edges(id))
        {
            auto it = m_Reverse.find(edge.ID);
            if (it != m_Reverse.end() && it->second.erase(id) && it->second.empty())
                m_Reverse.erase(it);
        }
        std::erase_if(edges, [](const auto& edge) { return edge.Kind == DependencyKind::BuildOnly; });
        if (edges.empty())
        {
            m_Forward.erase(id);
            return;
        }
        for (const auto& edge : edges)
            m_Reverse[edge.ID].insert(id);
        m_Forward[id] = {revision, std::move(edges), {}};
    }

    const std::vector<AssetDependency>& AssetDependencies::Edges(UUID id) const
    {
        static const std::vector<AssetDependency> empty;
        const auto it = m_Forward.find(id);
        return it == m_Forward.end() ? empty : it->second.Edges;
    }

    const std::unordered_set<UUID>& AssetDependencies::Dependents(UUID id) const
    {
        static const std::unordered_set<UUID> empty;
        const auto it = m_Reverse.find(id);
        return it == m_Reverse.end() ? empty : it->second;
    }

    ActivationSet AssetDependencies::ResolveDependencies(UUID id, uint64_t revision) const
    {
        auto root = m_Forward.find(id);
        if (root == m_Forward.end() || root->second.Revision != revision)
            return {};
        auto result = root->second;
        std::unordered_set<UUID> finished;
        std::unordered_set<UUID> visiting;
        std::vector<size_t> cursors;
        auto& path = result.Cycle;
        path.push_back(id);
        visiting.insert(id);
        cursors.push_back(0);
        while (!path.empty())
        {
            const auto& edges = Edges(path.back());
            if (cursors.back() == edges.size())
            {
                finished.insert(path.back());
                visiting.erase(path.back());
                path.pop_back();
                cursors.pop_back();
                continue;
            }
            const auto& edge = edges[cursors.back()++];
            if (edge.Kind != DependencyKind::Required || finished.contains(edge.ID))
                continue;
            if (!visiting.insert(edge.ID).second)
            {
                path.erase(path.begin(), std::find(path.begin(), path.end(), edge.ID));
                path.push_back(edge.ID);
                return result;
            }
            path.push_back(edge.ID);
            cursors.push_back(0);
        }
        return result;
    }
}
