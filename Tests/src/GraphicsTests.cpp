#include <gtest/gtest.h>
#include "Mixture/Core/Base.hpp"

#if defined(OPAL_PLATFORM_DARWIN)
#include "Mixture/Core/Application.hpp"
#include "Platform/Metal/Context.hpp"
#include "Platform/Metal/Command/CommandList.hpp"
#include "Platform/Metal/Device.hpp"
#include "Platform/Metal/Resources/Texture.hpp"
#include "Mixture/Render/RHI/IPipeline.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <array>
#include <span>

namespace Mixture::Tests
{
    namespace
    {
        // A quad with corners at pixel centers. Offset the index and vertex starts to exercise both.
        constexpr std::string_view Source = R"(
            #include <metal_stdlib>
            using namespace metal;
            struct Out { float4 position [[position]]; float size [[point_size]]; };
            vertex Out fullscreen(uint i [[vertex_id]], constant float& z [[buffer(4)]]) {
                float2 p[] = { {-0.75,0.75}, {0.75,0.75}, {-0.75,-0.75}, {0.75,-0.75} };
                return {float4(p[i - 1], z, 1), 1.0};
            }
            fragment float4 copyPixel(texture2d<float, access::read> src [[texture(0)]], constant float& scale [[buffer(2)]]) {
                return src.read(uint2(1,1)) * scale;
            }
        )";

        struct DrawCase
        {
            RHI::PrimitiveTopology topology;
            uint32_t count;
            bool indexed;
        };

        class MetalGraphicsTests : public testing::TestWithParam<DrawCase>
        {
        protected:
            NS::SharedPtr<NS::AutoreleasePool> pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
            Ref<Metal::Device> device;
            ShaderReflectionData reflection;
            Ref<RHI::IShader> vertex, fragment;

