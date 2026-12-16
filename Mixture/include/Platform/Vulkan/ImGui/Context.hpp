#pragma once

#include "Mixture/Render/ImGui/Context.hpp"
#include "Platform/Vulkan/Definitions.hpp"

namespace Mixture::Vulkan
{
    class Context;

    /**
     * @brief Vulkan implementation of Dear ImGui context integration.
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
        VkFormat m_ColorFormat = VK_FORMAT_UNDEFINED;
        VkPipelineRenderingCreateInfo m_PipelineInfo{};
        bool m_PlatformInitialized = false;
        bool m_RendererInitialized = false;
        bool m_FrameActive = false;
    };
}
