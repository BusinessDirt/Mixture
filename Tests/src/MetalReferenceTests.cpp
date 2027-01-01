#include "Opal/PlatformDetection.hpp"
#if defined(OPAL_PLATFORM_DARWIN)
#include "Mixture/Core/Application.hpp"
#include "Mixture/Assets/GltfImporter.hpp"
#include "Mixture/Render/RHI/DeviceCapabilities.hpp"
#include "Mixture/Render/RenderStats.hpp"
#include "Platform/Metal/Context.hpp"
#include "Platform/Metal/Command/CommandList.hpp"
#include "Platform/Metal/Device.hpp"
#include "Platform/Metal/ShadowMask.hpp"
#include "Platform/Metal/Resources/Texture.hpp"
#include <gtest/gtest.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

namespace Mixture::Tests
{
	TEST(MetalReferenceTests, DirectionalShadowFallbackAndMotion)
	{
		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		auto probe = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
		if (!probe)
			GTEST_SKIP() << "Metal unavailable";
		Metal::Context context(ApplicationDescription{}, nullptr);
		auto& device = context.GetMetalDevice();
		std::ifstream file("Tests/Fixtures/Playable/triangle.glb", std::ios::binary);
		std::vector<char> data(std::istreambuf_iterator<char>{file}, {});
		auto mesh = ImportGlb(std::as_bytes(std::span(data)), {71, AssetType::Mesh, "triangle.glb"});
		ASSERT_TRUE(mesh);
		constexpr uint32_t width = 1280, height = 720;
		Metal::ShadowMask mask(device, **mesh, width, height);
		auto raster = mask.Render(0, false);
		EXPECT_FALSE(raster.Traced);
		EXPECT_EQ(raster.Pixels[width * height / 2 + width / 2], 255);
		EXPECT_EQ(raster.Pixels[0], 0);
		auto ray = mask.Render(0, true);
		EXPECT_EQ(ray.Traced, probe->supportsRaytracing());
		EXPECT_EQ(ray.Pixels, raster.Pixels);
		auto moved = mask.Render(.65f, true);
		EXPECT_EQ(moved.Pixels[width * height / 2 + width / 2], 0);
		EXPECT_EQ(moved.Pixels, mask.Render(.65f, false).Pixels);
		EXPECT_NE(moved.Pixels, raster.Pixels);
		if (!ray.Traced)
			return;
		for (bool trace : {false, true})
		{
			std::vector<double> samples;
			for (int i = 0; i < 24; ++i)
			{
				auto frame = mask.Render(i % 2 ? .25f : 0.f, trace);
				if (i >= 4)
					samples.push_back(frame.GpuMs);
			}
			std::ranges::sort(samples);
			RecordProperty(trace ? "RayGpuMedianMs" : "RasterGpuMedianMs", std::to_string(samples[samples.size() / 2]));
		}
		RecordProperty("RasterBytes", std::to_string(raster.Bytes));
		RecordProperty("RayBytes", std::to_string(ray.Bytes));
	}

