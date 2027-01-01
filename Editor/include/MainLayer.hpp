#pragma once

/**
 * @file MainLayer.hpp
 * @brief Primary application layer responsible for managing scene runtime and rendering scene entities.
 */

#include "Mixture.hpp"
#include "SpatialDemand.hpp"
#include "Mixture/Input/Actions.hpp"
#include "Mixture/Assets/ResidencyManager.hpp"
#include "BenchmarkOptions.hpp"
#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Render/SceneRenderer.hpp"

namespace Mixture
{

	struct Vertex
	{
		glm::vec3 Position;
		glm::vec3 Normal;
		glm::vec2 UV{Position.x + 0.5f, Position.y + 0.5f};
	};

	/**
	 * @brief Main layer managing 3D scene instance and scene render graph passes.
	 */
	class MainLayer final : public Layer
	{
	public:
		OPAL_NON_COPIABLE(MainLayer);

		explicit MainLayer(bool smokeTest = false, BenchmarkWorkload workload = BenchmarkWorkload::Small())
			: Layer("MainLayer"), m_Workload(workload), m_SmokeTest(smokeTest) {}

		~MainLayer() override = default;

		bool HasDrawnScene() const
		{
			return m_DrewScene;
		}

		/** Install a validated scene at the owner-thread boundary. */
		void SetScene(Ref<Scene> scene)
		{
			m_Spatial = {};
			m_View = {};
			m_Scene = std::move(scene);
		}

		void OnAttach() override;
		void OnDetach() override;

		void OnEvent(Event& event) override;

		ActionState CurrentActions() const
		{
			return m_CurrentActions;
		}

		void OnFrameBoundary() override;
		void OnFixedUpdate(float dt, const TickInput&) override;
		void OnUpdate(float dt) override;
		void OnRender(RenderGraph& graph) override;

		/** Gets reference to active scene instance. */
		OPAL_NODISCARD Ref<Scene> GetScene() const
		{
			return m_Scene;
		}

	private:
		SpatialDemand m_Spatial;
		Actions m_Actions;
		ActionState m_CurrentActions;
		BenchmarkWorkload m_Workload;
		bool m_SmokeTest = false;
		bool m_SmokeTestFinished = false;
		float m_SmokeSeconds = 0.0f;
		bool m_DrewScene = false;
		Ref<Scene> m_Scene;
		SceneView m_View;
		ResidencyManager::Subscription m_MeshDemand;
		Ref<RHI::IBuffer> m_VertexBuffer;
		uint32_t m_VertexCount = 0;
		Scope<SceneRenderer> m_Renderer;
	};
} // namespace Mixture
