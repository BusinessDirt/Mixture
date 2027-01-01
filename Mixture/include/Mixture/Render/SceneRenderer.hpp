#pragma once

#include "Mixture/Render/Graph/RenderGraph.hpp"
#include "Mixture/Render/Material.hpp"
#include <array>
#include <atomic>
#include <map>

namespace Mixture
{
	class Scene;

	struct alignas(16) CameraData
	{
		glm::mat4 ViewProjection;
		glm::vec4 Position{0.0f};
	};

	constexpr uint32_t MaxSceneLights = 16;

	struct alignas(16) SceneLightData
	{
		glm::vec4 PositionRange;
		glm::vec4 DirectionType;
		glm::vec4 ColorIntensity;
		glm::vec4 SpotAngles;
	};

	struct alignas(16) SceneLightingData
	{
		glm::uvec4 Header{0u};
		std::array<SceneLightData, MaxSceneLights> Lights{};
	};

	static_assert(offsetof(SceneLightingData, Lights) == 16);

	struct SceneDraw
	{
		glm::mat4 Model;
		MaterialData Surface;
		RHI::MaterialSnapshot AlbedoMaps{};
		MaterialBindings Bindings{};
		// A frozen draw pins its published allocation through graph declaration.
		Ref<RHI::IBuffer> Vertices, Indices;
		uint32_t IndexCount = 0;
		uint32_t AuthoredFields = 0;
	};

	/** A frame-local snapshot. Recording never traverses or retains the ECS world. */
	struct SceneView
	{
		CameraData Camera{};
		SceneLightingData Lighting{};
		Vector<SceneDraw> Draws;

		static SceneView Extract(Scene& scene, float aspect);

	private:
		friend class Scene;
		static SceneView Interpolate(Scene& scene, float aspect, float alpha);
	};

	class SceneRenderer
	{
	public:
		explicit SceneRenderer(RHI::IGraphicsDevice& device) : m_Device(device) {}

		/** Retain unconsumed offscreen passes only when explicitly requested by the caller. */
		bool AddPass(RenderGraph& graph, RGResourceHandle output, const SceneView& view,
					 const Ref<RHI::IBuffer>& vertices, uint32_t count, uint32_t frameIndex, bool keepAlive = false);

		bool DrewScene() const
		{
			return m_DrewScene;
		}

	private:
		using MaterialKey = std::array<std::byte, sizeof(MaterialData)>;
		using MaterialBuffers = std::map<MaterialKey, Ref<RHI::IBuffer>>;

		struct Frame
		{
			Ref<RHI::IBuffer> Camera;
			Ref<RHI::IBuffer> Lights;
			MaterialBuffers Materials;
			CameraData CameraValues{};
			SceneLightingData LightValues{};
		};

		RHI::IGraphicsDevice& m_Device;
		Vector<Frame> m_Frames;
		std::atomic_bool m_DrewScene = false;
	};
} // namespace Mixture
