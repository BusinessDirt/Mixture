#pragma once

#include "Mixture/Assets/AssetSerializer.hpp"
#include "Mixture/Scene/Components.hpp"

#include <expected>
#include <optional>
#include <string>
#include <vector>

namespace Mixture
{
	class Scene;
	inline constexpr size_t SceneFileLimit = 8 * 1024 * 1024;

	/** CPU-only snapshot. No entity handles, device objects or references to the originating world. */
	struct SceneRecord
	{
		UUID ID = 0, Parent = 0, Mesh = 0, MaterialID = 0, TriggerClip = 0, ScriptID = 0;
		std::map<std::string, float> ScriptParameters;
		TagComponent Tag;
		TransformComponent Transform;
		bool HasRenderer = false, Enabled = true;
		MaterialData Surface{};
		std::optional<CameraComponent> Camera;
		std::optional<LightComponent> Light;
	};

	class SceneDocument final : public IAsset
	{
	public:
		UUID ID = 0;
		std::string Name;
		std::vector<SceneRecord> Records;

		UUID GetID() const override
		{
			return ID;
		}

		AssetType GetType() const override
		{
			return AssetType::Scene;
		}

		const std::string& GetName() const override
		{
			return Name;
		}

		size_t GetMemoryUsage() const override;
	};

	/** Capture or reconstruct on the application thread. Invalid data never mutates the original scene. */
	auto CaptureScene(Scene& scene) -> Ref<SceneDocument>;
	auto InstantiateScene(const SceneDocument& document) -> std::expected<Ref<Scene>, std::string>;

	/** Binary little-endian Scene 3 with Scene 1 and 2 read support. Worker-safe decode. Save uses same-directory replacement. */
	class SceneSerializer final : public AssetSerializer
	{
	public:
		Ref<IAsset> Load(const Vector<char>& data, const AssetMetadata& metadata) override;
		void Save(const std::filesystem::path& path, const Ref<IAsset>& asset) override;
	};

	/** Bounded local document read. Returns a diagnostic instead of changing the active scene. */
	auto ReadSceneFile(const std::filesystem::path& path) -> std::expected<Ref<SceneDocument>, std::string>;
} // namespace Mixture
