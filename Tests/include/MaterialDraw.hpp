#pragma once

#include "MaskedDraw.hpp"
#include "Mixture/Render/RHI/DeviceCapabilities.hpp"
#include "Mixture/Assets/RuntimeAssets.hpp"
#include "Mixture/Core/Threading/TaskSystem.hpp"
#include "Mixture/Render/RHI/IGraphicsContext.hpp"
#include "Mixture/Render/SceneRenderer.hpp"
#include <fstream>
#include <iterator>
#include "Mixture/Assets/Shaders/ShaderCompiler.hpp"
#include "Mixture/Render/RHI/MaterialTable.hpp"

namespace Mixture::Tests
{
	/** The same draw uses the second declared image before and after replacing the page. */
	template <typename Submit>
	void CheckMaterialDraw(RHI::IGraphicsContext& context, Submit submit, bool extraSet = false)
	{
		auto& device = context.GetDevice();
		const auto api = context.GetAPI();
		if (api == RHI::GraphicsAPI::Vulkan)
		{
			const auto caps = RHI::GetCapabilities(device);
			EXPECT_FALSE(caps.Adapter.empty());
			EXPECT_TRUE(caps.GraphicsFamily);
			EXPECT_TRUE(caps.AllocatedBytes);
			EXPECT_TRUE(caps.MaxTexture2D);
			EXPECT_TRUE(caps.SampledImagesPerStage);
			EXPECT_EQ(caps.MaterialIndexing, device.SupportsMaterialIndexing());
			EXPECT_FALSE(caps.RayShadows);
			::testing::Test::RecordProperty("Adapter", caps.Adapter);
			::testing::Test::RecordProperty("DriverVersion", std::to_string(caps.DriverVersion.value_or(0)));
		}
		TaskSystem::Init(2);

		struct Stop
		{
			~Stop()
			{
				TaskSystem::Shutdown();
			}
		} stop;

		std::ifstream file("Assets/Shader/Default.slang");
		ASSERT_TRUE(file.is_open());
		const std::string source(std::istreambuf_iterator<char>{file}, {});
		std::ifstream fixture("Tests/Fixtures/Playable/triangle.glb", std::ios::binary);
		ASSERT_TRUE(fixture);
		RuntimeAssetSerializer serializer;
		auto mesh = std::dynamic_pointer_cast<MeshAsset>(serializer.Load(
			Vector<char>(std::istreambuf_iterator<char>(fixture), {}), {71, AssetType::Mesh, "triangle.glb"}));
		ASSERT_TRUE(mesh);
		const auto vertices = std::as_bytes(mesh->VertexData());
		const auto indices = std::as_bytes(mesh->IndexData());
		auto geometry = device.CreateBuffer({vertices.size(), RHI::BufferUsage::Vertex}, vertices);
		auto indexBuffer = device.CreateBuffer({indices.size(), RHI::BufferUsage::Index}, indices);
		ASSERT_TRUE(indexBuffer);
		// Scale the original triangle to cover all 16 scissor-test samples.
		glm::mat4 model(1.f);
		model[0][0] = model[1][1] = 4.f;
		CameraData camera;
		camera.ViewProjection = glm::mat4(1.0f);
		camera.Position = glm::vec4(0, 0, 5, 1);
		const SceneLightingData lights{};
		auto makeUniform = [&](const auto& value)
		{
			return device.CreateBuffer({sizeof(value), RHI::BufferUsage::Uniform}, std::as_bytes(std::span(&value, 1)));
		};
		auto cameraBuffer = makeUniform(camera), lightBuffer = makeUniform(lights);
		ASSERT_TRUE(geometry && cameraBuffer && lightBuffer);
		::testing::Test::RecordProperty("MaterialIndexing", device.SupportsMaterialIndexing() ? "tested" : "unavailable");
		// A generic pipeline may stage a combined image at set 3 before switching
		// to a material pipeline with a different descriptor layout at that set.
		auto generic = ShaderCompiler::CompileDetailed(
			"[[vk::binding(0, 3)]] Texture2D<float4> legacyTexture;\n" + source, api);
		ASSERT_TRUE(generic.Succeeded()) << generic.Diagnostics;
		// The next pipeline drops one whole set and one binding within a shared set.
		if (api == RHI::GraphicsAPI::Vulkan)
		{
			generic.Reflection.UniformBuffers.push_back(
				{"ExtraBinding", ShaderReflectionData::ResourceType::UniformBuffer, 0, 1, sizeof(CameraData), 1});
			if (extraSet)
				generic.Reflection.UniformBuffers.push_back(
					{"ExtraSet", ShaderReflectionData::ResourceType::UniformBuffer, 4, 0, sizeof(CameraData), 1});
		}
		auto stageShader = [&](RHI::ShaderStage stage)
		{
			return device.CreateShader(generic.Bytecode.data(), generic.Bytecode.size(), stage,
									   {4, 1, stage}, generic.Reflection);
		};
		auto genericVertex = stageShader(RHI::ShaderStage::Vertex);
		auto genericFragment = stageShader(RHI::ShaderStage::Fragment);
		ASSERT_TRUE(genericVertex && genericFragment);
		for (bool indexed : {false, true})
		{
			SCOPED_TRACE(indexed ? "Indexed" : "Conventional");
			if (indexed && !device.SupportsMaterialIndexing())
				continue;
			const auto mode = indexed ? RHI::MaterialMode::Indexed : RHI::MaterialMode::Conventional;
			const auto result = ShaderCompiler::CompileDetailed(std::string(indexed ? "#define MX_MATERIAL_MODE 2\n" : "#define MX_MATERIAL_MODE 1\n") + source, api);
			ASSERT_TRUE(result.Succeeded()) << result.Diagnostics;
			ASSERT_EQ(result.Reflection.Material.Mode, mode);
			auto incompatible = result.Reflection;
			incompatible.Samplers.clear();
			EXPECT_FALSE(incompatible.ValidMaterialLayout());
			auto shader = [&](RHI::ShaderStage stage)
			{
				return device.CreateShader(result.Bytecode.data(), result.Bytecode.size(), stage,
										   {3, 1, stage, mode}, result.Reflection);
			};
			auto vertex = shader(RHI::ShaderStage::Vertex);
			auto fragment = shader(RHI::ShaderStage::Fragment);
			ASSERT_TRUE(vertex && fragment);
			RHI::PipelineDesc desc;
			desc.VertexShader = vertex.get();
			desc.FragmentShader = fragment.get();
			desc.Rasterizer.cullMode = RHI::CullMode::None;
			desc.ColorAttachmentFormats = {RHI::Format::R8G8B8A8_UNORM};
			desc.DepthStencil.depthTest = desc.DepthStencil.depthWrite = false;
			auto pipeline = device.CreatePipeline(desc);
			ASSERT_TRUE(pipeline);
			desc.VertexShader = genericVertex.get();
			desc.FragmentShader = genericFragment.get();
			auto legacy = device.CreatePipeline(desc);
			ASSERT_TRUE(legacy);
			RHI::TextureDesc color;
			color.Width = color.Height = 4;
			color.Usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::TransferSource;
			auto target = device.CreateTexture(color, {});
			const Pixel red{255, 0, 0, 255};
			const Pixel green{0, 255, 0, 255};
			auto a = device.CreateTexture({}, std::as_bytes(std::span(red)));
			auto b = device.CreateTexture({}, std::as_bytes(std::span(green)));
			ASSERT_TRUE(target && a && b);
			RHI::MaterialTable table(2);
			auto first = table.Publish({a, b}, 1);
			const auto original = table.Pin(first);
			RHI::MaterialSnapshot replacement;
			MaterialData surface;
			surface.MapIndex = original.Index();
			auto uniform = makeUniform(surface);
			surface.MapIndex = 0;
			auto firstUniform = makeUniform(surface);
			ASSERT_TRUE(uniform && firstUniform);
			RHI::RenderingInfo pass;
			pass.ColorAttachments.emplace_back().Image = target.get();
			pass.RenderAreaWidth = pass.RenderAreaHeight = 4;
			std::array<Pixel, 16> pixels{};
			submit(pass, *target, pixels, [&](RHI::ICommandList& list)
				   {
                list.BeginRendering(pass);
                list.SetViewport(0, 0, 4, 4);
                list.BindPipeline(legacy.get());
                list.SetTexture(0, a.get(), 3);
#if !defined(OPAL_DIST)
                const auto beforeUI = list.Stats().GetStats().NativeStateCalls;
#endif
                list.InvalidateGraphicsState();
                EXPECT_THROW(list.Draw(3, 1, 0, 0), std::logic_error);
                list.SetViewport(0, 0, 4, 4);
                list.BindPipeline(legacy.get());
                list.SetTexture(0, a.get(), 3);
#if !defined(OPAL_DIST)
                EXPECT_EQ(list.Stats().GetStats().NativeStateCalls, 2 * beforeUI);
#endif
                if (api == RHI::GraphicsAPI::Vulkan)
                {
                    if (extraSet)
                        list.SetUniformBuffer(0, cameraBuffer.get(), 4);
                    list.SetUniformBuffer(1, cameraBuffer.get(), 0);
                    // This valid prebound light buffer must survive the layout change.
                    list.SetUniformBuffer(0, lightBuffer.get(), 2);
                }
                list.BindPipeline(pipeline.get());
                list.BindVertexBuffer(geometry.get(), 0);
                list.SetUniformBuffer(0, cameraBuffer.get(), 0);
                if (api != RHI::GraphicsAPI::Vulkan)
                    list.SetUniformBuffer(0, lightBuffer.get(), 2);
                list.SetUniformBuffer(0, uniform.get(), 1);
                list.BindIndexBuffer(indexBuffer.get());
                list.PushConstants(pipeline.get(), RHI::ShaderStage::Vertex, &model, sizeof(model));
                list.SetScissor(0, 0, 1, 4);
                list.BindMaterial(original);
#if !defined(OPAL_DIST)
                const auto previous = list.Stats().GetStats().NativeStateCalls;
                list.BindPipeline(pipeline.get());
                list.SetViewport(0, 0, 4, 4);
                list.SetScissor(0, 0, 1, 4);
                list.BindVertexBuffer(geometry.get(), 0);
                list.SetUniformBuffer(0, cameraBuffer.get(), 0);
                list.BindMaterial(original);
                EXPECT_EQ(list.Stats().GetStats().NativeStateCalls, previous);
#endif
                ASSERT_THROW(list.SetTexture(0, a.get(), 3), std::invalid_argument);
                ASSERT_THROW(list.SetUniformBuffer(1, uniform.get(), 3), std::invalid_argument);
                list.DrawIndexed(3, 1, 0, 0, 0);
                list.SetScissor(1, 0, 1, 4);
                list.SetUniformBuffer(0, firstUniform.get(), 1);
                list.BindMaterial(original.Select(0));
                list.DrawIndexed(3, 1, 0, 0, 0);
                replacement = table.Pin(table.Replace(first, {b, a}, 1));
                list.SetUniformBuffer(0, uniform.get(), 1);
                list.SetScissor(2, 0, 2, 4);
#if !defined(OPAL_DIST)
                const auto beforeReplacement = list.Stats().GetStats().NativeStateCalls;
#endif
                list.BindMaterial(replacement);
#if !defined(OPAL_DIST)
                EXPECT_GT(list.Stats().GetStats().NativeStateCalls, beforeReplacement);
#endif
                list.DrawIndexed(3, 1, 0, 0, 0); });
			for (size_t i = 0; i < pixels.size(); ++i)
				EXPECT_EQ(pixels[i], (i % 4 == 0 ? Pixel{0, 20, 0, 255} : Pixel{20, 0, 0, 255}));

			// Independent rendering scopes share pipelines and descriptors' inputs.
			// Read back worker output after returning to the primary list.
			RenderGraph graph(device);
			graph.SetParallelRecording(true);
			// This harness borrows a primary list and owns already uploaded buffers.
			const auto vertexInput = graph.ImportResource("Vertices", geometry.get());
			const auto indexInput = graph.ImportResource("Indices", indexBuffer.get());
			auto output = graph.ImportResource("Output", target.get());
			auto scratch = graph.CreateResource("Scratch", color);
			for (auto attachment : {output, scratch})
			{
				graph.AddPass<int>("Material", [attachment, &a, &b, vertexInput, indexInput](RenderGraphBuilder& builder, int&)
								   {
                    builder.AllowParallelRecording();
                    builder.SetSideEffect();
                    builder.Write(attachment);
                    builder.Use(vertexInput, RGStage::VertexInput, RGAccess::Read, RHI::ResourceState::VertexAndConstantBuffer);
                    builder.Use(indexInput, RGStage::VertexInput, RGAccess::Read, RHI::ResourceState::IndexBuffer);
                    builder.ReadSampled(*a);
                    builder.ReadSampled(*b); }, [&](const RenderGraphRegistry&, const int&, RHI::ICommandList* list)
								   {
                    list->BindPipeline(pipeline.get());
                    list->BindVertexBuffer(geometry.get());
                    list->SetUniformBuffer(0, cameraBuffer.get(), 0);
                    list->SetUniformBuffer(0, lightBuffer.get(), 2);
                    list->SetUniformBuffer(0, uniform.get(), 1);
                    list->BindIndexBuffer(indexBuffer.get());
                    list->PushConstants(pipeline.get(), RHI::ShaderStage::Vertex, &model, sizeof(model));
                    list->BindMaterial(original);
                    list->DrawIndexed(3, 1, 0, 0, 0); });
			}
			graph.Compile();
			for (unsigned frame = 0; frame < 3; ++frame)
			{
				submit(pass, *target, pixels, [&](RHI::ICommandList& list)
					   {
						   graph.Execute(&list, &context);
#if !defined(OPAL_DIST)
						   EXPECT_EQ(list.Stats().GetStats().ParallelPassCount, 2u);
#endif
					   },
					   true);
				for (const auto& pixel : pixels)
					EXPECT_EQ(pixel, (Pixel{0, 20, 0, 255}));
			}
		}
	}
} // namespace Mixture::Tests
