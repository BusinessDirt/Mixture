#pragma once

/**
 * @file InspectorPanel.hpp
 * @brief Panel responsible for inspecting and editing properties of selected scene entities and components.
 */

#include "Panels/IEditorPanel.hpp"
#include "EditorContext.hpp"
#include "Mixture/Scene/Entity.hpp"
#include "Mixture/Scene/Components.hpp"

#include <memory>
#include <string>

namespace Mixture
{
    /**
     * @brief Panel responsible for inspecting and editing entity component properties.
     */
    class InspectorPanel final : public IEditorPanel
    {
    public:
        explicit InspectorPanel(Ref<EditorContext> context);
        ~InspectorPanel() override = default;

        void OnDrawImGui() override;

    private:
        void DrawComponents(Entity entity);
        
        template<typename T, typename UIFunc>
        static void DrawComponentUI(const std::string& name, Entity entity, UIFunc uiFunc);

        static void DrawVec3Control(const std::string& label, glm::vec3& values, float resetValue = 0.0f, float columnWidth = 100.0f);

    private:
        Ref<EditorContext> m_Context;
    };
}
