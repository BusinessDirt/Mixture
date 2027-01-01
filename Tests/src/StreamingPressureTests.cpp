#include "Mixture/Assets/AssetRegistry.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Assets/GltfImporter.hpp"
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>

namespace Mixture::Tests
{
	TEST(StreamingPressureTests, ReversalUnderPressure)
	{
		namespace fs = std::filesystem;
		auto& assets = AssetManager::Get();
		RHI::CompletionFrontier frontier;
		uint32_t submitted = 0, committed = 0;
		const fs::path root = fs::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));

		struct Cleanup
		{
			AssetManager& Assets;
			RHI::CompletionFrontier& Frontier;
			fs::path Root;

			~Cleanup()
			{
				for (uint32_t i = 0; i < 4; ++i)
					Frontier.Signal({i, UINT64_MAX});
				Assets.Shutdown();
				Assets.SetMemoryLimits(512 * 1024 * 1024, 512 * 1024 * 1024);
				std::error_code error;
				std::filesystem::remove_all(Root, error);
			}
		} cleanup{assets, frontier, root};

		const fs::path fixture = "Tests/Fixtures/Playable/triangle.glb";
		std::ifstream file(fixture, std::ios::binary);
		const std::vector<char> bytes{std::istreambuf_iterator<char>(file), {}};
		auto decoded = ImportGlb(std::as_bytes(std::span(bytes)), {71, AssetType::Mesh, "triangle.glb"});
		ASSERT_TRUE(decoded);
		const size_t capacity = 2 * (*decoded)->GetMemoryUsage();
		RecordProperty("TwoMeshBytes", std::to_string(capacity));
		auto executor = IAssetExecutor::Create();
		auto* reader = executor.get();
		assets.Init(std::move(executor));
		assets.SetMemoryLimits(capacity, 64 * 1024 * 1024);
		fs::create_directories(root / "Mesh");
		const auto path = root / "Mesh/triangle.glb";
		fs::copy_file(fixture, path);
		ASSERT_TRUE(AssetSerializer::WriteMetadata({71, AssetType::Mesh, path}));
		assets.SetAssetRoot(root);
		assets.SetUploadBackend([&]
								{ return RHI::QueueToken{submitted++, 1}; }, [&](const auto& uses)
								{ return frontier.IsComplete(uses); });
		assets.SetUploader(AssetType::Mesh, [&](const auto& candidate)
						   { return [&, candidate]
							 { ++committed; }; });
		auto pump = [&]
		{
			assets.PublishPending(0);
			reader->WaitForIdle();
			reader->WaitForDecodes();
			assets.PublishPending();
			EXPECT_LE(assets.GetMemoryUsage().Committed(), capacity);
		};
		auto first = assets.RequestAsset(71);
		pump();
		ASSERT_EQ(submitted, 1u);
		assets.CancelRequest(first);
		assets.PublishPending();
		ASSERT_GT(assets.GetMemoryUsage().Retiring, 0u);
		auto next = assets.RequestAsset(71);
		pump();
		ASSERT_EQ(submitted, 2u);
		frontier.Signal({1, 1});
		assets.PublishPending();
		const auto newer = assets.PinResident(71);
		ASSERT_TRUE(newer.Asset);
		EXPECT_LE(assets.GetMemoryUsage().Committed(), capacity);
		frontier.Signal({0, 1});
		assets.PublishPending();
		EXPECT_EQ(assets.PinResident(71).Asset, newer.Asset);
		EXPECT_EQ(committed, 1u);
		EXPECT_EQ(assets.GetMemoryUsage().Retiring, 0u);
		EXPECT_EQ(next.Status(), ResidencyStatus::Published);
	}
} // namespace Mixture::Tests

