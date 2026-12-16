#include <gtest/gtest.h>
#include "Mixture/Render/SceneRenderer.hpp"
#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Entity.hpp"
#include "Mixture/Scene/Components.hpp"

namespace Mixture::Tests
{
    TEST(SceneRendererTests, SnapshotSurvivesSceneEditsAndSkipsDisabledMeshes)
    {
        Scene scene;
        auto visible = scene.CreateEntity("Shown");
        visible.AddComponent<MeshRendererComponent>();
        auto hidden = scene.CreateEntity("Hidden");
        hidden.AddComponent<MeshRendererComponent>();
        hidden.GetComponent<MeshRendererComponent>().Enabled = false;
        const auto snapshot = SceneView::Extract(scene, 1.0f);
        ASSERT_EQ(snapshot.Draws.size(), 1u);
        auto surface = visible.GetComponent<MeshRendererComponent>().MaterialAsset;
        scene.DestroyEntity(visible);
        EXPECT_TRUE(SceneView::Extract(scene, 1.0f).Draws.empty());
        EXPECT_EQ(snapshot.Draws.front().Surface, surface);
        hidden.GetComponent<MeshRendererComponent>().Enabled = true;
        EXPECT_EQ(SceneView::Extract(scene, 1.0f).Draws.size(), 1u);
    }
}
