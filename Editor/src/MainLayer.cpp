#include "MainLayer.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Assets/AssetRegistry.hpp"
#include <vector>

#include "Mixture/Core/Application.hpp"
#include "Mixture/Scene/Components.hpp"
#include "Mixture/Scene/Entity.hpp"

#include <cmath>
#include <imgui.h>
#include <cstring>
#include <glm/gtc/matrix_transform.hpp>
#include <string>
#include <span>

namespace Mixture
{

	void MainLayer::OnAttach()
	{
		OPAL_INFO("Client", "MainLayer::OnAttach()");

		// Initialize active Scene
		m_Scene = Scene::Create("Main Scene");

		// Create default scene entities if empty
		auto camera = m_Scene->CreateEntity("Main Camera");
		camera.AddComponent<CameraComponent>();
		auto& cameraTransform = camera.GetComponent<TransformComponent>();
		cameraTransform.Position = {3.6f, 2.4f, 6.2f};
		cameraTransform.Rotation = glm::quatLookAt(
			glm::normalize(-cameraTransform.Position), glm::vec3(0.0f, 1.0f, 0.0f));

		auto keyLight = m_Scene->CreateEntity("Key Light");
		keyLight.AddComponent<LightComponent>();
		auto& keyLightData = keyLight.GetComponent<LightComponent>();
		keyLightData.Color = {1.0f, 0.78f, 0.55f};
		keyLightData.Intensity = 2.5f;
		keyLightData.Range = 12.0f;
		keyLight.GetComponent<TransformComponent>().Position = {2.5f, 4.0f, 3.0f};

		auto fillLight = m_Scene->CreateEntity("Fill Light");
		fillLight.AddComponent<LightComponent>();
		auto& fillLightData = fillLight.GetComponent<LightComponent>();
		fillLightData.Color = {0.35f, 0.55f, 1.0f};
		fillLightData.Intensity = 0.8f;
		fillLightData.Range = 10.0f;
		fillLight.GetComponent<TransformComponent>().Position = {-3.0f, 1.5f, 1.0f};

		auto cube = m_Scene->CreateEntity("Cube");
		cube.AddComponent<MeshRendererComponent>();
		auto& cubeTransform = cube.GetComponent<TransformComponent>();
		cubeTransform.Rotation = glm::quat(glm::radians(glm::vec3(10.0f, 65.0f, 0.0f)));
		cubeTransform.Scale = {1.5f, 1.5f, 1.5f};
		auto& cubeMaterial = cube.GetComponent<MeshRendererComponent>().MaterialAsset;
		cubeMaterial->SetAlbedoColor({0.18f, 0.48f, 0.92f, 1.0f});
		cubeMaterial->SetMetallic(0.2f);
		cubeMaterial->SetRoughness(0.32f);
		if (m_SmokeTest)
		{
			// Exercise the scene's material shader across reload without tinting the cube.
			const uint32_t white = 0xffffffffu;
			auto image = Application::Get().GetContext().GetDevice().CreateTexture({}, std::as_bytes(std::span(&white, 1)));
			RHI::MaterialTable maps(1);
			cubeMaterial->SetAlbedoMaps(maps.Pin(maps.Publish({image}, 0)));
		}

		// Create 3D Cube primitive vertex buffer (36 vertices - 6 faces)
		Vertex cubeVertices[] = {
			// Front face (Z = +0.5)
			{{-0.5f, -0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}},
			{{0.5f, -0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}},
			{{0.5f, 0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}},
			{{0.5f, 0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}},
			{{-0.5f, 0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}},
			{{-0.5f, -0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}},

			// Right face (X = +0.5)
			{{0.5f, -0.5f, 0.5f}, {1.0f, 0.0f, 0.0f}},
			{{0.5f, -0.5f, -0.5f}, {1.0f, 0.0f, 0.0f}},
			{{0.5f, 0.5f, -0.5f}, {1.0f, 0.0f, 0.0f}},
			{{0.5f, 0.5f, -0.5f}, {1.0f, 0.0f, 0.0f}},
			{{0.5f, 0.5f, 0.5f}, {1.0f, 0.0f, 0.0f}},
			{{0.5f, -0.5f, 0.5f}, {1.0f, 0.0f, 0.0f}},

			// Back face (Z = -0.5)
			{{0.5f, -0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}},
			{{-0.5f, -0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}},
			{{-0.5f, 0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}},
			{{-0.5f, 0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}},
			{{0.5f, 0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}},
			{{0.5f, -0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}},

			// Left face (X = -0.5)
			{{-0.5f, -0.5f, -0.5f}, {-1.0f, 0.0f, 0.0f}},
			{{-0.5f, -0.5f, 0.5f}, {-1.0f, 0.0f, 0.0f}},
			{{-0.5f, 0.5f, 0.5f}, {-1.0f, 0.0f, 0.0f}},
			{{-0.5f, 0.5f, 0.5f}, {-1.0f, 0.0f, 0.0f}},
			{{-0.5f, 0.5f, -0.5f}, {-1.0f, 0.0f, 0.0f}},
			{{-0.5f, -0.5f, -0.5f}, {-1.0f, 0.0f, 0.0f}},

			// Top face (Y = +0.5)
			{{-0.5f, 0.5f, 0.5f}, {0.0f, 1.0f, 0.0f}},
			{{0.5f, 0.5f, 0.5f}, {0.0f, 1.0f, 0.0f}},
			{{0.5f, 0.5f, -0.5f}, {0.0f, 1.0f, 0.0f}},
			{{0.5f, 0.5f, -0.5f}, {0.0f, 1.0f, 0.0f}},
			{{-0.5f, 0.5f, -0.5f}, {0.0f, 1.0f, 0.0f}},
			{{-0.5f, 0.5f, 0.5f}, {0.0f, 1.0f, 0.0f}},

			// Bottom face (Y = -0.5)
			{{-0.5f, -0.5f, -0.5f}, {0.0f, -1.0f, 0.0f}},
			{{0.5f, -0.5f, -0.5f}, {0.0f, -1.0f, 0.0f}},
			{{0.5f, -0.5f, 0.5f}, {0.0f, -1.0f, 0.0f}},
			{{0.5f, -0.5f, 0.5f}, {0.0f, -1.0f, 0.0f}},
			{{-0.5f, -0.5f, 0.5f}, {0.0f, -1.0f, 0.0f}},
			{{-0.5f, -0.5f, -0.5f}, {0.0f, -1.0f, 0.0f}}};

		m_VertexCount = sizeof(cubeVertices) / sizeof(Vertex);

		auto& device = Application::Get().GetContext().GetDevice();

		RHI::BufferDesc desc;
		desc.Size = sizeof(cubeVertices);
		desc.Usage = RHI::BufferUsage::Vertex;
		desc.DebugName = "CubeVB";

		m_VertexBuffer = device.CreateBuffer(desc, std::as_bytes(std::span(cubeVertices)));

		m_Renderer = CreateScope<SceneRenderer>(device);
		m_MeshDemand = AssetManager::Get().RegisterDemandProvider([this]
																  {
            std::vector<Demand> demands;
            glm::vec3 eye(0, 0, 5);
            bool found = false;
            m_Scene->Each([&](const CameraComponent& camera, const TransformComponent& pose)
            {
                if (camera.Primary && !found)
                {
                    eye = pose.Position;
                    found = true;
                }
            });
            m_Spatial.Begin(eye);
            // Match SceneView visibility. Procedural geometry has no catalog entry.
            m_Scene->Each([&](const MeshRendererComponent& mesh, const TransformComponent& pose)
            {
                if (!mesh.Enabled || (!mesh.MaterialAsset && !mesh.MaterialID.IsValid()))
                    return;
                const auto distance = glm::distance(eye, pose.Position);
                if (!std::isfinite(distance))
                    return;
                const auto priority=static_cast<uint32_t>(65535.f/(1.f+distance));
                auto id=mesh.MeshID;
                if (!id.IsValid() && !mesh.MeshPath.empty())
                    id=AssetRegistry::Get().FindByPath(AssetType::Mesh,mesh.MeshPath).ID;
                if (id.IsValid())
                {
                    demands.push_back({id,{},priority});
                    if(AssetRegistry::Get().GetPath(id).extension()==".mxch")
                        m_Spatial.Add(id,pose.Position);
                }
                if (mesh.MaterialID.IsValid())
                    demands.push_back({mesh.MaterialID,{},priority});
            });
            return demands; });
	}

