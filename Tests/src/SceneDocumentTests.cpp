#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Scene/SceneDocument.hpp"
#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Entity.hpp"
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>

namespace Mixture::Tests
{
	TEST(SceneDocumentTests, RoundTripsHierarchyAndReferences)
	{
		Scene scene;
		auto parent = scene.CreateEntityWithUUID(42, "Parent");
		parent.AddComponent<CameraComponent>();
		auto child = scene.CreateEntityWithUUID(43, "Child");
		child.SetParent(parent);
		child.AddComponent<LightComponent>();
		auto& mesh = child.AddComponent<MeshRendererComponent>();
		mesh.MeshID = 71;
		mesh.MaterialID = 72;
		auto path = std::filesystem::temp_directory_path() / (std::to_string(static_cast<uint64_t>(UUID())) + ".mxscene");
		auto doc = CaptureScene(scene);
		SceneSerializer{}.Save(path, doc);
		doc->Records.push_back(doc->Records.front());
		EXPECT_THROW(SceneSerializer{}.Save(path, doc), std::invalid_argument);
		auto loaded = ReadSceneFile(path);
		ASSERT_TRUE(loaded);
		auto world = InstantiateScene(**loaded);
		ASSERT_TRUE(world);
		auto entity = (*world)->GetEntityByUUID(43);
		ASSERT_TRUE(entity.IsValid());
		ASSERT_TRUE(entity.HasParent());
		EXPECT_TRUE(entity.GetParent().HasComponent<CameraComponent>());
		EXPECT_TRUE(entity.HasComponent<LightComponent>());
		EXPECT_EQ(entity.GetComponent<MeshRendererComponent>().MeshID, UUID(71));
		EXPECT_EQ(entity.GetComponent<MeshRendererComponent>().MaterialID, UUID(72));
		std::filesystem::resize_file(path, std::filesystem::file_size(path) - 1);
		EXPECT_FALSE(ReadSceneFile(path));
		std::filesystem::remove(path);
	}

	TEST(SceneDocumentTests, RejectsCyclesAndToleratesMissingParent)
	{
		SceneDocument doc;
		auto& record = doc.Records.emplace_back();
		record.ID = 1;
		record.Parent = 1;
		EXPECT_FALSE(InstantiateScene(doc));
		record.Parent = 2;
		auto scene = InstantiateScene(doc);
		ASSERT_TRUE(scene);
		EXPECT_FALSE((*scene)->GetEntityByUUID(1).HasParent());
	}
} // namespace Mixture::Tests

namespace Mixture::Tests
{
	TEST(SceneDocumentTests, ParameterKeysCountAgainstResidentBudget)
	{
		SceneDocument document;
		auto& record = document.Records.emplace_back();
		record.HasRenderer = true;
		record.ID = 77;
		const size_t baseline = document.GetMemoryUsage();
		for (int i = 0; i < 32; ++i)
		{
			auto key = std::to_string(i);
			key.resize(64, 'x');
			record.ScriptParameters.emplace(key, 1.f);
		}
		const size_t minimum = baseline + 32 * (64 + sizeof(decltype(record.ScriptParameters)::value_type));
		EXPECT_GE(document.GetMemoryUsage(), minimum);
		auto& assets = AssetManager::Get();
		const auto root = std::filesystem::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));

		struct Cleanup
		{
			AssetManager& Manager;
			std::filesystem::path Root;

			~Cleanup()
			{
				Manager.Shutdown();
				Manager.SetCacheSize(512 * 1024 * 1024);
				std::error_code error;
				std::filesystem::remove_all(Root, error);
			}
		} cleanup{assets, root};

		assets.Init();
		const auto path = root / "Scene/Main.mxscene";
		std::filesystem::create_directories(path.parent_path());
		SceneSerializer{}.Save(path, CreateRef<SceneDocument>(document));
		ASSERT_TRUE(AssetSerializer::WriteMetadata({73, AssetType::Scene, path}));
		assets.SetAssetRoot(root);
		assets.SetCacheSize(minimum - 1);
		auto small = assets.RequestAsset(73);
		assets.WaitForIdle();
		EXPECT_FALSE(assets.PinResident(73).Asset);
		assets.SetCacheSize(65536);
		auto large = assets.RequestAsset(73);
		assets.WaitForIdle();
		ASSERT_TRUE(assets.PinResident(73).Asset);
		EXPECT_GE(assets.GetMemoryUsage().Resident, minimum);
	}
} // namespace Mixture::Tests
