#pragma once
#if defined(OPAL_PLATFORM_DARWIN)

#include "Mixture/Render/ImGui/Context.hpp"
#include "Platform/Metal/Definitions.hpp"

namespace Mixture::Metal
{
    class Context;

    /**
     * @brief Metal implementation of Dear ImGui context integration.
     */
    class ImGuiContext : public Mixture::ImGuiContext
    {
    public:
        ImGuiContext(void* windowHandle, RHI::IGraphicsContext& graphicsContext);
        ~ImGuiContext() override;

        void BeginFrame() override;
        void EndFrame() override;
        void Render(RHI::ICommandList* commandList) const override;

        void* GetTextureID(RHI::ITexture* texture) const override;
        void RemoveTextureID(void* textureID) const override;

    private:
        Context* m_GraphicsContext = nullptr;
        bool m_PlatformInitialized = false;
        bool m_RendererInitialized = false;
        bool m_FrameActive = false;
    };
}

#endif
