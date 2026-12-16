#include <gtest/gtest.h>
#include "../../Editor/include/EditorContext.hpp"

namespace Mixture::Tests
{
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
}
