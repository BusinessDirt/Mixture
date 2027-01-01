#pragma once

#include "Mixture/Core/Base.hpp"
#include "Mixture/Assets/IAsset.hpp"
#include <expected>
#include <string>

namespace Mixture
{
	/**
	 * @brief Base interface for asset serialization (Loading & Saving).
	 * Also contains static utilities for handling sidecar .meta files.
	 */
	class AssetSerializer
	{
	public:
		virtual ~AssetSerializer() = default;

		/**
		 * @brief Loads an asset from a memory buffer.
		 *
		 * @param data The raw file data.
		 * @param metadata Metadata about the asset being loaded.
		 * @return Ref<IAsset> The loaded asset.
		 */
		virtual Ref<IAsset> Load(const Vector<char>& data, const AssetMetadata& metadata) = 0;

		/**
		 * @brief Saves an asset to disk. (Optional/Future Implementation)
		 */
		virtual void Save(const std::filesystem::path& path, const Ref<IAsset>& asset)
		{
			OPAL_WARN("AssetManager", "Save not implemented for this asset type.");
		}

		// --- Static Metadata Helpers ---

		/** Read or create a stable identity. Never replace a malformed sidecar. */
		static bool ResolveMetadata(const std::filesystem::path& path, AssetType type, AssetMetadata& result);

		/**
		 * @brief Tries to load metadata from a sidecar file (.meta).
		 * @param assetPath Path to the source asset file.
		 * @param outMetadata Output metadata struct.
		 * @return true If metadata file existed and was loaded successfully.
		 */
		static bool TryLoadMetadata(const std::filesystem::path& assetPath, AssetMetadata& outMetadata);

		/**
		 * @brief Writes metadata to a sidecar file (.meta).
		 * @param metadata The metadata to write.
		 */
		static bool WriteMetadata(const AssetMetadata& metadata);

		/**
		 * @brief Checks if a metadata file exists for the given asset.
		 */
		static bool HasMetadata(const std::filesystem::path& assetPath);

		/** Move a typed project file and sidecar together. An empty destination
		 * moves the pair into the project's recovery folder. Both metadata paths
		 * are relative to the type folder. The caller updates the catalog on success.
		 */
		static auto MovePair(const std::filesystem::path& root, const AssetMetadata& current,
							 const std::filesystem::path& destination) -> std::expected<void, std::string>;

	private:
		static std::filesystem::path GetMetadataPath(const std::filesystem::path& assetPath);
	};
} // namespace Mixture
