#include "../../Editor/include/EditorContext.hpp"
#include "../../Editor/include/ThumbnailCache.hpp"
#include <gtest/gtest.h>

namespace Mixture::Tests
{
	TEST(AssignmentTests, StaleDropsAndSceneReplacement)
	{
		auto& registry = AssetRegistry::Get();
		const UUID mesh, material;
		ASSERT_TRUE(registry.RegisterAsset({mesh, AssetType::Mesh, "assignment.glb"}));
		ASSERT_TRUE(registry.RegisterAsset({material, AssetType::Material, "assignment.surface"}));
		auto scene = Scene::Create("Authoring");
		EditorContext editor(scene);
		auto entity = scene->CreateEntity();
		const auto id = entity.GetUUID();
		auto& renderer = entity.AddComponent<MeshRendererComponent>();
		EXPECT_FALSE(editor.Assign(id, {mesh, AssetType::Material}));
		EXPECT_TRUE(editor.Assign(id, {mesh, AssetType::Mesh}));
		EXPECT_TRUE(editor.Assign(id, {material, AssetType::Material}));
		EXPECT_EQ(renderer.MaterialID, material);
		EXPECT_TRUE(editor.UndoAssignment());
		EXPECT_FALSE(renderer.MaterialID.IsValid());
		EXPECT_EQ(renderer.MeshID, mesh);
		EXPECT_TRUE(editor.RedoAssignment());
		EXPECT_EQ(renderer.MaterialID, material);
		registry.UnregisterAsset(mesh);
		registry.UnregisterAsset(material);
		EXPECT_FALSE(editor.Assign(id, {mesh, AssetType::Mesh}));
		editor.SetScene(Scene::Create("New"));
		EXPECT_FALSE(editor.UndoAssignment());
		EXPECT_FALSE(editor.RedoAssignment());
	}

	TEST(AssignmentTests, PreviewBudgetAndGeneration)
	{
		ThumbnailCache cache(2 * sizeof(ThumbnailCache::Image));
		auto preview = [&](UUID id, uint64_t revision, uint8_t red)
		{
			TextureAsset asset(id, "pixel", 1, 1, RHI::Format::R8G8B8A8_UNORM, Vector<uint8_t>{red, 0, 0, 255});
			const auto* image = cache.Preview(asset, revision);
			ASSERT_TRUE(image);
			EXPECT_EQ(image->back()[0], red);
		};
		preview(1, 1, 10);
		preview(2, 1, 20);
		preview(1, 2, 30);
		preview(3, 1, 40);
		EXPECT_TRUE(cache.Contains(1));
		EXPECT_FALSE(cache.Contains(2));
		EXPECT_TRUE(cache.Contains(3));
	}
} // namespace Mixture::Tests
