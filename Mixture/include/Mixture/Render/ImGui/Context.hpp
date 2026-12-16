#pragma once

#include "Mixture/Core/Base.hpp"

namespace Mixture::RHI
{
    class IGraphicsContext;
    class ICommandList;
    class ITexture;
}

namespace Mixture
{
    /** Application-owned Dear ImGui lifecycle and renderer integration interface. */
    class ImGuiContext
    {
    public:
        OPAL_NON_COPIABLE(ImGuiContext);

        ImGuiContext() = default;
        virtual ~ImGuiContext() = default;

        virtual void BeginFrame() = 0;
        virtual void EndFrame() = 0;
        virtual void Render(RHI::ICommandList* commandList) const = 0;

        /** Registers an RHI texture with ImGui's backend and returns an ImTextureID handle. */
        virtual void* GetTextureID(RHI::ITexture* texture) const = 0;

        /** Removes a previously registered ImTextureID handle. */
        virtual void RemoveTextureID(void* textureID) const = 0;

        /** Factory method to create platform-specific ImGui context based on the active graphics context. */
        static Scope<ImGuiContext> Create(void* windowHandle, RHI::IGraphicsContext& graphicsContext);
    };
}
