#include "../../Editor/include/Panels/ShaderPreview.hpp"
#include <gtest/gtest.h>

namespace Mixture::Tests
{
	TEST(ShaderPreviewTests, ShaderBurst)
	{
		using namespace std::chrono_literals;
		ShaderPreview model;
		ShaderPreview::Clock::time_point now{};
		model.QueuePreview(101, "old", 1, now);
		model.QueuePreview(101, "last", 2, now + 200ms);
		EXPECT_FALSE(model.Take(now + 449ms));
		auto job = model.Take(now + 450ms);
		ASSERT_TRUE(job);
		EXPECT_EQ(job->Source, "last");
		EXPECT_FALSE(model.Take(now + 1s));
		EXPECT_FALSE(model.ApplyPreview(1, {.Bytecode = {1}}));
		EXPECT_TRUE(model.ApplyPreview(2, {.Bytecode = {1}}));
		EXPECT_TRUE(model.Valid());
		model.QueuePreview(101, "invalid", 3, now);
		ASSERT_TRUE(model.Take(now + 1s));
		EXPECT_TRUE(model.ApplyPreview(3, {.Diagnostics = "Shader.slang(17,2): error"}));
		EXPECT_EQ(model.Line(), 17u);
		EXPECT_TRUE(model.Reflection());
		EXPECT_FALSE(model.Valid());
		model.QueuePreview(101, "repair", 4, now);
		ASSERT_TRUE(model.Take(now + 1s));
		EXPECT_TRUE(model.ApplyPreview(4, {.Bytecode = {2}}));
		EXPECT_TRUE(model.Valid());
	}
} // namespace Mixture::Tests
