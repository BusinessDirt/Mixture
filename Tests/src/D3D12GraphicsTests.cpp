#include <gtest/gtest.h>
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
