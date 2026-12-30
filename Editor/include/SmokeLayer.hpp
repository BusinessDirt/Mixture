#pragma once

#include <Mixture.hpp>
#include "Panels/IEditorPanel.hpp"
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
		explicit SmokeLayer(const Ref<IEditorPanel>& viewport)
			: Layer("Resource smoke test"), m_Viewport(viewport) {}

		void OnAttach() override
		{
			auto& manager = AssetManager::Get();
			manager.SetUploader(AssetType::Texture, [this](const Ref<IAsset>& candidate) -> AssetManager::CommitUpload
								{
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
                }; });
			manager.GetAsset(AssetType::Texture, "Smoke.tga");
		}

		void OnUpdate(float dt) override
		{
			m_Seconds += dt;
			if (auto panel = m_Viewport.lock())
			{
				if (!m_SawFallback && m_Seconds > 1.4f)
					panel->SetOpen(false);
				if (m_SawFallback && !m_SawReopen && m_Seconds > 2.0f)
					panel->SetOpen(true);
			}
			if (m_Resize < 6 && m_Seconds >= 0.4f * (m_Resize + 1))
			{
				auto& window = Application::Get().GetWindow();
				if (m_Resize % 2)
					window.SetSize(1280, 720);
				else
					window.SetSize(960, 540);
				++m_Resize;
			}
		}

		void OnRender(RenderGraph& graph) override
		{
			auto panel = m_Viewport.lock();
			if (!panel)
				return;
			auto target = graph.GetResource("Backbuffer");
            if (panel->IsOpen() && target.IsValid() && target == graph.GetResource("ViewportTarget"))
            {
                const auto slot = Application::Get().GetContext().GetCurrentFrameIndex();
                auto image = graph.GetPlan().Resources.at(target.ID).ExternalTexture->History();
                if (m_LastViewport && slot != m_LastSlot && m_LastViewport == image)
                    OPAL_ERROR("Client", "Smoke viewport reused an image across in-flight slots");
                m_LastViewport = std::move(image);
                m_LastSlot = slot;
            }
			if (!panel->IsOpen() && target == graph.GetResource("SwapchainBackbuffer"))
				m_SawFallback = true;
			if (m_SawFallback && !m_SawReopen && panel->IsOpen() && target.IsValid() && target == graph.GetResource("ViewportTarget"))
			{
				m_SawReopen = true;
				OPAL_INFO("Client", "Smoke viewport reopened");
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
				ImGui::GetForegroundDrawList()->AddImage(m_Preview, {8, 8}, {40, 40});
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
			if (!m_Preview)
				return;
			auto& app = Application::Get();
			app.GetContext().GetDevice().WaitForIdle();
			app.GetImGuiContext()->RemoveTextureID(m_Preview);
			m_Preview = nullptr;
		}

		RHI::ResourceId m_LastViewport;
        uint32_t m_LastSlot = 0;
        std::weak_ptr<IEditorPanel> m_Viewport;
		bool m_SawFallback = false, m_SawReopen = false;
		float m_Seconds = 0.0f;
		int m_Resize = 0, m_ResizeEvents = 0;
		Ref<RHI::ITexture> m_Texture;
		void* m_Preview = nullptr;
	};
} // namespace Mixture
