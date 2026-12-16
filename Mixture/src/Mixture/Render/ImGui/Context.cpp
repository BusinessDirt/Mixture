#include "mxpch.hpp"
#include "Mixture/Render/ImGui/Context.hpp"
#include "Mixture/Render/RHI/IGraphicsContext.hpp"

#include "Platform/Vulkan/ImGui/Context.hpp"

#if defined(OPAL_PLATFORM_DARWIN)
    #include "Platform/Metal/ImGui/Context.hpp"
#endif

namespace Mixture
{
    Scope<ImGuiContext> ImGuiContext::Create(void* windowHandle, RHI::IGraphicsContext& graphicsContext)
    {
        switch (graphicsContext.GetAPI())
        {
            case RHI::GraphicsAPI::None:
                return nullptr;

            case RHI::GraphicsAPI::Vulkan:
                return CreateScope<Vulkan::ImGuiContext>(windowHandle, graphicsContext);

#if defined(OPAL_PLATFORM_DARWIN)
            case RHI::GraphicsAPI::Metal:
                return CreateScope<Metal::ImGuiContext>(windowHandle, graphicsContext);
#else
            case RHI::GraphicsAPI::Metal:
                OPAL_ERROR("Core/ImGui", "Metal is not supported on this platform!");
                return nullptr;
#endif

#if defined(OPAL_PLATFORM_WINDOWS)
            case RHI::GraphicsAPI::D3D12:
                OPAL_ERROR("Core/ImGui", "D3D12 is not implemented yet!");
                return nullptr;
#else
            case RHI::GraphicsAPI::D3D12:
                OPAL_ERROR("Core/ImGui", "D3D12 is not supported on this platform!");
                return nullptr;
#endif
        }

        return nullptr;
    }
}