	void MainLayer::OnDetach()
	{
		OPAL_INFO("Client", "MainLayer::OnDetach()");
		m_MeshDemand.reset();
		m_View = {};
		m_Renderer.reset();
		m_VertexBuffer.reset();
		m_Scene.reset();
	}

	void MainLayer::OnEvent(Event& event)
	{
	}

	void MainLayer::OnUpdate(float dt)
	{
		if (m_Renderer && m_Renderer->DrewScene() && (!m_SmokeTest || m_SmokeSeconds >= 2.0f))
			m_DrewScene = true;
		if (m_SmokeTest && m_Renderer && m_Renderer->DrewScene() && int((m_SmokeSeconds + dt) * 4) != int(m_SmokeSeconds * 4))
		{
			OPAL_INFO("Client", "Smoke scene draw");
		}
		if (m_SmokeTest && !m_SmokeTestFinished && (m_SmokeSeconds += dt) >= 4.0f)
		{
			m_SmokeTestFinished = true;
			if (m_DrewScene)
				OPAL_INFO("Client", "Editor smoke test passed");
			else
				OPAL_ERROR("Client", "Editor smoke test failed to draw the scene");
			Application::Get().Close();
		}
		if (m_Scene)
		{
			auto& app = Application::Get();
			int width = 0, height = 0;
			app.GetWindow().GetFramebufferSize(&width, &height);
			if (width > 0 && height > 0)
				m_View = m_Scene->Freeze(app.PresentationAlpha(), static_cast<float>(width) / height);
			else
				m_View = {};
		}
	}

