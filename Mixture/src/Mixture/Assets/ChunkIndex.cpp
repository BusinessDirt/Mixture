#include "mxpch.hpp"
#include "Mixture/Assets/ChunkIndex.hpp"
#include <array>
#include <fstream>
#include <set>
#include <tuple>

namespace Mixture
{
	namespace
	{
		constexpr size_t Header = 16, Stride = 48, Limit = 1024;
		constexpr uint32_t MaxBytes = 16 * 1024 * 1024;

		uint32_t Word(std::span<const std::byte> data, size_t offset)
		{
			uint32_t result = 0;
			for (size_t i = 0; i < 4; ++i)
				result |= std::to_integer<uint32_t>(data[offset + i]) << (i * 8);
			return result;
		}

		uint64_t Wide(std::span<const std::byte> data, size_t offset)
		{
			return Word(data, offset) | (uint64_t{Word(data, offset + 4)} << 32);
		}
	} // namespace

	auto ReadChunkIndex(std::span<const std::byte> header, uint64_t fileBytes) -> std::expected<ChunkIndex, std::string>
	{
		if (header.size() < Header || Word(header, 0) != 0x4843584d || Word(header, 4) != 1 || Word(header, 12) != Stride)
			return std::unexpected("Invalid MXCH header");
		const auto count = Word(header, 8);
		if (!count || count > Limit)
			return std::unexpected("Invalid chunk count");
		uint64_t end = Header + count * Stride;
		if (header.size() < end || fileBytes < end)
			return std::unexpected("Truncated chunk table");
		ChunkIndex index;
		index.reserve(count);
		std::set<std::tuple<uint64_t, uint32_t, uint32_t>> seen;
		for (size_t i = 0; i < count; ++i)
		{
			auto row = header.subspan(Header + i * Stride, Stride);
			const auto id = Wide(row, 0), revision = Wide(row, 8);
			const auto kind = Word(row, 16), level = Word(row, 20);
			if (!id || !revision || (kind != 1 && kind != 2) || level >= 32 || !seen.emplace(id, kind, level).second)
				return std::unexpected("Invalid or duplicate detail identity");
			auto& r = index.emplace_back(ChunkRange{UUID(id), revision, {kind == 1 ? DetailKind::Mips : DetailKind::MeshLOD, level, 1}, Wide(row, 24), Word(row, 32), Word(row, 36), Word(row, 40), Word(row, 44)});
			if (r.Offset < end || r.Offset > fileBytes || !r.Stored || r.Stored > fileBytes - r.Offset || r.Stored > MaxBytes || r.Decoded != r.Stored || r.Codec)
				return std::unexpected("Overlapping, truncated or unsupported payload");
			if (r.Dependency != UINT32_MAX)
			{
				if (r.Dependency >= i)
					return std::unexpected("Dependency must precede refinement");
				const auto& base = index[r.Dependency];
				if (base.ID != r.ID || base.Revision != revision || base.Detail.Kind != r.Detail.Kind || base.Detail.First <= level)
					return std::unexpected("Invalid refinement dependency");
			}
			end = r.Offset + r.Stored;
		}
		return index;
	}

	auto LocateChunk(std::istream& file, UUID id, uint64_t revision, ResidencyDetail detail) -> std::expected<ChunkRange, std::string>
	{
		file.seekg(0, std::ios::end);
		const auto length = file.tellg();
		std::array<std::byte, Header> header{};
		if (length < 0 || !file.seekg(0).read(reinterpret_cast<char*>(header.data()), Header))
			return std::unexpected("Missing chunk header");
		const auto count = Word(header, 8);
		if (!count || count > Limit)
			return std::unexpected("Invalid chunk count");
		std::vector<std::byte> table(header.begin(), header.end());
		table.resize(Header + count * Stride);
		if (!file.read(reinterpret_cast<char*>(table.data() + Header), count * Stride))
			return std::unexpected("Short table");
		auto index = ReadChunkIndex(table, static_cast<uint64_t>(length));
		if (!index)
			return std::unexpected(index.error());
		for (const auto& row : *index)
		{
			if (row.ID != id || (revision && row.Revision != revision) || row.Detail != detail)
				continue;
			return row;
		}
		return std::unexpected("Missing detail or stale revision");
	}

	auto ReadChunk(const std::filesystem::path& path, UUID id, uint64_t revision, ResidencyDetail detail, size_t budget) -> std::expected<std::vector<char>, std::string>
	{
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		auto located = LocateChunk(file, id, revision, detail);
		if (!located)
			return std::unexpected(located.error());
		const auto& row = *located;
		if (row.Stored > budget)
			return std::unexpected("Chunk exceeds budget");
		std::vector<char> payload(row.Stored);
		if (!file.seekg(static_cast<std::streamoff>(row.Offset)).read(payload.data(), row.Stored))
			return std::unexpected("Short payload");
		return payload;
	}
} // namespace Mixture
