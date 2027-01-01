#include "Panels/ShaderEditorPanel.hpp"
#include "UILayer.hpp"
#include "Panels/ScriptEditorPanel.hpp"
#include "SceneCommands.hpp"
#include "Mixture/Render/ImGui/Context.hpp"
#include "Panels/ViewportPanel.hpp"
#include "Panels/SceneHierarchyPanel.hpp"
#include "Panels/InspectorPanel.hpp"
#include "Panels/ContentBrowserPanel.hpp"
#include "Mixture/Assets/AssetFileResolver.hpp"
#include "Panels/ConsolePanel.hpp"
#include "Panels/StatsPanel.hpp"

#include <imgui_internal.h>
#include <algorithm>

namespace Mixture
{
	void UILayer::OnAttach()
	{
		OPAL_INFO("Client", "UILayer::OnAttach()");

		if (m_Panels.empty())
		{
			RegisterPanel<SceneHierarchyPanel>(m_Context);
			RegisterPanel<InspectorPanel>(m_Context);
			RegisterPanel<ViewportPanel>([this](uint32_t w, uint32_t h)
										 { return PrepareViewport(w, h); });
			RegisterPanel<ContentBrowserPanel>(IAssetFileResolver::DefaultRoot(), m_Context);
			RegisterPanel<ConsolePanel>();
			RegisterPanel<ShaderEditorPanel>();
			RegisterPanel<ScriptEditorPanel>();
			RegisterPanel<StatsPanel>(Application::Get().GetRenderStats());
		}

		m_IsAttached = true;
		for (auto& panel : m_Panels)
		{
			if (panel)
			{
				panel->OnAttach();
			}
		}
	}

	void UILayer::OnFixedUpdate(float dt, const TickInput&)
	{
		if (!m_Play.Active() || m_TogglePlay)
			return;
		if (!m_PlayTest)
		{
			m_Play.Tick(dt, m_ReadActions ? m_ReadActions() : ActionState{});
			return;
		}
		if (!m_Play.Ready())
			return;
		m_Injected.Sample({0, true, 1, 0, m_TestTicks < 3}, false);
		if (m_Play.Tick(dt, m_Injected.ConsumeTick()))
			++m_Triggers;
		if (++m_TestTicks == 12)
		{
			const float x = m_Context->GetScene()->GetEntityByUUID(202).GetComponent<TransformComponent>().Position.x;
			if (std::abs(x - .45f) > .0001f || m_Triggers != 1)
				throw std::runtime_error("Movement or mixed click mismatch");
			m_TestTicks = 0;
			m_Triggers = 0;
			m_TogglePlay = true;
		}
	}

	void UILayer::OnDetach()
	{
		m_Play.Stop();
		OPAL_INFO("Client", "UILayer::OnDetach()");
		for (auto& panel : m_Panels)
		{
			if (panel)
			{
				panel->OnDetach();
			}
		}

		ReleaseViewport();
		m_Context->Select({});
		m_IsAttached = false;
	}

	void UILayer::RegisterPanel(const Ref<IEditorPanel>& panel)
	{
		if (!panel)
			return;

		auto it = std::find(m_Panels.begin(), m_Panels.end(), panel);
		if (it == m_Panels.end())
		{
			m_Panels.push_back(panel);
			if (m_IsAttached)
			{
				panel->OnAttach();
			}
		}
	}

	void UILayer::UnregisterPanel(const Ref<IEditorPanel>& panel)
	{
		if (!panel)
			return;

		auto it = std::find(m_Panels.begin(), m_Panels.end(), panel);
		if (it != m_Panels.end())
		{
			if (m_IsAttached)
			{
				panel->OnDetach();
			}
			m_Panels.erase(it);
		}
	}

	void UILayer::OnEvent(Event& event)
	{
		for (auto& panel : m_Panels)
		{
			if (panel && panel->IsOpen())
			{
				panel->OnEvent(event);
				if (event.Handled)
					break;
			}
		}

		const ImGuiIO& io = ImGui::GetIO();
		if (event.IsInCategory(EventCategoryMouse))
			event.Handled |= io.WantCaptureMouse;
		if (event.IsInCategory(EventCategoryKeyboard))
			event.Handled |= io.WantCaptureKeyboard;
	}

	void UILayer::OnUpdate(float dt)
	{
		for (auto& panel : m_Panels)
		{
			if (panel && panel->IsOpen())
			{
				panel->OnUpdate(dt);
			}
		}
	}

