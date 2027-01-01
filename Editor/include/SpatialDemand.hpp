#pragma once
#include "Mixture/Assets/AssetManager.hpp"
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <optional>
#include <unordered_map>

namespace Mixture
{
	/** Frame-local aggregation. Predict up to four world units ahead and keep a two-unit hysteresis band. */
	class SpatialDemand
	{
	public:
		void Begin(glm::vec3 eye)
		{
			m_Distances.clear();
			std::erase_if(m_Cooldown, [](auto& pair)
						  { return pair.second == 0; });
			for (auto& item : m_Cooldown)
				--item.second;
			m_Eye = eye;
			m_Predicted = eye;
			if (m_Previous)
			{
				const auto delta = eye - *m_Previous;
				const float length = glm::length(delta);
				if (std::isfinite(length) && length > 0)
					m_Predicted += delta * std::min(4.f / length, 4.f);
			}
			m_Previous = eye;
		}

		void Add(UUID id, glm::vec3 point)
		{
			const float distance = std::min(glm::distance(point, m_Eye), glm::distance(point, m_Predicted));
			if (!std::isfinite(distance) || !id.IsValid())
				return;
			auto [it, inserted] = m_Distances.try_emplace(id, distance);
			if (!inserted)
				it->second = std::min(it->second, distance);
		}

		uint32_t Desired(UUID id, uint32_t current) const
		{
			const auto it = m_Distances.find(id);
			if (it == m_Distances.end())
				return current;
			if (it->second < 8)
				return 0;
			if (it->second > 10)
				return 1;
			return current;
		}

		void Apply(AssetManager& assets)
		{
			size_t remaining = 2;
			for (const auto& [id, distance] : m_Distances)
			{
				auto state = assets.QueryResidency(id);
				if (!state.Active || state.Active->Kind != DetailKind::MeshLOD)
					continue;
				const auto current = state.Pending.value_or(*state.Active).First;
				const auto desired = Desired(id, current);
				if (desired == current)
					continue;
				if (state.Pending)
				{
					// A level-zero read can also be a watcher reload. Never interrupt it.
					if (current == 1 && desired == state.Active->First)
						assets.CancelLoad(id);
					continue;
				}
				if (remaining && !m_Cooldown.contains(id) && assets.ReplaceCookedLevel(id, desired))
				{
					--remaining;
					m_Cooldown[id] = 8;
				}
			}
		}

	private:
		std::optional<glm::vec3> m_Previous;
		glm::vec3 m_Eye{}, m_Predicted{};
		std::unordered_map<UUID, unsigned> m_Cooldown;
		std::unordered_map<UUID, float> m_Distances;
	};
} // namespace Mixture
