#include "../../Editor/include/SpatialDemand.hpp"
#include "Mixture/Assets/Textures/TextureAsset.hpp"
#include "Mixture/Assets/ChunkIndex.hpp"
#include "Mixture/Assets/GltfImporter.hpp"
#include <gtest/gtest.h>
#include <fstream>
#include <iterator>

namespace Mixture::Tests
{
	namespace
	{
		const std::filesystem::path Cooked = "Tests/Fixtures/Playable/triangle.mxch";
	}

	TEST(ChunkIndexTests, CorruptChunk)
	{
		std::ifstream file(Cooked, std::ios::binary);
		const std::vector<char> bytes{std::istreambuf_iterator<char>(file), {}};
		auto data = std::as_bytes(std::span(bytes));
		ASSERT_GT(data.size(), 208u);
		EXPECT_TRUE(ReadChunkIndex(data.first(208), data.size()));
		for (size_t length = 0; length < 208; ++length)
			EXPECT_FALSE(ReadChunkIndex(data.first(length), data.size()));
		EXPECT_FALSE(ReadChunkIndex(data, data.size() - 1));
		for (size_t i : {0, 4, 9, 12, 16 + 24, 16 + 31, 16 + 35, 16 + 36, 16 + 40, 16 + 48 + 44})
		{
			auto corrupted = bytes;
			corrupted[i] = static_cast<char>(255);
			if (i == 40)
				corrupted[i] = 0;
			EXPECT_FALSE(ReadChunkIndex(std::as_bytes(std::span(corrupted)), data.size())) << i;
		}
	}

	TEST(ChunkIndexTests, IndependentLevels)
	{
		for (uint32_t level : {0u, 1u})
		{
			const ResidencyDetail detail{DetailKind::MeshLOD, level, 1};
			EXPECT_FALSE(ReadChunk(Cooked, 71, 2, detail, 1024));
			EXPECT_FALSE(ReadChunk(Cooked, 71, 1, detail, 16));
			const auto bytes = ReadChunk(Cooked, 71, 1, detail, 1024);
			ASSERT_TRUE(bytes);
			auto mesh = ImportGlb(std::as_bytes(std::span(*bytes)), {71, AssetType::Mesh, "triangle.glb"});
			ASSERT_TRUE(mesh);
			EXPECT_EQ((*mesh)->IndexData().size(), level ? 3u : 6u);
			auto mip = ReadChunk(Cooked, 102, 1, {DetailKind::Mips, level, 1}, 16);
			ASSERT_TRUE(mip);
			EXPECT_EQ(mip->size(), level ? 4u : 16u);
		}
	}
} // namespace Mixture::Tests

namespace Mixture::Tests
{
	TEST(ChunkIndexTests, ObsoleteRange)
	{
		auto& assets = AssetManager::Get();
		const auto root = std::filesystem::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));

		struct Cleanup
		{
			AssetManager& Assets;
			std::filesystem::path Root;

			~Cleanup()
			{
				Assets.Shutdown();
				Assets.SetMemoryLimits(512 * 1024 * 1024, 512 * 1024 * 1024);
				std::error_code error;
				std::filesystem::remove_all(Root, error);
			}
		} cleanup{assets, root};

		assets.Init();
		assets.SetMemoryLimits(65536, 64 * 1024 * 1024);
		for (auto type : {AssetType::Mesh, AssetType::Texture})
		{
			const auto path = root / Utils::AssetTypeToString(type) / "triangle.mxch";
			std::filesystem::create_directories(path.parent_path());
			std::filesystem::copy_file(Cooked, path);
			ASSERT_TRUE(AssetSerializer::WriteMetadata({type == AssetType::Mesh ? 71u : 102u, type, path}));
		}
		assets.SetAssetRoot(root);
		auto demand = assets.RequestAsset(71);
		auto texture = assets.RequestAsset(102);
		assets.WaitForIdle();
		const auto original = assets.PinResident(71);
		ASSERT_TRUE(original.Asset);
		auto old = std::dynamic_pointer_cast<const MeshAsset>(original.Asset);
		ASSERT_TRUE(old);
		EXPECT_EQ(old->IndexData().size(), 6u);
		ASSERT_TRUE(assets.ReplaceCookedLevel(102, 1, 1));
		for (unsigned i = 0; i < 16; ++i)
			ASSERT_TRUE(assets.ReplaceCookedLevel(71, i % 2, 1));
		assets.WaitForIdle();
		auto active = assets.QueryResidency(71);
		ASSERT_EQ(active.Active, (ResidencyDetail{DetailKind::MeshLOD, 1, 1}));
		ASSERT_TRUE(active.Pin);
		EXPECT_EQ(std::dynamic_pointer_cast<const MeshAsset>(active.Pin)->IndexData().size(), 3u);
		EXPECT_EQ(old->IndexData().size(), 6u);
		EXPECT_EQ(old->GetMagic(), active.Pin->GetMagic());
		auto mip = std::dynamic_pointer_cast<const TextureAsset>(assets.PinResident(102).Asset);
		ASSERT_TRUE(mip);
		EXPECT_EQ(mip->GetWidth(), 1u);
		ASSERT_TRUE(assets.ReplaceCookedLevel(71, 0, 99));
		assets.WaitForIdle();
		EXPECT_EQ(assets.PinResident(71).Asset, active.Pin);
		EXPECT_LE(assets.GetMemoryUsage().Committed(), 65536u);
	}
} // namespace Mixture::Tests

namespace Mixture::Tests
{
	TEST(ChunkIndexTests, PredictsApproachAndSharesNearestDemand)
	{
		SpatialDemand demand;
		demand.Begin({0, 0, 0});
		demand.Add(71, {12, 0, 0});
		EXPECT_EQ(demand.Desired(71, 0), 1u);
		demand.Begin({1, 0, 0});
		demand.Add(71, {12, 0, 0});
		EXPECT_EQ(demand.Desired(71, 1), 0u);
		demand.Begin({0, 0, 0});
		demand.Add(71, {12, 0, 0});
		EXPECT_EQ(demand.Desired(71, 0), 1u);
		demand.Add(71, {1, 0, 0});
		EXPECT_EQ(demand.Desired(71, 1), 0u);
		demand.Begin({0, 0, 0});
		demand.Add(71, {9, 0, 0});
		EXPECT_EQ(demand.Desired(71, 1), 1u);
		EXPECT_EQ(demand.Desired(71, 0), 0u);
	}
} // namespace Mixture::Tests
