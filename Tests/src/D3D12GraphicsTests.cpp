#include "Mixture/Assets/Shaders/ShaderCompiler.hpp"
#include "Mixture/Assets/Shaders/SlangShaderReflector.hpp"
#include <gtest/gtest.h>

namespace Mixture::Tests
{
	namespace
	{
		const std::string MeshShader = R"slang(
struct Tint { float4 color; };
ConstantBuffer<Tint> tint : register(b2, space0);
[shader("vertex")]
float4 vertexMain(float3 position : POSITION) : SV_Position
{
    return float4(position.xy, 0.5, 1.0);
}
[shader("fragment")]
float4 pixelMain() : SV_Target { return tint.color; }
)slang";
	}

	TEST(D3D12GraphicsTests, ReflectsIndexedDrawStages)
	{
		if (!ShaderCompiler::IsAvailable())
			GTEST_SKIP() << "Slang unavailable";
		auto vs = ShaderCompiler::CompileDxilStage(MeshShader, RHI::ShaderStage::Vertex);
		auto ps = ShaderCompiler::CompileDxilStage(MeshShader, RHI::ShaderStage::Fragment);
		ASSERT_TRUE(vs.Succeeded()) << vs.Diagnostics;
		ASSERT_TRUE(ps.Succeeded()) << ps.Diagnostics;
		EXPECT_NE(vs.Bytecode, ps.Bytecode);
		ASSERT_EQ(ps.Reflection.UniformBuffers.size(), 1u);
		EXPECT_EQ(ps.Reflection.UniformBuffers.front().Binding, 2u);
		EXPECT_FALSE(ShaderCompiler::CompileDxilStage(MeshShader, RHI::ShaderStage::Compute).Succeeded());
	}
} // namespace Mixture::Tests
#if defined(_WIN32)
#include "Platform/D3D12/Bootstrap.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdlib>
#include <string_view>

namespace Mixture::Tests
{
	TEST(D3D12GraphicsTests, BootstrapResize)
	{
		const auto* mode = std::getenv("MIXTURE_D3D12_TEST");
		if (!mode)
			GTEST_SKIP() << "Set MIXTURE_D3D12_TEST to hardware or warp on an interactive Windows desktop with Graphics Tools";
		const bool warp = std::string_view(mode) == "warp";
		ASSERT_TRUE(warp || std::string_view(mode) == "hardware");

		struct Window
		{
			HWND Handle = CreateWindowExW(0, L"STATIC", L"Mixture D3D12", WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, 320, 240, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);

			~Window()
			{
				if (Handle)
					DestroyWindow(Handle);
			}
		} window;

		ASSERT_NE(window.Handle, nullptr);
		D3D12::Bootstrap context(window.Handle, 320, 240, warp, true);
		RecordProperty("AdapterKind", mode);
		const auto name = context.Adapter();
		RecordProperty("Adapter", ::testing::PrintToString(name));
		constexpr std::array<float, 4> green{0, 1, 0, 1};
		constexpr std::array<uint8_t, 4> pixel{0, 255, 0, 255};
		ASSERT_TRUE(context.PresentClear(green));
		EXPECT_EQ(context.ReadPixel(), pixel);
		const auto previous = context.LastFence();
		ShowWindow(window.Handle, SW_MINIMIZE);
		context.Resize(0, 0);
		EXPECT_FALSE(context.PresentClear(green));
		EXPECT_EQ(context.LastFence(), previous);
		ShowWindow(window.Handle, SW_RESTORE);
		ASSERT_TRUE(SetWindowPos(window.Handle, nullptr, 0, 0, 640, 360, SWP_NOMOVE | SWP_NOZORDER));
		context.Resize(640, 360);
		for (int i = 0; i < 5; ++i)
			ASSERT_TRUE(context.PresentClear(green));
		EXPECT_GT(context.LastFence(), previous);
		EXPECT_EQ(context.ReadPixel(), pixel);
		EXPECT_EQ(context.DebugErrors(), 0u);
	}
} // namespace Mixture::Tests
#else
#include "Mixture/Core/Application.hpp"
#include "Mixture/Render/RHI/IGraphicsContext.hpp"

namespace Mixture::Tests
{
	TEST(D3D12GraphicsTests, UnsupportedPlatform)
	{
		ApplicationDescription description{};
		description.API = RHI::GraphicsAPI::D3D12;
		EXPECT_FALSE(RHI::IGraphicsContext::Create(description, nullptr));
	}
} // namespace Mixture::Tests
#endif
