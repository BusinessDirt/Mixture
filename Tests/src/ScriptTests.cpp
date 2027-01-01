#include "Mixture/Scripting/ScriptRuntime.hpp"
#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Entity.hpp"
#include <gtest/gtest.h>

namespace Mixture::Tests
{
	namespace
	{
		constexpr auto Player = "public sealed class Player : Script { public override (float X,float Y,bool Click) Update(float dt,float x,float y,bool t,float s) => (x*s*dt,y*s*dt,t); }";
	}

	TEST(ScriptTests, UntrustedReopen)
	{
		auto scene = Scene::Create();
		scene->CreateEntityWithUUID(202, "Player");
		ScriptRuntime runtime(scene);
		EXPECT_TRUE(ScriptRuntime::Validate(Player));
		EXPECT_FALSE(ScriptRuntime::Validate("class Player {}"));
		EXPECT_TRUE(ScriptRuntime::Validate("public class Player : Script { public Player() => throw new System.Exception(); public override (float X,float Y,bool Click) Update(float dt,float x,float y,bool t,float s) => (0,0,false);}"));
		EXPECT_FALSE(runtime.Start(202, Player));
		EXPECT_FALSE(runtime.Active(202));
		EXPECT_FALSE(runtime.Reload(202, Player));
	}

	TEST(ScriptTests, BrokenInstanceIsolation)
	{
		auto scene = Scene::Create();
		auto actor = scene->CreateEntityWithUUID(202, "Player");
		scene->CreateEntityWithUUID(203, "Broken");
		ScriptRuntime runtime(scene, true);
		ASSERT_TRUE(runtime.Start(202, Player));
		EXPECT_FALSE(runtime.Reload(202, "return broken("));
		EXPECT_FALSE(runtime.Reload(202, "public class Player : Script {public override void Create() => throw new System.Exception(); public override (float X,float Y,bool Click) Update(float dt,float x,float y,bool t,float s) => (0,0,false);}"));
		ASSERT_TRUE(runtime.Start(203, "public sealed class Player : Script { public override (float X,float Y,bool Click) Update(float dt,float x,float y,bool t,float s) { while(true) {} } }"));
		EXPECT_FALSE(runtime.Update(203, .1f, {}, 1));
		EXPECT_FALSE(runtime.Active(203));
		auto result = runtime.Update(202, .25f, {1, 0, true}, 2);
		ASSERT_TRUE(result);
		EXPECT_TRUE(*result);
		EXPECT_EQ(actor.GetComponent<TransformComponent>().Position.x, .5f);
		scene->DestroyEntity(actor);
		scene->CreateEntityWithUUID(202, "New");
		EXPECT_FALSE(runtime.Update(202, .25f, {}, 1));
		EXPECT_FALSE(runtime.Active(202));
		runtime.Destroy(202);
	}
} // namespace Mixture::Tests
