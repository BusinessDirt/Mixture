#pragma once

#include "Mixture.hpp"
#include "EditorContext.hpp"
#include "PlaySession.hpp"
#include "Panels/IEditorPanel.hpp"

#include <concepts>
#include <map>
#include <functional>

namespace Mixture
{
	class UILayer final : public Layer
	{
	public:
		OPAL_NON_COPIABLE(UILayer);

		explicit UILayer(Ref<Scene> scene)
			: Layer("UILayer"), m_Context(CreateRef<EditorContext>(std::move(scene))) {}

		void SetScene(Ref<Scene> scene)
		{
			m_Context->SetScene(std::move(scene));
		}

		~UILayer() override = default;

		void OnAttach() override;
		void OnDetach() override;

		void OnEvent(Event& event) override;

		void ConfigurePlay(std::function<ActionState()> actions, bool test)
		{
			m_ReadActions = std::move(actions);
			m_PlayTest = test;
			m_TogglePlay = test;
		}

		void OnFixedUpdate(float dt, const TickInput&) override;

		void OnFrameBoundary() override
		{
			auto previous = m_Context->GetScene();
			m_Context->ApplyEdits();
			if (previous != m_Context->GetScene())
				m_Trusted = false;
			if (std::exchange(m_TogglePlay, false))
			{
				if (m_Play.Active())
				{
					m_Play.Stop();
					if (m_PlayTest)
					{
						if (m_Context->GetScene()->GetEntityByUUID(202).GetComponent<TransformComponent>().Position.x != .25f)
							throw std::runtime_error("Authoring state changed");
						OPAL_INFO("Play", "Play session restored {}", ++m_Sessions);
						m_TogglePlay = m_Sessions < 3;
					}
				}
				else if (!m_Play.Start(*m_Context, m_PlayTest, std::exchange(m_Trusted, false)) && m_PlayTest)
					throw std::runtime_error("Play clone failed");
			}
			if (previous != m_Context->GetScene() && m_SceneChanged)
				m_SceneChanged(m_Context->GetScene());
		}

		void SetSceneChanged(std::function<void(Ref<Scene>)> changed)
		{
			m_SceneChanged = std::move(changed);
		}

		EditorContext& Context()
		{
			return *m_Context;
		}

		void OnUpdate(float dt) override;
		void OnPreRender(RenderGraph& graph) override;
		void OnRender(RenderGraph& graph) override;
		void OnDrawImGui() override;

		/**
		 * @brief Reset dockspace to the default window layout.
		 */
		void ResetLayout()
		{
			m_ResetLayoutRequested = true;
		}

		/**
		 * @brief Register a panel by constructing it directly.
		 */
		template <typename T, typename... Args>
			requires std::derived_from<T, IEditorPanel>
		Ref<T> RegisterPanel(Args&&... args)
		{
			Ref<T> panel = CreateRef<T>(std::forward<Args>(args)...);
			RegisterPanel(panel);
			return panel;
		}

		/**
		 * @brief Register an existing panel instance.
		 */
		void RegisterPanel(const Ref<IEditorPanel>& panel);

		/**
		 * @brief Unregister a panel instance.
		 */
		void UnregisterPanel(const Ref<IEditorPanel>& panel);

		/**
		 * @brief Get a registered panel by type.
		 */
		template <typename T>
			requires std::derived_from<T, IEditorPanel>
		Ref<T> GetPanel() const
		{
			for (const auto& panel : m_Panels)
			{
				if (auto casted = std::dynamic_pointer_cast<T>(panel))
				{
					return casted;
				}
			}
			return nullptr;
		}

		/**
		 * @brief Gets all registered panels.
		 */
		OPAL_NODISCARD const Vector<Ref<IEditorPanel>>& GetPanels() const
		{
			return m_Panels;
		}

	private:
		void SetupDefaultDockLayout(unsigned int dockspaceId);

	private:
		Vector<Ref<IEditorPanel>> m_Panels;
		Ref<EditorContext> m_Context;
		PlaySession m_Play;
		std::function<ActionState()> m_ReadActions;
		bool m_Trusted = false;
		bool m_TogglePlay = false, m_PlayTest = false;
		int m_Sessions = 0, m_TestTicks = 0, m_Triggers = 0;
		Actions m_Injected;
		std::function<void(Ref<Scene>)> m_SceneChanged;
		void* PrepareViewport(uint32_t width, uint32_t height);
		void ReleaseViewport();

		struct ViewportTarget
		{
			Ref<RHI::ITexture> Texture;
			void* TextureID = nullptr;
		};

		// Each target is sampled by ImGui until its own submission completes.
		std::map<uint32_t, ViewportTarget> m_ViewportTargets;
		RGResourceHandle m_CurrentViewportTarget;
		bool m_IsAttached = false;
		bool m_ResetLayoutRequested = false;
	};
} // namespace Mixture