	void* UILayer::PrepareViewport(uint32_t width, uint32_t height)
	{
		auto& app = Application::Get();
		auto& context = app.GetContext();
		const auto slot = context.CompletedFrameSlot();
		if (!slot)
			return nullptr;

		width = std::max(width, 1u);
		height = std::max(height, 1u);
		auto& target = m_ViewportTargets[*slot];
		if (!target.Texture || target.Texture->GetWidth() != width || target.Texture->GetHeight() != height)
		{
			RHI::TextureDesc desc;
			desc.Width = width;
			desc.Height = height;
			desc.PixelFormat = RHI::Format::R8G8B8A8_UNORM;
			desc.Usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::Sampled;
			desc.DebugName = "ViewportTexture";

			// Acquire already waited for this slot, including its previous ImGui read.
			auto texture = context.GetDevice().CreateTexture(desc);
			if (target.TextureID)
				app.GetImGuiContext()->RemoveTextureID(target.TextureID);
			target = {std::move(texture), nullptr};
		}
		if (target.Texture && !target.TextureID)
			target.TextureID = app.GetImGuiContext()->GetTextureID(target.Texture.get());
		return target.TextureID;
	}

	void UILayer::ReleaseViewport()
	{
		if (!m_ViewportTargets.empty())
		{
			auto& app = Application::Get();
			app.GetContext().GetDevice().WaitForIdle();
			for (const auto& [slot, target] : m_ViewportTargets)
				if (target.TextureID)
					app.GetImGuiContext()->RemoveTextureID(target.TextureID);
			m_ViewportTargets.clear();
		}
		m_CurrentViewportTarget = {};
	}

	void UILayer::OnPreRender(RenderGraph& graph)
	{
		auto viewportPanel = GetPanel<ViewportPanel>();
		if (viewportPanel && viewportPanel->IsOpen())
		{
			const auto slot = Application::Get().GetContext().CompletedFrameSlot();
			const auto target = slot ? m_ViewportTargets.find(*slot) : m_ViewportTargets.end();
			if (target != m_ViewportTargets.end() && target->second.TextureID)
			{
				m_CurrentViewportTarget = graph.ImportResource("ViewportTarget", target->second.Texture,
															   RHI::ExternalState::HostReady());
				graph.AddAlias("Backbuffer", "ViewportTarget");
				return;
			}
		}

		m_CurrentViewportTarget = {};
		graph.AddAlias("Backbuffer", "SwapchainBackbuffer");
	}

	void UILayer::OnRender(RenderGraph& graph)
	{
		if (m_CurrentViewportTarget.IsValid())
		{
			graph.AddPass<ImGuiPass>("ImGuiPass", Application::Get().GetImGuiContext(), graph.GetResource("SwapchainBackbuffer"), m_CurrentViewportTarget);
		}
		else
		{
			graph.AddPass<ImGuiPass>("ImGuiPass", Application::Get().GetImGuiContext(), graph.GetResource("SwapchainBackbuffer"));
		}
	}

	void UILayer::SetupDefaultDockLayout(ImGuiID dockspaceId)
	{
		ImGui::DockBuilderRemoveNode(dockspaceId);
		ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
		ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->WorkSize);

		ImGuiID dockMainId = dockspaceId;
		ImGuiID dockLeftId = ImGui::DockBuilderSplitNode(dockMainId, ImGuiDir_Left, 0.20f, nullptr, &dockMainId);
		ImGuiID dockRightId = ImGui::DockBuilderSplitNode(dockMainId, ImGuiDir_Right, 0.25f, nullptr, &dockMainId);
		ImGuiID dockBottomId = ImGui::DockBuilderSplitNode(dockMainId, ImGuiDir_Down, 0.30f, nullptr, &dockMainId);

		ImGui::DockBuilderDockWindow("Viewport", dockMainId);
		ImGui::DockBuilderDockWindow("Scene Hierarchy", dockLeftId);
		ImGui::DockBuilderDockWindow("Inspector", dockRightId);
		ImGui::DockBuilderDockWindow("Content Browser", dockBottomId);
		ImGui::DockBuilderDockWindow("Console", dockBottomId);
		ImGui::DockBuilderDockWindow("Performance Stats", dockBottomId);

