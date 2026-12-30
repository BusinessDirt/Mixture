#include <gtest/gtest.h>
#include "../../Editor/include/Panels/ConsoleLogs.hpp"
#include <thread>
#include "../../Editor/include/EditorContext.hpp"

namespace Mixture::Tests
{
	TEST(EditorContextTests, ConsoleBoundsFiltersAndDetaches)
	{
		auto logger = Opal::LogRegistry::Get().GetLogger("Tests/Console");
		ConsoleLogs logs;
		logs.Attach();
		for (size_t i = 0; i < ConsoleLogs::Capacity; ++i)
			logs.Add(LogLevel::Info, "old");
		std::thread worker([&]
						   { logger->warn("worker warning"); });
		worker.join();
		logs.Detach();
		logger->error("after detach");
		const auto snapshot = logs.Snapshot();
		ASSERT_EQ(snapshot.size(), ConsoleLogs::Capacity);
		EXPECT_TRUE(snapshot.back().Matches(false, true, false, "worker"));
		EXPECT_FALSE(snapshot.back().Matches(true, false, true, ""));
		EXPECT_FALSE(snapshot.back().Matches(true, true, true, "missing"));
	}

	TEST(EditorContextTests, DeferredEditsRespectSceneReplacement)
    {
        auto first = Scene::Create();
        EditorContext context(first);
        auto spawn = [](EditorContext& editor) { editor.GetScene()->CreateEntity("Deferred"); };
        context.Defer(spawn);
        EXPECT_TRUE(first->GetAllEntities().empty());
        context.ApplyEdits();
        EXPECT_EQ(first->GetAllEntities().size(), 1u);
        context.Defer(spawn);
        context.SetScene(Scene::Create());
        context.ApplyEdits();
        EXPECT_TRUE(context.GetScene()->GetAllEntities().empty());
        EXPECT_EQ(first->GetAllEntities().size(), 1u);
    }

    TEST(EditorContextTests, SelectionIsScopedToTheLiveScene)
	{
		auto first = Scene::Create("First");
		auto second = Scene::Create("Second");
		EditorContext context(first);
		auto original = first->CreateEntity();
		auto replacement = second->CreateEntityWithUUID(original.GetUUID());
		context.Select(original);
		EXPECT_EQ(context.GetSelectedEntity(), original);
		context.SetScene(second);
		EXPECT_FALSE(context.GetSelectedEntity().IsValid());
		context.Select(original);
		EXPECT_FALSE(context.GetSelectedEntity().IsValid());
		context.Select(replacement);
		second->DestroyEntity(replacement);
		EXPECT_FALSE(context.GetSelectedEntity().IsValid());
		context.SetScene(nullptr);
		EXPECT_FALSE(context.GetSelectedEntity().IsValid());
	}
} // namespace Mixture::Tests
