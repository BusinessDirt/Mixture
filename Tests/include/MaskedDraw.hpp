#pragma once

#include <gtest/gtest.h>
#include "Mixture/Render/RHI/ICommandList.hpp"
#include <array>
#include <span>

namespace Mixture::Tests
{
    using Pixel = std::array<uint8_t, 4>;

    /** Backend supplies shader modules, submission and synchronized RGBA8 readback. */
    template<typename Submit>
    void CheckMaskedDraw(RHI::IGraphicsDevice& device, const Ref<RHI::IShader>& vertex,
        const Ref<RHI::IShader>& fragment, Submit submit)
    {
        constexpr float positions[] = { -1, -1, 3, -1, -1, 3 };
        constexpr float colors[] = { 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1 };
        constexpr float black[] = { 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        auto stream = [&](const auto& data) {
            return device.CreateBuffer({ sizeof(data), RHI::BufferUsage::Vertex }, std::as_bytes(std::span(data)));
        };
        auto xy = stream(positions), green = stream(colors), mask = stream(black);
        ASSERT_TRUE(xy && green && mask);
        RHI::TextureDesc color;
        color.Width = color.Height = 4;
        color.Usage = RHI::TextureUsage::ColorAttachment;
        color.Usage |= RHI::TextureUsage::TransferSource;
        auto target = device.CreateTexture(color, {});
        color.Usage = RHI::TextureUsage::ColorAttachment;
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
        desc.DepthAttachmentFormat = RHI::Format::D32_FLOAT_S8_UINT;
        const auto count = device.ChooseSamples(4, desc.ColorAttachmentFormats, desc.DepthAttachmentFormat);
        ASSERT_GT(count, 1u);
        for (auto samples : { 1u, count })
        {
            desc.Samples = color.Samples = samples;
            auto output = samples == 1 ? target : device.CreateTexture(color, {});
            auto depth = color;
            depth.PixelFormat = desc.DepthAttachmentFormat;
            depth.Usage = RHI::TextureUsage::DepthStencilAttachment;
            auto stencil = device.CreateTexture(depth, {});
            ASSERT_TRUE(output && stencil);
            desc.DepthStencil.replaceOnPass = true;
            desc.DepthStencil.stencilCompareOp = RHI::CompareOp::Always;
            auto write = device.CreatePipeline(desc);
            desc.DepthStencil.replaceOnPass = false;
            desc.DepthStencil.stencilCompareOp = RHI::CompareOp::Equal;
            auto test = device.CreatePipeline(desc);
            ASSERT_TRUE(write && test);
            RHI::RenderingInfo pass;
            auto& attachment = pass.ColorAttachments.emplace_back();
            attachment.Image = output.get();
            if (samples > 1) attachment.Resolve = target.get();
            RHI::RenderingAttachment ds;
            ds.Image = stencil.get();
            pass.DepthAttachment = &ds;
            pass.RenderAreaWidth = pass.RenderAreaHeight = 4;
            std::array<Pixel, 16> pixels{};
            submit(pass, *target, pixels, [&](RHI::ICommandList& commands)
            {
                commands.BeginRendering(pass);
                commands.SetViewport(0, 0, 4, 4);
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
            });
            for (size_t i = 0; i < pixels.size(); ++i)
                EXPECT_EQ(pixels[i], (i % 4 < 2 ? Pixel{ 0, 255, 0, 255 } : Pixel{ 0, 0, 0, 255 }));
        }
    }
}