		ImGui::DockBuilderFinish(dockspaceId);
	}

	void UILayer::OnDrawImGui()
	{
		static constexpr bool opt_fullscreen = true;
		static constexpr bool opt_padding = false;
		static constexpr ImGuiDockNodeFlags dockspace_flags = ImGuiDockNodeFlags_PassthruCentralNode;

		ImGuiWindowFlags window_flags = ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking;

		if (opt_fullscreen)
		{
			const ImGuiViewport* viewport = ImGui::GetMainViewport();
			ImGui::SetNextWindowPos(viewport->WorkPos);
			ImGui::SetNextWindowSize(viewport->WorkSize);
			ImGui::SetNextWindowViewport(viewport->ID);

			ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

			window_flags |= ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
							ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
							ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;
		}

		if (dockspace_flags & ImGuiDockNodeFlags_PassthruCentralNode)
		{
			window_flags |= ImGuiWindowFlags_NoBackground;
		}

		if constexpr (!opt_padding)
		{
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		}

		ImGui::Begin("DockSpace", nullptr, window_flags);

		if constexpr (!opt_padding)
		{
			ImGui::PopStyleVar();
		}

		if constexpr (opt_fullscreen)
		{
			ImGui::PopStyleVar(2);
		}

		// Submit the DockSpace
		const ImGuiIO& io = ImGui::GetIO();
		if (io.ConfigFlags & ImGuiConfigFlags_DockingEnable)
		{
			const ImGuiID dockspace_id = ImGui::GetID("EditorDockSpace");

			// Build default layout if uninitialized or reset requested
			if (!ImGui::DockBuilderGetNode(dockspace_id) || m_ResetLayoutRequested)
			{
				m_ResetLayoutRequested = false;
				SetupDefaultDockLayout(dockspace_id);
			}

			ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f), dockspace_flags);
		}

		// Render main menu bar
		if (ImGui::BeginMenuBar())
		{
			if (ImGui::MenuItem(m_Play.Active() ? "Stop" : "Play"))
				m_TogglePlay = true;
			if (ImGui::BeginMenu("File"))
			{
				ImGui::BeginDisabled(m_Play.Active() || m_TogglePlay);
				ImGui::MenuItem("Trust project scripts for next Play", nullptr, &m_Trusted);
				const bool save = ImGui::MenuItem("Save Main.mxscene");
				const bool open = ImGui::MenuItem("Open Main.mxscene");
				ImGui::EndDisabled();
				if (save || open)
					m_Context->Defer([save](EditorContext& editor)
									 {
                        try
                        {
                            const auto root=IAssetFileResolver::DefaultRoot();
                            if (save)
                                SaveProjectScene(editor,root);
                            else
                                OpenProjectScene(editor,root);
                            OPAL_INFO("Scene","{} Main.mxscene",save?"Saved":"Opened");
                        }
                        catch (const std::exception& error)
                        {
                            OPAL_ERROR("Scene","{}",error.what());
                        } });
				if (ImGui::MenuItem("Exit"))
				{
					Application::Get().Close();
				}
				ImGui::EndMenu();
			}

			if (ImGui::BeginMenu("Window"))
			{
				if (ImGui::MenuItem("Reset Layout"))
				{
					m_ResetLayoutRequested = true;
				}

				if (ImGui::BeginMenu("Theme"))
				{
					const auto& themes = ThemeManager::Get().GetThemes();
					auto activeTheme = ThemeManager::Get().GetActiveTheme();
					std::string activeName = activeTheme ? activeTheme->GetName() : "";

					for (const auto& theme : themes)
					{
						if (theme)
						{
							bool isSelected = (theme->GetName() == activeName);
							if (ImGui::MenuItem(theme->GetName().c_str(), nullptr, isSelected))
							{
								ThemeManager::Get().SetTheme(theme);
							}
						}
					}
					ImGui::EndMenu();
				}

				if (!m_Panels.empty())
				{
					ImGui::Separator();
					for (auto& panel : m_Panels)
					{
						if (panel)
						{
							bool open = panel->IsOpen();
							if (ImGui::MenuItem(panel->GetName().c_str(), nullptr, &open))
							{
								panel->SetOpen(open);
							}
						}
					}
				}

				ImGui::EndMenu();
			}

			ImGui::EndMenuBar();
		}

		// Render registered panels
		for (auto& panel : m_Panels)
		{
			if (panel && panel->IsOpen())
			{
				panel->OnDrawImGui();
			}
		}

		ImGui::End();
	}
} // namespace Mixture