            void SetUp() override
            {
                device = CreateRef<Metal::Device>();
                if (!device->GetHandle()) GTEST_SKIP() << "Metal device unavailable";
                ASSERT_NE(device->GetCommandQueue(), nullptr);
                reflection.EntryPoints[RHI::ShaderStage::Vertex] = "fullscreen";
                reflection.EntryPoints[RHI::ShaderStage::Fragment] = "copyPixel";
                reflection.PushConstants.push_back({ "depth", 0, 4, static_cast<uint32_t>(RHI::ShaderStage::Vertex), 4 });
                reflection.PushConstants.push_back({ "scale", 0, 4, static_cast<uint32_t>(RHI::ShaderStage::Fragment), 2 });
                auto shader = [&](RHI::ShaderStage stage) {
                    return device->CreateShader(Source.data(), Source.size(), stage, { 1, 1, stage }, reflection);
                };
                vertex = shader(RHI::ShaderStage::Vertex);
                reflection.Textures.push_back({ "src", ShaderReflectionData::ResourceType::SampledImage, 2, 4, 0, 1, 0 });
                fragment = shader(RHI::ShaderStage::Fragment);
                ASSERT_TRUE(vertex && fragment);
            }
        };
    }

    TEST(MetalFrameTests, OwnerSubmitsAndWaitsForBorrowedCommandBuffer)
    {
        auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
        auto device = CreateRef<Metal::Device>();
        if (!device->GetHandle()) GTEST_SKIP() << "Metal device unavailable";
        ASSERT_NE(device->GetCommandQueue(), nullptr);
        auto* submission = device->GetCommandQueue()->commandBuffer();
        ASSERT_NE(submission, nullptr);
        Metal::CommandList commands(*submission);
        commands.Begin();
        commands.End();
        EXPECT_EQ(submission->status(), MTL::CommandBufferStatusNotEnqueued);
        submission->commit();
        device->WaitForIdle();
        EXPECT_EQ(submission->status(), MTL::CommandBufferStatusCompleted);
    }

    TEST(MetalFrameTests, MissingDrawableDoesNotAdvanceTheFrame)
    {
        auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
        auto probe = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
        if (!probe) GTEST_SKIP() << "Metal device unavailable";
        Metal::Context context(ApplicationDescription{}, nullptr);
        for (int i = 0; i < 4; ++i)
        {
            EXPECT_EQ(context.BeginFrame(), nullptr);
            EXPECT_FALSE(context.GetCommandBuffer());
            context.EndFrame();
            EXPECT_EQ(context.GetCurrentFrameIndex(), 0u);
        }
    }

    TEST(MetalFrameTests, ReusesFrameSlotsAfterPresentationAndResize)
    {
        auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
        auto probe = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
        if (!probe || !glfwInit()) GTEST_SKIP() << "Windowed Metal unavailable";
        struct Terminate { ~Terminate() { glfwTerminate(); } } terminate;
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
            glfwCreateWindow(64, 64, "Frame test", nullptr, nullptr), glfwDestroyWindow);
        ASSERT_TRUE(window);
        Metal::Context context(ApplicationDescription{}, window.get());
        std::array<NS::SharedPtr<MTL::CommandBuffer>, 2> previous;
        for (unsigned i = 0; i < 12; ++i)
        {
            if (i % 3 == 0)
            {
                glfwSetWindowSize(window.get(), 64 + i, 64);
                glfwPollEvents();
                context.OnResize(64 + i, 64);
            }
            const auto slot = context.GetCurrentFrameIndex();
            ASSERT_EQ(slot, i % 2);
            auto* target = context.BeginFrame();
            ASSERT_NE(target, nullptr);
            if (previous[slot])
                EXPECT_EQ(previous[slot]->status(), MTL::CommandBufferStatusCompleted);
            auto commands = context.GetCommandBuffer();
            ASSERT_TRUE(commands);
            commands->Begin();
            previous[slot] = NS::RetainPtr(static_cast<Metal::CommandList*>(commands.get())->GetCommandBuffer());
            RHI::RenderingInfo pass;
            pass.ColorAttachments.emplace_back().Image = target;
            commands->BeginRendering(pass);
            commands->EndRendering();
            commands->End();
            context.EndFrame();
        }
    }

    TEST(MetalGraphicsTestsInvalid, InvalidDescriptorsFailBeforeEncoding)
    {
        auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
        auto device = CreateRef<Metal::Device>();
        if (!device->GetHandle()) GTEST_SKIP() << "Metal device unavailable";
        RHI::TextureDesc texture;
        texture.PixelFormat = RHI::Format::R32G32B32_FLOAT;
        EXPECT_FALSE(device->CreateTexture(texture, {}));
        texture.PixelFormat = RHI::Format::R8G8B8A8_UNORM;
        const std::array<std::byte, 3> truncated{};
        EXPECT_FALSE(device->CreateTexture(texture, truncated));
        texture.Usage = RHI::TextureUsage::DepthStencilAttachment;
        EXPECT_FALSE(device->CreateTexture(texture, {}));
        EXPECT_FALSE(device->CreateBuffer({}, {}));
        EXPECT_FALSE(device->CreatePipeline({}));
        const auto stage = RHI::ShaderStage::Vertex;
        EXPECT_FALSE(device->CreateShader(nullptr, 0, stage, { 1, 1, stage }, {}));
        EXPECT_FALSE(device->CreateShader(Source.data(), Source.size(), stage, {}, {}));
    }

    TEST(MetalGraphicsTestsAdvanced, SeparateStreamsStencilAndResolve)
    {
        auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
        auto device = CreateRef<Metal::Device>();
        if (!device->GetHandle()) GTEST_SKIP() << "Metal unavailable";
        constexpr std::string_view code = R"(
            #include <metal_stdlib>
            using namespace metal;
            struct In { float2 p [[attribute(0)]]; float4 c [[attribute(1)]]; };
            struct Out { float4 p [[position]]; float4 c; };
            vertex Out streams(In v [[stage_in]]) { return {float4(v.p, 0, 1), v.c}; }
            fragment float4 paint(Out v [[stage_in]]) { return v.c; }
        )";
        ShaderReflectionData reflection;
        reflection.EntryPoints[RHI::ShaderStage::Vertex] = "streams";
        reflection.EntryPoints[RHI::ShaderStage::Fragment] = "paint";
        reflection.InputAttributes = { { "position", 0, RHI::Format::R32G32_FLOAT, 8, 0 },
            { "color", 1, RHI::Format::R32G32B32A32_FLOAT, 16, 0 } };
        auto shader = [&](RHI::ShaderStage stage) {
            return device->CreateShader(code.data(), code.size(), stage, { 2, 1, stage }, reflection);
        };
        auto vertex = shader(RHI::ShaderStage::Vertex);
        auto fragment = shader(RHI::ShaderStage::Fragment);
        ASSERT_TRUE(vertex && fragment);
        constexpr float positions[] = { -1, -1, 3, -1, -1, 3 };
        constexpr float colors[] = { 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1 };
        constexpr float black[] = { 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        auto stream = [&](const auto& data) {
            return device->CreateBuffer({ sizeof(data), RHI::BufferUsage::Vertex }, std::as_bytes(std::span(data)));
        };
        auto xy = stream(positions), green = stream(colors), mask = stream(black);
        ASSERT_TRUE(xy && green && mask);
        RHI::TextureDesc color;
        color.Width = color.Height = 4;
        color.Usage = RHI::TextureUsage::ColorAttachment;
        auto target = device->CreateTexture(color, {});
        ASSERT_TRUE(target);
        RHI::PipelineDesc desc;
        desc.VertexShader = vertex.get();
        desc.FragmentShader = fragment.get();
        desc.VertexBindings = { 0, 1 };
        desc.Rasterizer.cullMode = RHI::CullMode::None;
        desc.ColorAttachmentFormats = { color.PixelFormat };
        desc.DepthStencil.depthTest = desc.DepthStencil.depthWrite = false;
        desc.DepthStencil.stencilTest = true;
        desc.DepthStencil.stencilReference = 1;
        desc.DepthAttachmentFormat = RHI::Format::D32_FLOAT;
        EXPECT_FALSE(device->CreatePipeline(desc));
        desc.DepthAttachmentFormat = RHI::Format::D32_FLOAT_S8_UINT;
        const auto count = device->ChooseSamples(4, desc.ColorAttachmentFormats, desc.DepthAttachmentFormat);
        ASSERT_GT(count, 1u);
        for (auto samples : { 1u, count })
        {
            desc.Samples = color.Samples = samples;
            auto output = samples == 1 ? target : device->CreateTexture(color, {});
            auto depth = color;
            depth.PixelFormat = desc.DepthAttachmentFormat;
            depth.Usage = RHI::TextureUsage::DepthStencilAttachment;
            auto stencil = device->CreateTexture(depth, {});
            ASSERT_TRUE(output && stencil);
            desc.DepthStencil.replaceOnPass = true;
            desc.DepthStencil.stencilCompareOp = RHI::CompareOp::Always;
            auto write = device->CreatePipeline(desc);
            desc.DepthStencil.replaceOnPass = false;
            desc.DepthStencil.stencilCompareOp = RHI::CompareOp::Equal;
            auto test = device->CreatePipeline(desc);
            ASSERT_TRUE(write && test);
            RHI::RenderingInfo pass;
            auto& attachment = pass.ColorAttachments.emplace_back();
            attachment.Image = output.get();
            if (samples > 1) attachment.Resolve = target.get();
            RHI::RenderingAttachment ds;
            ds.Image = stencil.get();
            pass.DepthAttachment = &ds;
            RenderStats stats;
            Metal::CommandList commands(device->GetCommandQueue());
            commands.SetStats(stats);
            commands.Begin();
            commands.BeginRendering(pass);
            commands.BindPipeline(write.get());
            commands.BindVertexBuffer(xy.get(), 0);
            commands.BindVertexBuffer(mask.get(), 1);
            commands.SetScissor(0, 0, 2, 4);
            commands.Draw(3, 1, 0, 0);
            commands.BindPipeline(test.get());
            commands.BindVertexBuffer(green.get(), 1);
            commands.SetScissor(0, 0, 4, 4);
            commands.Draw(3, 1, 0, 0);
            commands.EndRendering();
            commands.End();
            commands.GetCommandBuffer()->waitUntilCompleted();
            ASSERT_EQ(commands.GetCommandBuffer()->status(), MTL::CommandBufferStatusCompleted);
            using Pixel = std::array<uint8_t, 4>;
            std::array<Pixel, 16> pixels{};
            auto* texture = static_cast<Metal::Texture*>(target.get())->GetHandle();
            texture->getBytes(pixels.data(), 16, MTL::Region(0, 0, 4, 4), 0);
            for (size_t i = 0; i < pixels.size(); ++i)
                EXPECT_EQ(pixels[i], (i % 4 < 2 ? Pixel{ 0, 255, 0, 255 } : Pixel{ 0, 0, 0, 255 }));
        }
    }

    TEST_P(MetalGraphicsTests, SampleWithDepthTest)
    {
        RHI::TextureDesc color;
        color.Width = color.Height = 4;
        color.Usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::Sampled;
        // Use distinct rows for the upload cases to catch incorrect pitch.
        std::array<uint8_t, 4 * 4 * 4> texels{};
        texels[4 * 5 + 1] = texels[4 * 5 + 3] = 255;
        const bool upload = !GetParam().indexed;
        auto source = upload
            ? device->CreateTexture(color, std::as_bytes(std::span(texels)))
            : device->CreateTexture(color, {});
        auto target = device->CreateTexture(color, {});
        auto depthDesc = color;
        depthDesc.PixelFormat = RHI::Format::D32_FLOAT;
        depthDesc.Usage = RHI::TextureUsage::DepthStencilAttachment;
        auto depth = device->CreateTexture(depthDesc, {});
        ASSERT_TRUE(source && target && depth);

        RHI::PipelineDesc desc;
        desc.Topology = GetParam().topology;
        desc.VertexShader = vertex.get();
        desc.FragmentShader = fragment.get();
        desc.ColorAttachmentFormats = { color.PixelFormat };
        desc.DepthAttachmentFormat = depthDesc.PixelFormat;
        desc.Rasterizer.cullMode = RHI::CullMode::None;
        auto pipeline = device->CreatePipeline(desc);
        ASSERT_TRUE(pipeline && pipeline->IsValid());

        constexpr uint32_t indices[] = { 0, 0, 1, 2, 3 };
        RHI::BufferDesc buffer;
        buffer.Size = sizeof(indices);
        buffer.Usage = RHI::BufferUsage::Index;
        auto index = device->CreateBuffer(buffer, std::as_bytes(std::span(indices)));
        ASSERT_TRUE(index);

        RenderStats stats;
        Metal::CommandList commands(device->GetCommandQueue());
        commands.SetStats(stats);
        commands.Begin();
        RHI::RenderingInfo pass;
        auto& attachment = pass.ColorAttachments.emplace_back();
        attachment.Image = source.get();
        attachment.ClearColor[1] = 1;
        if (!upload)
        {
            commands.BeginRendering(pass);
            commands.EndRendering();
        }

        attachment.Image = target.get();
        attachment.ClearColor[1] = 0;
        RHI::RenderingAttachment depthAttachment;
        depthAttachment.Image = depth.get();
        pass.DepthAttachment = &depthAttachment;
        commands.BeginRendering(pass);
        commands.BindPipeline(pipeline.get());
        commands.SetTexture(4, source.get(), 2);
        constexpr float z = 0.5f, scale = 1.0f;
        commands.PushConstants(pipeline.get(), RHI::ShaderStage::Vertex, &z, sizeof(z));
        commands.PushConstants(pipeline.get(), RHI::ShaderStage::Fragment, &scale, sizeof(scale));
        if (GetParam().indexed)
        {
            commands.BindIndexBuffer(index.get());
            commands.DrawIndexed(GetParam().count, 1, 1, 1, 0);
        }
        else
            commands.Draw(GetParam().count, 1, 1, 0);
        commands.EndRendering();
        commands.End();
#if !defined(OPAL_DIST)
        EXPECT_EQ(stats.GetStats().DrawCalls, 1u);
        EXPECT_EQ(stats.GetStats().VertexCount, GetParam().count);
#endif
        auto* submission = commands.GetCommandBuffer();
        ASSERT_NE(submission, nullptr);
        submission->waitUntilCompleted();
        ASSERT_EQ(submission->status(), MTL::CommandBufferStatusCompleted);

        using Pixel = std::array<uint8_t, 4>;
        std::array<Pixel, 16> pixels{};
        auto* output = static_cast<Metal::Texture*>(target.get())->GetHandle();
        output->getBytes(pixels.data(), 4 * sizeof(Pixel), MTL::Region(0, 0, 4, 4), 0);
        const Pixel green{ 0, 255, 0, 255 };
        const Pixel black{ 0, 0, 0, 255 };
        EXPECT_EQ(pixels[0], green);
        EXPECT_EQ(pixels[1], GetParam().count >= 2 ? green : black);
        EXPECT_EQ(pixels[5], GetParam().count >= 3 ? green : black);
        EXPECT_EQ(pixels[10], GetParam().count == 4 ? green : black);
    }

    using Topology = RHI::PrimitiveTopology;
    INSTANTIATE_TEST_SUITE_P(Draw, MetalGraphicsTests, testing::Values(
        DrawCase{ Topology::PointList, 1, false }, DrawCase{ Topology::PointList, 1, true },
        DrawCase{ Topology::LineList, 2, false }, DrawCase{ Topology::LineList, 2, true },
        DrawCase{ Topology::TriangleList, 3, false }, DrawCase{ Topology::TriangleList, 3, true },
        DrawCase{ Topology::TriangleStrip, 4, false }, DrawCase{ Topology::TriangleStrip, 4, true }));
}
#endif
