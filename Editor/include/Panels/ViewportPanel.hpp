#pragma once
#include <functional>

#include "Panels/IEditorPanel.hpp"
#include "Mixture/Render/RHI/ITexture.hpp"
#include "Mixture/Render/RHI/IGraphicsDevice.hpp"
#include <glm/glm.hpp>

namespace Mixture
{
    /**
     * @brief Panel responsible for displaying the main 3D/2D game viewport.
     */
    class ViewportPanel final : public IEditorPanel
    {
    public:
        using Prepare = std::function<void*(uint32_t, uint32_t)>;
        explicit ViewportPanel(Prepare prepare)
            : IEditorPanel("Viewport", true), m_Prepare(std::move(prepare)) {}

        void OnDrawImGui() override;

        /** Returns the size of the viewport rendering area. */
        OPAL_NODISCARD glm::vec2 GetViewportSize() const { return m_ViewportSize; }

        /** Returns whether the viewport window is currently focused. */
        OPAL_NODISCARD bool IsFocused() const { return m_IsFocused; }

        /** Returns whether the cursor is hovering over the viewport. */
        OPAL_NODISCARD bool IsHovered() const { return m_IsHovered; }

    private:
        glm::vec2 m_ViewportSize{ 0.0f, 0.0f };
        glm::vec2 m_ViewportBounds[2]{ { 0.0f, 0.0f }, { 0.0f, 0.0f } };

        Prepare m_Prepare;
        bool m_IsFocused = false;
        bool m_IsHovered = false;
    };
}