	void MainLayer::OnFrameBoundary()
	{
		const bool captured = ImGui::GetCurrentContext() && (ImGui::GetIO().WantCaptureKeyboard || ImGui::GetIO().WantTextInput);
		m_Spatial.Apply(AssetManager::Get());
		m_Actions.Poll(Application::Get().GetWindow(), captured);
	}

	void MainLayer::OnFixedUpdate(float dt, const TickInput&)
	{
		m_CurrentActions = m_Actions.ConsumeTick();
		if (m_Scene)
			m_Scene->OnUpdate(dt);
	}

	void MainLayer::OnRender(RenderGraph& graph)
	{
		if (!m_Scene || !m_Renderer)
			return;
		const auto output = graph.GetResource("Backbuffer");
		const auto& target = graph.GetTextureDesc(output);
		if (!target.Width || !target.Height)
			return;
		if (m_SmokeTest && m_Renderer && m_Renderer->DrewScene() && m_SmokeSeconds >= 2.f)
			for (const auto& draw : m_View.Draws)
				if (draw.IndexCount == 3 && draw.AuthoredFields)
					OPAL_INFO("Client", "Playable indexed material");
		auto view = std::move(m_View);
		if (m_Workload.Parallel)
			graph.SetParallelRecording(true);
		const auto slot = Application::Get().GetContext().GetCurrentFrameIndex();
		// Expand the same scene template for the primary view and any dynamic tiles.
		// The graph consumes the combined declarations after all layers contribute.
		const auto declareView = [&](RGResourceHandle destination, bool keepAlive = false)
		{
			m_Renderer->AddPass(graph, destination, view, m_VertexBuffer, m_VertexCount, slot, keepAlive);
		};
		if (m_Workload.Draws == 1 || view.Draws.empty())
		{
			declareView(output);
			return;
		}

		// Reuse the same small mesh and material to stress encoding without full-screen overdraw.
		auto cube = view.Draws.front();
		cube.Model = glm::scale(cube.Model, glm::vec3(0.025f));
		view.Draws.assign(m_Workload.Draws, cube);
		RHI::TextureDesc tile;
		tile.Width = target.Width / 8 + (target.Width % 8 != 0);
		tile.Height = target.Height / 8 + (target.Height % 8 != 0);
		tile.PixelFormat = target.PixelFormat;
		tile.Usage = RHI::TextureUsage::ColorAttachment;
		declareView(output);
		for (uint32_t i = 1; i < m_Workload.Passes; ++i)
		{
			const auto color = graph.CreateResource("BenchmarkColor" + std::to_string(i), tile);
			declareView(color, true);
		}
	}
} // namespace Mixture
