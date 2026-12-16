#pragma once

#include <Mixture.hpp>
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Render/ImGui/Context.hpp"
#include "Mixture/Core/Window.hpp"
#include "Mixture/Assets/Textures/TextureAsset.hpp"
#include "Mixture/Events/ApplicationEvent.hpp"
#include <imgui.h>

namespace Mixture
{
    /** Exercises real texture publication and resizing on disposable smoke-test assets. */
    class SmokeLayer final : public Layer
    {
    public:
        SmokeLayer() : Layer("Resource smoke test") {}

        void OnAttach() override
        {
            auto& manager = AssetManager::Get();
            manager.SetUploader(AssetType::Texture, [this](const Ref<IAsset>& candidate)
                -> AssetManager::CommitUpload {
                auto pixels = std::dynamic_pointer_cast<TextureAsset>(candidate);
                if (!pixels || pixels->GetDataSize() != 4) return {};
                RHI::TextureDesc desc;
                desc.Width = pixels->GetWidth();
                desc.Height = pixels->GetHeight();
                desc.PixelFormat = pixels->GetFormat();
                desc.DebugName = "Smoke texture";
                auto bytes = static_cast<const std::byte*>(pixels->GetData());
                auto next = Application::Get().GetContext().GetDevice().CreateTexture(
                    desc, std::span(bytes, pixels->GetDataSize()));
                if (!next) return {};
                bool red = bytes[0] == std::byte{255} && bytes[1] == std::byte{0};
                bool green = bytes[0] == std::byte{0} && bytes[1] == std::byte{255};
                if ((!red && !green) || bytes[2] != std::byte{0}) return {};
                return [this, next, red] {
                    ReleasePreview();
                    m_Texture = next;
                    if (auto* ui = Application::Get().GetImGuiContext())
                    {
                        m_Preview = ui->GetTextureID(m_Texture.get());
                        if (!m_Preview) OPAL_ERROR("Client", "Missing smoke texture preview");
                    }
                    OPAL_INFO("Client", "Smoke texture {}", red ? "red" : "green");
                };
            });
            manager.GetAsset(AssetType::Texture, "Smoke.tga");
        }

        void OnUpdate(float dt) override
        {
            m_Seconds += dt;
            if (m_Resize < 6 && m_Seconds >= 0.4f * (m_Resize + 1))
            {
                auto& window = Application::Get().GetWindow();
                if (m_Resize % 2) window.SetSize(1280, 720);
                else window.SetSize(960, 540);
                ++m_Resize;
            }
        }

        void OnEvent(Event& event) override
        {
            if (event.GetEventType() == EventType::FramebufferResize && ++m_ResizeEvents == 6)
                OPAL_INFO("Client", "Smoke resize complete");
        }

        void OnDrawImGui() override
        {
            if (m_Preview)
                ImGui::GetForegroundDrawList()->AddImage(m_Preview, { 8, 8 }, { 40, 40 });
        }

        void OnDetach() override
        {
            AssetManager::Get().SetUploader(AssetType::Texture, {});
            ReleasePreview();
            m_Texture.reset();
        }

    private:
        void ReleasePreview()
        {
            if (!m_Preview) return;
            auto& app = Application::Get();
            app.GetContext().GetDevice().WaitForIdle();
            app.GetImGuiContext()->RemoveTextureID(m_Preview);
            m_Preview = nullptr;
        }

        float m_Seconds = 0.0f;
        int m_Resize = 0, m_ResizeEvents = 0;
        Ref<RHI::ITexture> m_Texture;
        void* m_Preview = nullptr;
    };
}
