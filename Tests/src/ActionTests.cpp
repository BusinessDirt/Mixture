#include "Mixture/Input/Actions.hpp"
#include <gtest/gtest.h>
#include <limits>
#include <cmath>

namespace Mixture::Tests
{
	TEST(ActionTests, UnplugMoving)
	{
		Actions actions;
		actions.Sample({0, true, 1, 0, true}, false);
		actions.Sample({}, false);
		auto state = actions.ConsumeTick();
		EXPECT_EQ(state.MoveX, 0);
		EXPECT_FALSE(state.TriggerPressed);
		actions.Sample({1, true, 0, 0, true}, false);
		EXPECT_FALSE(actions.ConsumeTick().TriggerPressed);
	}

	TEST(ActionTests, EdgeAcrossTicks)
	{
		Actions actions;
		PadSample pad{0, true, 0, 0, true};
		actions.Sample(pad, false);
		actions.Sample(pad, false);
		EXPECT_TRUE(actions.ConsumeTick().TriggerPressed);
		for (int i = 0; i < 3; ++i)
			EXPECT_FALSE(actions.ConsumeTick().TriggerPressed);
		actions.Sample(pad, true);
		actions.Sample(pad, false);
		EXPECT_FALSE(actions.ConsumeTick().TriggerPressed);
		pad.Trigger = false;
		actions.Sample(pad, false);
		pad.Trigger = true;
		actions.Sample(pad, false);
		pad.Trigger = false;
		actions.Sample(pad, false);
		EXPECT_TRUE(actions.ConsumeTick().TriggerPressed);
	}

	TEST(ActionTests, RadialBoundsAndCapture)
	{
		Actions actions;
		actions.Sample({0, true, .15f, 0}, false);
		EXPECT_EQ(actions.ConsumeTick().MoveX, 0);
		actions.Sample({0, true, 2, -1}, false);
		auto state = actions.ConsumeTick();
		EXPECT_NEAR(std::hypot(state.MoveX, state.MoveY), 1.f, 1e-6f);
		EXPECT_GT(state.MoveY, 0);
		actions.Sample({0, true, std::numeric_limits<float>::quiet_NaN(), 0}, false);
		EXPECT_EQ(actions.ConsumeTick().MoveX, 0);
		actions.Sample({0, true, 1, 0, true}, true);
		EXPECT_EQ(actions.ConsumeTick().MoveX, 0);
		EXPECT_FALSE(actions.ConsumeTick().TriggerPressed);
	}
} // namespace Mixture::Tests