namespace Mixture::Tests
{
	TEST(StreamingPressureTests, RangeOverflowAndExplicitFallback)
	{
		auto& assets = AssetManager::Get();
		assets.Init();

		struct Cleanup
		{
			~Cleanup()
			{
				AssetManager::Get().Shutdown();
			}
		} cleanup;

		constexpr auto maximum = std::numeric_limits<uint32_t>::max();
		EXPECT_EQ(assets.RequestMipRange(71, maximum - 1, 2, 0, FallbackPolicy::Whole).Status(), ResidencyStatus::Invalid);
		EXPECT_EQ(assets.RequestMeshLOD(71, maximum, 0, FallbackPolicy::Whole).Status(), ResidencyStatus::Invalid);
		EXPECT_EQ(assets.RequestMipRange(71, 0, 0).Status(), ResidencyStatus::Invalid);
		auto unsupported = assets.RequestMipRange(71, maximum - 1, 1);
		EXPECT_EQ(unsupported.Status(), ResidencyStatus::Unsupported);
		EXPECT_FALSE(unsupported.Effective());
		auto partial = assets.RequestMipRange(71, 1, 2, 10, FallbackPolicy::Whole);
		auto whole = assets.RequestAsset(71, 20);
		assets.CancelRequest(whole);
		assets.SetStreamingPriority(partial, 30);
		assets.PublishPending();
		auto snapshot = assets.QueryResidency(71);
		ASSERT_EQ(snapshot.Desired.size(), 1u);
		EXPECT_EQ(snapshot.Desired.front(), (ResidencyDetail{DetailKind::Mips, 1, 2}));
		EXPECT_EQ(snapshot.Effective, ResidencyDetail{});
		EXPECT_EQ(snapshot.Priority, 30u);
		EXPECT_EQ(whole.Status(), ResidencyStatus::Cancelled);
		EXPECT_FALSE(snapshot.Active);
	}
} // namespace Mixture::Tests

namespace Mixture::Tests
{
	TEST(StreamingPressureTests, TrashRetiresOldPinAndRestorationReadsFreshBytes)
	{
		auto& assets = AssetManager::Get();
		auto& registry = AssetRegistry::Get();
		const auto root = std::filesystem::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));

		struct Cleanup
		{
			AssetManager& Assets;
			std::filesystem::path Root;

			~Cleanup()
			{
				Assets.Shutdown();
				std::error_code error;
				std::filesystem::remove_all(Root, error);
			}
		} cleanup{assets, root};

		assets.Init();
		const auto path = root / "Mesh/triangle.glb";
		std::filesystem::create_directories(path.parent_path());
		std::filesystem::copy_file("Tests/Fixtures/Playable/triangle.glb", path);
		ASSERT_TRUE(AssetSerializer::WriteMetadata({71, AssetType::Mesh, path}));
		assets.SetAssetRoot(root);
		auto first = assets.RequestAsset(71);
		assets.WaitForIdle();
		auto pin = assets.PinResident(71);
		ASSERT_TRUE(pin.Asset);
		auto original = registry.GetMetadata(71);
		ASSERT_TRUE(AssetSerializer::MovePair(root, original, {}));
		assets.ForgetDeleted(original);
		assets.PublishPending();
		EXPECT_FALSE(assets.PinResident(71).Asset);
		EXPECT_GT(assets.GetMemoryUsage().Retiring, 0u);
		EXPECT_EQ(pin.Asset->GetID(), UUID(71));
		std::filesystem::copy_file("Tests/Fixtures/Playable/triangle.glb", path);
		ASSERT_TRUE(AssetSerializer::WriteMetadata({71, AssetType::Mesh, path}));
		ASSERT_TRUE(registry.RegisterAsset(original));
		auto restored = assets.RequestAsset(71);
		assets.WaitForIdle();
		const auto next = assets.PinResident(71);
		ASSERT_TRUE(next.Asset);
		EXPECT_NE(next.Asset, pin.Asset);
		EXPECT_NE(next.Revision, pin.Revision);
	}
} // namespace Mixture::Tests