	TEST(MetalReferenceTests, PlayableUVAndDepth)
	{
		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		auto probe = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
		if (!probe)
			GTEST_SKIP() << "Metal unavailable";
		Metal::Context context(ApplicationDescription{}, nullptr);
		auto& device = context.GetMetalDevice();
		auto caps = RHI::GetCapabilities(device);
		EXPECT_FALSE(caps.RayShadows);
		ASSERT_TRUE(caps.MaxBufferBytes);
		ASSERT_TRUE(caps.AllocatedBytes);
		RecordProperty("Adapter", caps.Adapter);
		std::ifstream file("Tests/Fixtures/Playable/triangle.glb", std::ios::binary);
		std::vector<char> data(std::istreambuf_iterator<char>{file}, {});
		auto mesh = ImportGlb(std::as_bytes(std::span(data)), {71, AssetType::Mesh, "triangle.glb"});
		ASSERT_TRUE(mesh);
		auto vertices = std::as_bytes((*mesh)->VertexData());
		auto indices = std::as_bytes((*mesh)->IndexData());
		auto vb = device.CreateBuffer({vertices.size(), RHI::BufferUsage::Vertex}, vertices);
		auto ib = device.CreateBuffer({indices.size(), RHI::BufferUsage::Index}, indices);
		ASSERT_TRUE(vb && ib);
		constexpr std::string_view source = R"(
#include <metal_stdlib>
using namespace metal;
struct In { float3 p [[attribute(0)]]; float3 n [[attribute(1)]]; float2 uv [[attribute(2)]]; };
struct Out { float4 p [[position]]; float2 uv; float receiver; };
vertex Out project(In v [[stage_in]]) {
    bool plane=v.p.z>0.5;
    float2 xy=plane?v.p.xy:v.p.xy*float2(0.45,0.8);
    return {float4(xy,plane?0.75:0.25,1),v.uv,plane?1.f:0.f};
}
fragment float4 shade(Out v [[stage_in]]) {
    return v.receiver>0.5 ? float4(0.125,0.125,0.125,1) : float4(v.uv,0.75,1);
}
)";
		ShaderReflectionData reflection;
		reflection.EntryPoints[RHI::ShaderStage::Vertex] = "project";
		reflection.EntryPoints[RHI::ShaderStage::Fragment] = "shade";
		reflection.InputAttributes = {{"p", 0, RHI::Format::R32G32B32_FLOAT, 12, 0}, {"n", 1, RHI::Format::R32G32B32_FLOAT, 12, 12}, {"uv", 2, RHI::Format::R32G32_FLOAT, 8, 24}};
		auto shader = [&](RHI::ShaderStage stage)
		{ return device.CreateShader(source.data(), source.size(), stage, {71, 1, stage}, reflection); };
		auto vs = shader(RHI::ShaderStage::Vertex), fs = shader(RHI::ShaderStage::Fragment);
		ASSERT_TRUE(vs && fs);
		RHI::PipelineDesc desc;
		desc.VertexShader = vs.get();
		desc.FragmentShader = fs.get();
		desc.Rasterizer.cullMode = RHI::CullMode::None;
		desc.ColorAttachmentFormats = {RHI::Format::R8G8B8A8_UNORM};
		desc.DepthAttachmentFormat = RHI::Format::D32_FLOAT;
		auto pipeline = device.CreatePipeline(desc);
		ASSERT_TRUE(pipeline);
		constexpr uint32_t width = 1280, height = 720;
		RHI::TextureDesc target;
		target.Width = width;
		target.Height = height;
		target.Usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::TransferSource;
		auto color = device.CreateTexture(target, {});
		target.PixelFormat = desc.DepthAttachmentFormat;
		target.Usage = RHI::TextureUsage::DepthStencilAttachment;
		auto depth = device.CreateTexture(target, {});
		ASSERT_TRUE(color && depth);
		RHI::RenderingInfo pass;
		pass.RenderAreaWidth = width;
		pass.RenderAreaHeight = height;
		pass.ColorAttachments.emplace_back().Image = color.get();
		RHI::RenderingAttachment z;
		z.Image = depth.get();
		pass.DepthAttachment = &z;
		std::array<MeshAsset::Vertex, 6> plane{};
		for (size_t i = 0; i < plane.size(); ++i)
			plane[i].Position = {(i == 1 || i == 4 || i == 5) ? 1.f : -1.f, (i == 2 || i == 3 || i == 5) ? 0.f : -1.f, 1.f};
		auto receiver = device.CreateBuffer({sizeof(plane), RHI::BufferUsage::Vertex}, std::as_bytes(std::span(plane)));
		ASSERT_TRUE(receiver);
		const auto* capture = std::getenv("MIXTURE_REFERENCE_DIR");
		const auto folder = capture ? std::filesystem::path(capture) : std::filesystem::path{};
		std::ofstream timings;
		if (capture)
		{
			timings.open(folder / "timings.csv", std::ios::noreplace);
			ASSERT_TRUE(timings);
			timings << "trial,frame,wall_ms,gpu_ms,allocated_bytes\n";
		}
		for (int trial = 0; trial < (capture ? 3 : 1); ++trial)
		{
			for (int i = 0; i < (capture ? 720 : 1); ++i)
			{
				auto batch = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
				const auto start = std::chrono::steady_clock::now();
				RenderStats stats;
				auto list = context.GetCommandBuffer();
				list->SetStats(stats);
				list->Begin();
				auto buffer = NS::RetainPtr(static_cast<Metal::CommandList&>(*list).GetCommandBuffer());
				list->BeginRendering(pass);
				list->SetViewport(0, 0, width, height);
				list->SetScissor(0, 0, width, height);
				list->BindPipeline(pipeline.get());
				list->BindVertexBuffer(vb.get());
				list->BindIndexBuffer(ib.get());
				list->DrawIndexed(3, 1, 0, 0, 0);
				list->BindVertexBuffer(receiver.get());
				list->Draw(6, 1, 0, 0);
				list->EndRendering();
				list->End();
				context.Submit(*list);
				device.WaitForIdle();
				const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
				if (capture && i >= 120)
					timings << trial << ',' << i << ',' << elapsed << ',' << (buffer->GPUEndTime() - buffer->GPUStartTime()) * 1000 << ',' << device.GetHandle()->currentAllocatedSize() << '\n';
			}
		}
		using Pixel = std::array<uint8_t, 4>;
		std::vector<Pixel> pixels(width * height);
		auto* texture = static_cast<Metal::Texture*>(color.get())->GetHandle();
		texture->getBytes(pixels.data(), width * 4, MTL::Region(0, 0, width, height), 0);
		const auto sample = [&](size_t x, size_t y)
		{ return pixels[y * width + x]; };
		EXPECT_EQ(sample(0, 0), (Pixel{0, 0, 0, 255}));
		EXPECT_NEAR(sample(0, 700)[0], 32, 1);
		EXPECT_NEAR(sample(640, 450)[2], 191, 1);
		EXPECT_LT(sample(580, 400)[0], sample(700, 400)[0]);
		// The fixture apex has V=1 and the base has V=0. Readback rows start at the top.
		EXPECT_NEAR(sample(640, 250)[1], 176, 1);
		EXPECT_NEAR(sample(640, 470)[1], 79, 1);
		if (capture)
		{
			std::ofstream image(folder / "reference.rgba", std::ios::binary | std::ios::noreplace);
			image.write(reinterpret_cast<const char*>(pixels.data()), pixels.size() * 4);
			ASSERT_TRUE(image);
		}
	}
} // namespace Mixture::Tests
#endif
