#pragma once
#include "Mixture/Assets/ResidencyManager.hpp"
#include <expected>
#include <filesystem>
#include <span>
#include <istream>
#include <string>
#include <vector>

namespace Mixture
{
	struct ChunkRange
	{
		UUID ID = 0;
		uint64_t Revision = 0;
		ResidencyDetail Detail;
		uint64_t Offset = 0;
		uint32_t Stored = 0, Decoded = 0, Codec = 0, Dependency = UINT32_MAX;
	};

	using ChunkIndex = std::vector<ChunkRange>;
	/** MXCH v1 little-endian. Dependencies point strictly backward. No payload access. */
	auto ReadChunkIndex(std::span<const std::byte> header, uint64_t fileBytes) -> std::expected<ChunkIndex, std::string>;
	/** Worker only. Zero revision selects the indexed version of the requested level. */
	auto LocateChunk(std::istream& file, UUID id, uint64_t revision, ResidencyDetail detail) -> std::expected<ChunkRange, std::string>;
	/** Worker-only. Reads a bounded table and a single uncompressed range from one open file. */
	auto ReadChunk(const std::filesystem::path& path, UUID id, uint64_t revision, ResidencyDetail detail, size_t budget) -> std::expected<std::vector<char>, std::string>;
} // namespace Mixture
