#include "../../Editor/include/PlaySession.hpp"
#include <gtest/gtest.h>

namespace Mixture::Tests
{
	TEST(PlaySessionTests, TwoRestarts)
	{
		auto author = Scene::Create();
		EditorContext editor(author);
		auto player = author->CreateEntityWithUUID(202, "Player");
		player.AddComponent<MeshRendererComponent>();
		editor.Select(player);
		PlaySession play;
		EXPECT_FALSE(play.Start(editor, true));
		EXPECT_EQ(editor.GetScene(), author);
		UUID clip;
		auto& registry = AssetRegistry::Get();
		ASSERT_TRUE(registry.RegisterAsset({clip, AssetType::AudioClip, "play-session-test.wav"}));
		ASSERT_TRUE(editor.Assign(202, {clip, AssetType::AudioClip}));
		for (int i = 0; i < 3; ++i)
		{
			ASSERT_TRUE(play.Start(editor, true));
			EXPECT_FALSE(play.Start(editor, true));
			EXPECT_NE(editor.GetScene(), author);
			EXPECT_EQ(editor.GetSelectedEntity().GetUUID(), UUID(202));
			play.Tick(.25f, {1, 0, false});
			EXPECT_EQ(editor.GetSelectedEntity().GetComponent<TransformComponent>().Position.x, .25f);
			editor.Defer([](EditorContext&)
						 { ADD_FAILURE() << "Leaked simulation edit"; });
			play.Stop();
			play.Stop();
			editor.ApplyEdits();
			EXPECT_EQ(editor.GetScene(), author);
			EXPECT_EQ(editor.GetSelectedEntity(), player);
			EXPECT_EQ(player.GetComponent<TransformComponent>().Position.x, 0);
		}
		EXPECT_TRUE(editor.UndoAssignment());
		EXPECT_FALSE(player.GetComponent<MeshRendererComponent>().TriggerClip.IsValid());
		registry.UnregisterAsset(clip);
	}
} // namespace Mixture::Tests
