#pragma once

#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Entity.hpp"
#include <optional>

namespace Mixture
{
    class EditorContext
    {
    public:
        explicit EditorContext(Ref<Scene> scene) : m_Scene(std::move(scene)) {}

        void SetScene(Ref<Scene> scene)
        {
            m_Selected.reset();
            m_Scene = std::move(scene);
        }

        const Ref<Scene>& GetScene() const { return m_Scene; }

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
        std::optional<UUID> m_Selected;
    };
}
