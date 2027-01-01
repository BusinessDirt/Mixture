#include "../../Editor/include/ScriptEditing.hpp"
#include <fstream>
#include <limits>
#include "../../Editor/include/PlaySession.hpp"
#include <gtest/gtest.h>

namespace Mixture::Tests
{
	TEST(PlaySessionTests, InspectorReportsScriptEditsAndHonorsSceneLimits)
	{
		MeshRendererComponent mesh;
		EXPECT_TRUE(SetScriptParameter(mesh, "speed", 2));
		EXPECT_FALSE(SetScriptParameter(mesh, "speed", 2));
		EXPECT_FALSE(SetScriptParameter(mesh, "", 2));
		EXPECT_FALSE(SetScriptParameter(mesh, std::string(65, 'a'), 1));
		EXPECT_FALSE(SetScriptParameter(mesh, "speed", std::numeric_limits<float>::infinity()));
		EXPECT_EQ(mesh.ScriptParameters.at("speed"), 2);
		for (int i = 0; i < 31; ++i)
			ASSERT_TRUE(SetScriptParameter(mesh, std::to_string(i), 0));
		EXPECT_FALSE(SetScriptParameter(mesh, "overflow", 1));
		EXPECT_TRUE(SetScriptParameter(mesh, "speed", 3));
		EXPECT_EQ(mesh.ScriptParameters.size(), 32);
		EXPECT_TRUE(ScriptRuntime::Validate(PlayerTemplate));
	}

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

namespace Mixture::Tests
{
	TEST(PlaySessionTests, TrustedReloadKeepsAuthoringState)
	{
		auto& assets = AssetManager::Get();
		const auto root = std::filesystem::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));

		struct Cleanup
		{
			AssetManager& Manager;
			std::filesystem::path Root;

			~Cleanup()
			{
				Manager.Shutdown();
				std::error_code error;
				std::filesystem::remove_all(Root, error);
			}
		} cleanup{assets, root};

		assets.Init();
		std::filesystem::create_directories(root / "Script");
		const auto path = root / "Script/Player.cs";
		ASSERT_TRUE(std::filesystem::copy_file("Tests/Fixtures/Playable/Player.cs", path));
		ASSERT_TRUE(AssetSerializer::WriteMetadata({104, AssetType::Script, path}));
		assets.SetAssetRoot(root);
		auto& registry = AssetRegistry::Get();
		ASSERT_TRUE(registry.RegisterAsset({103, AssetType::AudioClip, "test.wav"}));
		auto scene = Scene::Create();
		auto player = scene->CreateEntityWithUUID(202, "Player");
		auto& mesh = player.AddComponent<MeshRendererComponent>();
		mesh.TriggerClip = 103;
		mesh.ScriptID = 104;
		ASSERT_TRUE(SetScriptParameter(mesh, "speed", 2));
		ASSERT_TRUE(SetScriptParameter(mesh, "boost", 1.5f));
		ASSERT_TRUE(SetScriptParameter(mesh, "future", 17));
		SceneSerializer{}.Save(root / "world", CaptureScene(*scene));
		auto saved = ReadSceneFile(root / "world");
		ASSERT_TRUE(saved);
		auto restored = InstantiateScene(**saved);
		ASSERT_TRUE(restored);
		EditorContext editor(*restored);
		PlaySession session;
		auto position = [&]
		{ return editor.GetScene()->GetEntityByUUID(202).GetComponent<TransformComponent>().Position.x; };
		ASSERT_TRUE(session.Start(editor, true));
		session.Tick(.25f, {1, 0, false});
		EXPECT_EQ(position(), .25f);
		session.Stop();
		ASSERT_TRUE(session.Start(editor, true, true));
		assets.WaitForIdle();
		session.RefreshScripts(true);
		session.Tick(.25f, {1, 0, false});
		EXPECT_EQ(position(), .75f);
		std::ofstream(path) << "return syntax(";
		ASSERT_TRUE(assets.ReloadAsset(104));
		assets.WaitForIdle();
		session.RefreshScripts(true);
		session.Tick(.25f, {1, 0, false});
		EXPECT_EQ(position(), 1.5f);
		std::ofstream(path) << "public sealed class Player : Script { public override (float X,float Y,bool Click) Update(float dt,float x,float y,bool t,float s) => (2*x*s*dt,y*s*dt,t); }";
		ASSERT_TRUE(assets.ReloadAsset(104));
		assets.WaitForIdle();
		session.RefreshScripts(true);
		session.Tick(.25f, {1, 0, false});
		EXPECT_EQ(position(), 2.5f);
		session.Stop();
		session.Stop();
		EXPECT_EQ(position(), 0.f);
		EXPECT_EQ(editor.GetScene()->GetEntityByUUID(202).GetComponent<MeshRendererComponent>().ScriptParameters.at("future"), 17);
	}
} // namespace Mixture::Tests
