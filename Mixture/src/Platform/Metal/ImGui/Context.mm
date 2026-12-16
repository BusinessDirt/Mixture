#if defined(OPAL_PLATFORM_DARWIN)
#include "mxpch.hpp"
#include "Platform/Metal/ImGui/Context.hpp"
#include "Platform/Metal/Context.hpp"
#include "Platform/Metal/Command/CommandList.hpp"
#include "Platform/Metal/Resources/Texture.hpp"
#include "Mixture/Render/RenderStats.hpp"

#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_metal.h>
#include <imgui.h>

#include <GLFW/glfw3.h>
#include <stdexcept>

namespace Mixture::Metal
{
    ImGuiContext::ImGuiContext(void* windowHandle, RHI::IGraphicsContext& graphicsContext)
    {
        if (!windowHandle) throw std::invalid_argument("ImGui requires a valid window handle");

        m_GraphicsContext = dynamic_cast<Metal::Context*>(&graphicsContext);
        if (!m_GraphicsContext)
            throw std::invalid_argument("Metal ImGui integration requires a Metal context");

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();

        try
        {
            ImGuiIO& io = ImGui::GetIO();
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

            ImGui::StyleColorsDark();

            if (!ImGui_ImplGlfw_InitForOther(static_cast<GLFWwindow*>(windowHandle), true))
                throw std::runtime_error("Failed to initialize the ImGui GLFW backend");
            m_PlatformInitialized = true;

            MTL::Device* device = m_GraphicsContext->GetMetalDevice().GetHandle();
            ImGui_ImplMetal_Init((__bridge id<MTLDevice>)device);
            m_RendererInitialized = true;
        }
        catch (...)
        {
            if (m_RendererInitialized) ImGui_ImplMetal_Shutdown();
            if (m_PlatformInitialized) ImGui_ImplGlfw_Shutdown();
            ImGui::DestroyContext();
            throw;
        }
    }

    ImGuiContext::~ImGuiContext()
    {
        if (m_FrameActive) ImGui::EndFrame();
        if (m_RendererInitialized) ImGui_ImplMetal_Shutdown();
        if (m_PlatformInitialized) ImGui_ImplGlfw_Shutdown();
        if (ImGui::GetCurrentContext()) ImGui::DestroyContext();
    }

    void ImGuiContext::BeginFrame()
    {
        if (m_FrameActive) throw std::logic_error("An ImGui frame is already active");

        MTLRenderPassDescriptor* passDesc = [MTLRenderPassDescriptor renderPassDescriptor];
        if (m_GraphicsContext && m_GraphicsContext->GetSwapchain())
        {
            if (auto* currentTex = m_GraphicsContext->GetSwapchain()->GetCurrentTexture())
            {
                auto* mtlTex = static_cast<Texture*>(currentTex);
                passDesc.colorAttachments[0].texture = (__bridge id<MTLTexture>)mtlTex->GetHandle();
            }
        }

        ImGui_ImplMetal_NewFrame(passDesc);
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        m_FrameActive = true;
    }

    void ImGuiContext::EndFrame()
    {
        if (!m_FrameActive) throw std::logic_error("No ImGui frame is active");
        ImGui::Render();
        m_FrameActive = false;
    }

    void ImGuiContext::Render(RHI::ICommandList* commandList) const
    {
        if (m_FrameActive) throw std::logic_error("ImGui draw data has not been finalized");
        auto* metalCommandList = dynamic_cast<Metal::CommandList*>(commandList);
        if (!metalCommandList)
            throw std::invalid_argument("ImGui Metal rendering requires a Metal command list");

        ImDrawData* drawData = ImGui::GetDrawData();
        if (!drawData) return;

        for (int n = 0; n < drawData->CmdListsCount; n++)
        {
            const ImDrawList* cmdList = drawData->CmdLists[n];
            for (int cmdi = 0; cmdi < cmdList->CmdBuffer.Size; cmdi++)
            {
                const ImDrawCmd* pcmd = &cmdList->CmdBuffer[cmdi];
                if (!pcmd->UserCallback)
                {
                    commandList->Stats().RecordDrawIndexed(pcmd->ElemCount, 1);
                }
            }
        }

        id<MTLCommandBuffer> commandBuffer = (__bridge id<MTLCommandBuffer>)metalCommandList->GetCommandBuffer();
        id<MTLRenderCommandEncoder> commandEncoder = (__bridge id<MTLRenderCommandEncoder>)metalCommandList->GetEncoder();

        if (commandBuffer && commandEncoder)
        {
            ImGui_ImplMetal_RenderDrawData(drawData, commandBuffer, commandEncoder);
        }
    }

    void* ImGuiContext::GetTextureID(RHI::ITexture* texture) const
    {
        if (!texture) return nullptr;
        auto* mtlTex = dynamic_cast<Metal::Texture*>(texture);
        if (!mtlTex || !mtlTex->GetHandle()) return nullptr;

        return (__bridge void*)((__bridge id<MTLTexture>)mtlTex->GetHandle());
    }

    void ImGuiContext::RemoveTextureID(void* textureID) const
    {
        // In Metal, textures are passed directly without persistent descriptor set allocations.
    }
}

#endif
