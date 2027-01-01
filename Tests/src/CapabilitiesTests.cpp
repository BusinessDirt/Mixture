// Model a translation unit where Windows GDI was included before the RHI.
// The header must preserve both the engine type name and the caller's macro.
#define DeviceCapabilities DeviceCapabilitiesW
#include "Mixture/Render/RHI/DeviceCapabilities.hpp"
#ifndef DeviceCapabilities
#error "RHI header removed the caller's DeviceCapabilities macro"
#endif
#undef DeviceCapabilities
#include <type_traits>
#include <utility>

static_assert(std::is_same_v<decltype(Mixture::RHI::GetCapabilities(std::declval<const Mixture::RHI::IGraphicsDevice&>())), Mixture::RHI::DeviceCapabilities>);

#include "Mixture/Render/RHI/IGraphicsDevice.hpp"
#include <gtest/gtest.h>
#include <array>

namespace Mixture::Tests
{
	namespace
	{
		class LegacyDevice final : public RHI::IGraphicsDevice
		{
		public:
			Ref<RHI::IShader> CreateShader(const void*, size_t, RHI::ShaderStage, RHI::ShaderIdentity, const ShaderReflectionData&) override
			{
				return {};
			}

			Ref<RHI::IBuffer> CreateBuffer(const RHI::BufferDesc&, std::span<const std::byte>) override
			{
				return {};
			}

			Ref<RHI::ITexture> CreateTexture(const RHI::TextureDesc&, std::span<const std::byte>) override
			{
				return {};
			}

			Ref<RHI::IPipeline> CreatePipeline(const RHI::PipelineDesc&) override
			{
				return {};
			}

			void WaitForIdle() override {}
		};
	} // namespace

	TEST(CapabilitiesTests, LegacyDeviceFallback)
	{
		LegacyDevice device;
		auto caps = RHI::GetCapabilities(device);
		EXPECT_FALSE(caps.RayShadows);
		EXPECT_FALSE(caps.MaterialIndexing);
		EXPECT_FALSE(caps.AllocatedBytes);
		EXPECT_FALSE(caps.GraphicsFamily);
		EXPECT_FALSE(caps.FrameTimestamps);
		EXPECT_EQ(caps.ColorSamples, 1u);
		EXPECT_EQ(caps.DepthSamples, 1u);
		EXPECT_EQ(device.ChooseSamples(8, std::array{RHI::Format::R8G8B8A8_UNORM}, RHI::Format::D32_FLOAT), 1u);
	}
} // namespace Mixture::Tests
