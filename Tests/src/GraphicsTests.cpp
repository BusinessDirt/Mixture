#include <gtest/gtest.h>
#include "Mixture/Core/Base.hpp"

#if defined(OPAL_PLATFORM_DARWIN)
#include "Platform/Metal/Command/CommandList.hpp"
#include "Platform/Metal/Device.hpp"
#include "Platform/Metal/Resources/Texture.hpp"
#include "Mixture/Render/RHI/IPipeline.hpp"

#include <array>
#include <span>

namespace Mixture::Tests
{
    namespace
    {
        // A full-screen triangle. Offset the index and vertex starts to exercise both.
        constexpr std::string_view Source = R"(
            #include <metal_stdlib>
            using namespace metal;
            vertex float4 fullscreen(uint i [[vertex_id]]) {
                float2 p[] = { {-1,-1}, {3,-1}, {-1,3} };
                return float4(p[i - 1], 0.5, 1);
            }
            fragment float4 copyPixel(texture2d<float, access::read> src [[texture(0)]]) {
                return src.read(uint2(1,1));
            }
        )";

        class MetalGraphicsTests : public testing::Test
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
                reflection.Textures.push_back({ "src", ShaderReflectionData::ResourceType::SampledImage, 0, 0, 0, 1 });
                auto shader = [&](RHI::ShaderStage stage) {
                    return device->CreateShader(Source.data(), Source.size(), stage, { 1, 1, stage }, reflection);
                };
                vertex = shader(RHI::ShaderStage::Vertex);
                fragment = shader(RHI::ShaderStage::Fragment);
                ASSERT_TRUE(vertex && fragment);
            }
        };
    }

    TEST_F(MetalGraphicsTests, ClearThenSampleWithIndexedDepthTest)
    {
        RHI::TextureDesc color;
        color.Width = color.Height = 4;
        color.Usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::Sampled;
        auto source = device->CreateTexture(color, {});
        auto target = device->CreateTexture(color, {});
        auto depthDesc = color;
        depthDesc.PixelFormat = RHI::Format::D32_FLOAT;
        depthDesc.Usage = RHI::TextureUsage::DepthStencilAttachment;
        auto depth = device->CreateTexture(depthDesc, {});
        ASSERT_TRUE(source && target && depth);

        RHI::PipelineDesc desc;
        desc.VertexShader = vertex.get();
        desc.FragmentShader = fragment.get();
        desc.ColorAttachmentFormats = { color.PixelFormat };
        desc.DepthAttachmentFormat = depthDesc.PixelFormat;
        desc.Rasterizer.cullMode = RHI::CullMode::None;
        auto pipeline = device->CreatePipeline(desc);
        ASSERT_TRUE(pipeline && pipeline->IsValid());

        constexpr uint32_t indices[] = { 0, 0, 1, 2 };
        RHI::BufferDesc buffer;
        buffer.Size = sizeof(indices);
        buffer.Usage = RHI::BufferUsage::Index;
        auto index = device->CreateBuffer(buffer, std::as_bytes(std::span(indices)));
        ASSERT_TRUE(index);

        Metal::CommandList commands(device->GetCommandQueue());
        commands.Begin();
        RHI::RenderingInfo pass;
        auto& attachment = pass.ColorAttachments.emplace_back();
        attachment.Image = source.get();
        attachment.ClearColor[1] = 1;
        commands.BeginRendering(pass);
        commands.EndRendering();

        attachment.Image = target.get();
        attachment.ClearColor[1] = 0;
        RHI::RenderingAttachment depthAttachment;
        depthAttachment.Image = depth.get();
        pass.DepthAttachment = &depthAttachment;
        commands.BeginRendering(pass);
        commands.BindPipeline(pipeline.get());
        commands.SetTexture(0, source.get());
        commands.BindIndexBuffer(index.get());
        commands.DrawIndexed(3, 1, 1, 1, 0);
        commands.EndRendering();
        commands.End();
        auto* submission = commands.GetCommandBuffer();
        ASSERT_NE(submission, nullptr);
        submission->waitUntilCompleted();
        ASSERT_EQ(submission->status(), MTL::CommandBufferStatusCompleted);

        std::array<uint8_t, 4> pixel{};
        auto* output = static_cast<Metal::Texture*>(target.get())->GetHandle();
        output->getBytes(pixel.data(), pixel.size(), MTL::Region(1, 1, 1, 1), 0);
        EXPECT_EQ(pixel, (std::array<uint8_t, 4>{ 0, 255, 0, 255 }));
    }
}
#endif
