#pragma once

#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Entity.hpp"
#include <optional>
#include <functional>
#include <utility>
#include <vector>

namespace Mixture
{
	class EditorContext
	{
	public:
		explicit EditorContext(Ref<Scene> scene) : m_Scene(std::move(scene)) {}

		void SetScene(Ref<Scene> scene)
		{
			m_Edits.clear();
            m_Selected.reset();
			m_Scene = std::move(scene);
		}

		const Ref<Scene>& GetScene() const
		{
			return m_Scene;
		}

		/** Queue an owner-thread edit for the next boundary. Replacement cancels pending edits. */
        void Defer(std::function<void(EditorContext&)> edit)
        {
            m_Edits.push_back(std::move(edit));
        }

        /** Apply edits in order before simulation, including frames without ticks. */
        void ApplyEdits()
        {
            auto scene = m_Scene;
            for (auto& edit : std::exchange(m_Edits, {}))
            {
                if (scene != m_Scene)
                    break;
                edit(*this);
            }
        }

        void Select(Entity entity)
		{
			m_Selected.reset();
			if (m_Scene && entity.GetScene() == m_Scene.get() && entity.IsValid())
				m_Selected = entity.GetUUID();
		}

		Entity GetSelectedEntity() const
		{
			return m_Selected ? m_Scene->GetEntityByUUID(*m_Selected) : Entity{};
		}

	private:
		Ref<Scene> m_Scene;
        std::vector<std::function<void(EditorContext&)>> m_Edits;
		std::optional<UUID> m_Selected;
	};
} // namespace Mixture
