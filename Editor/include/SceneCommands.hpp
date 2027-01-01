#pragma once

#include "EditorContext.hpp"
#include "Mixture/Scene/SceneDocument.hpp"
#include "Mixture/Assets/AssetFileResolver.hpp"
#include "Mixture/Assets/GltfImporter.hpp"

#include <stdexcept>

namespace Mixture
{
	/** Project scene commands run at the owner-thread edit boundary. */
	inline void SaveProjectScene(EditorContext& context, const std::filesystem::path& root)
	{
		const auto folder = root / "Scene";
		const auto path = folder / "Main.mxscene";
		if (std::filesystem::is_symlink(folder) || std::filesystem::is_symlink(path) ||
			std::filesystem::is_symlink(path.string() + ".meta"))
			throw std::runtime_error("Scene destination must be inside the project");
		std::filesystem::create_directories(folder);
		AssetMetadata metadata;
		if (AssetSerializer::HasMetadata(path) && (!AssetSerializer::TryLoadMetadata(path, metadata) || metadata.Type != AssetType::Scene))
			throw std::runtime_error("Invalid scene sidecar");
		SceneSerializer{}.Save(path, CaptureScene(*context.GetScene()));
		if (!AssetSerializer::ResolveMetadata(path, AssetType::Scene, metadata))
			throw std::runtime_error("Scene saved but sidecar could not be written");
		metadata.FilePath = path.filename();
		if (!AssetRegistry::Get().RegisterAsset(metadata))
			throw std::runtime_error("Scene saved but UUID conflicts with another asset");
	}

	inline void OpenProjectScene(EditorContext& context, const std::filesystem::path& root)
	{
		auto document = ReadSceneFile(root / "Scene/Main.mxscene");
		if (!document)
			throw std::runtime_error(document.error());
		auto scene = InstantiateScene(**document);
		if (!scene)
			throw std::runtime_error(scene.error());
		context.SetScene(*scene);
	}
} // namespace Mixture
