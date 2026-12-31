#pragma once

#include "Mixture/Assets/RuntimeAssets.hpp"
#include <cstddef>
#include <expected>
#include <span>
#include <string>

namespace Mixture
{
	inline constexpr size_t GlbInputLimit = 16 * 1024 * 1024;
	inline constexpr size_t GlbScratchLimit = 8 * 1024 * 1024;

	/** Worker-only CPU import. Borrows bytes for this call. No URI or GPU access.
	 * Returns an owned mesh or an explanation of the rejected primitive.
	 * Decoded geometry is limited to four times the input size.
	 */
	auto ImportGlb(std::span<const std::byte> bytes, const AssetMetadata& metadata)
		-> std::expected<Ref<MeshAsset>, std::string>;
} // namespace Mixture

namespace Mixture
{
	/** Validate and copy a local GLB into the project Mesh directory on an I/O worker.
	 * A source already in that directory keeps its sidecar. Never overwrite an
	 * unrelated destination. Publish the returned relative metadata on the owner thread.
	 */
	auto ImportMeshFile(const std::filesystem::path& source, const std::filesystem::path& root)
		-> std::expected<AssetMetadata, std::string>;
} // namespace Mixture
