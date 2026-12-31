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
