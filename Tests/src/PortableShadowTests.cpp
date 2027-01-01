#include "Mixture/Core/Application.hpp"
#include "Mixture/Assets/GltfImporter.hpp"
#include "Mixture/Render/DirectionalShadow.hpp"
#include "Platform/Vulkan/Context.hpp"
#if defined(OPAL_PLATFORM_DARWIN)
#include "Platform/Metal/Context.hpp"
#include "Platform/Metal/ShadowMask.hpp"
#endif
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <gtest/gtest.h>
#include <fstream>
#include <iterator>
#include <memory>
#include <cstdlib>
#include <vector>

namespace Mixture::Tests
{
	TEST(PortableShadowTests, VulkanComputeMatchesMovingMask)
	{
		if (!std::getenv("MIXTURE_VULKAN_TEST_SHADERS"))
			GTEST_SKIP() << "See Tests/GRAPHICS.md";
		ASSERT_TRUE(glfwInit());

		struct Cleanup
		{
			~Cleanup()
			{
				glfwTerminate();
			}
		} cleanup;

		glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
		glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
		std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(glfwCreateWindow(64, 64, "Shadow", nullptr, nullptr), glfwDestroyWindow);
		ASSERT_TRUE(window);
		ApplicationDescription app{};
		app.Width = app.Height = 64;
		Vulkan::Context context(app, window.get());
		std::ifstream file("Tests/Fixtures/Playable/triangle.glb", std::ios::binary);
		std::vector<char> data(std::istreambuf_iterator<char>{file}, {});
		auto mesh = ImportGlb(std::as_bytes(std::span(data)), {71, AssetType::Mesh, "triangle.glb"});
		ASSERT_TRUE(mesh);
		constexpr uint32_t width = 1280, height = 720;
#if defined(OPAL_PLATFORM_DARWIN)
		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		Metal::Context metal(app, nullptr);
		Metal::ShadowMask reference(metal.GetMetalDevice(), **mesh, width, height);
#endif
		DirectionalShadow shadow(context);
		for (float offset : {0.f, .65f, 0.f})
		{
			auto pixels = shadow.Render(**mesh, width, height, offset);
			ASSERT_EQ(pixels.size(), width * height);
			EXPECT_EQ(pixels[width * height / 2 + width / 2], offset == 0 ? 255 : 0);
			EXPECT_EQ(pixels.front(), 0);
#if defined(OPAL_PLATFORM_DARWIN)
			EXPECT_EQ(pixels, reference.Render(offset, false).Pixels);
#endif
		}
		EXPECT_THROW(shadow.Render(**mesh, 0, height, 0), std::invalid_argument);
	}
} // namespace Mixture::Tests
