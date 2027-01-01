#include "Mixture/Audio/Mixer.hpp"
#include <gtest/gtest.h>
#include <array>

namespace Mixture::Tests
{
	namespace
	{
		auto Wave()
		{
			return std::to_array<unsigned char>({'R', 'I', 'F', 'F', 40, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0, 128, 187, 0, 0, 0, 119, 1, 0, 2, 0, 16, 0, 'd', 'a', 't', 'a', 4, 0, 0, 0, 0, 64, 0, 192});
		}
	} // namespace

	TEST(AudioTests, TruncatedChunk)
	{
		auto bytes = Wave();
		auto input = std::as_bytes(std::span(bytes));
		for (size_t n = 0; n < input.size(); ++n)
			EXPECT_FALSE(DecodeWav(input.first(n)));
		bytes[40] = 255;
		EXPECT_FALSE(DecodeWav(input));
		bytes[40] = 4;
		bytes[20] = 3;
		EXPECT_FALSE(DecodeWav(input));
	}

	TEST(AudioTests, ReleasedClipStillPinned)
	{
		auto bytes = Wave();
		auto clip = DecodeWav(std::as_bytes(std::span(bytes)));
		ASSERT_TRUE(clip);
		Mixer mixer;
		const auto old = mixer.Play(*clip, .5f, false);
		clip->reset();
		std::array<float, 6> output{};
		mixer.Render(output);
		EXPECT_EQ(output, (std::array<float, 6>{.25f, .25f, -.25f, -.25f, 0, 0}));
		auto next = mixer.Play(*DecodeWav(std::as_bytes(std::span(bytes))), 2, true);
		EXPECT_FALSE(mixer.Stop(old));
		mixer.Render(output);
		EXPECT_EQ(output[4], .5f);
		EXPECT_TRUE(mixer.Stop(next));
		mixer.Render(output);
		EXPECT_EQ(output, (std::array<float, 6>{}));
	}

	TEST(AudioTests, BoundedVoices)
	{
		auto bytes = Wave();
		auto clip = DecodeWav(std::as_bytes(std::span(bytes)));
		ASSERT_TRUE(clip);
		Mixer mixer;
		for (size_t i = 0; i < Mixer::Capacity; ++i)
			EXPECT_TRUE(mixer.Play(*clip, 1, true));
		EXPECT_FALSE(mixer.Play(*clip, 1, true));
	}
} // namespace Mixture::Tests
