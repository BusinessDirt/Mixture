#pragma once

#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Entity.hpp"
#include "Mixture/Assets/AssetRegistry.hpp"
#include <optional>
#include <deque>
#include <functional>
#include <utility>
#include <vector>

namespace Mixture
{
	/** Drag payload copied by ImGui. Always resolve its ID again at the edit boundary. */
	struct AssetDrag
	{
		UUID ID = 0;
		AssetType Type = AssetType::None;
	};

	class EditorContext
	{
	public:
		explicit EditorContext(Ref<Scene> scene) : m_Scene(std::move(scene)) {}

		void SetScene(Ref<Scene> scene)
		{
			m_Edits.clear();
			m_Undo.clear();
			m_Redo.clear();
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

		/** Owner-thread operation. Invalid, stale and mismatched drops leave history unchanged. */
		bool Assign(UUID id, AssetDrag drag)
		{
			if (!m_Scene || (drag.Type != AssetType::Mesh && drag.Type != AssetType::Material && drag.Type != AssetType::AudioClip && drag.Type != AssetType::Script) ||
				!AssetRegistry::Get().Matches(drag.ID, drag.Type))
				return false;
			auto entity = m_Scene->GetEntityByUUID(id);
			auto* renderer = entity.IsValid() ? entity.TryGetComponent<MeshRendererComponent>() : nullptr;
			if (!renderer)
				return false;
			const bool mesh = drag.Type == AssetType::Mesh;
			auto& slot = drag.Type == AssetType::Script ? renderer->ScriptID : mesh							   ? renderer->MeshID
																		   : drag.Type == AssetType::AudioClip ? renderer->TriggerClip
																											   : renderer->MaterialID;
			if (slot == drag.ID)
				return false;
			m_Undo.push_back({id, drag.Type, slot, drag.ID});
			if (m_Undo.size() > 128)
				m_Undo.pop_front();
			m_Redo.clear();
			slot = drag.ID;
			return true;
		}

		bool UndoAssignment()
		{
			return Replay(m_Undo, m_Redo, true);
		}

		bool RedoAssignment()
		{
			return Replay(m_Redo, m_Undo, false);
		}

	private:
		struct Assignment
		{
			UUID EntityID;
			AssetType Type;
			UUID Before, After;
		};

		std::deque<Assignment> m_Undo, m_Redo;

		bool Replay(std::deque<Assignment>& from, std::deque<Assignment>& to, bool undo)
		{
			while (!from.empty() && m_Scene)
			{
				const auto edit = from.back();
				from.pop_back();
				auto entity = m_Scene->GetEntityByUUID(edit.EntityID);
				auto* renderer = entity.IsValid() ? entity.TryGetComponent<MeshRendererComponent>() : nullptr;
				if (!renderer)
					continue;
				auto& slot = edit.Type == AssetType::Script ? renderer->ScriptID : edit.Type == AssetType::Mesh	   ? renderer->MeshID
																			   : edit.Type == AssetType::AudioClip ? renderer->TriggerClip
																												   : renderer->MaterialID;
				if (slot != (undo ? edit.After : edit.Before))
					continue;
				slot = undo ? edit.Before : edit.After;
				to.push_back(edit);
				return true;
			}
			return false;
		}

		Ref<Scene> m_Scene;
		std::vector<std::function<void(EditorContext&)>> m_Edits;
		std::optional<UUID> m_Selected;
	};
} // namespace Mixture
