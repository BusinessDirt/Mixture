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
