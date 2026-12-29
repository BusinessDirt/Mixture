#pragma once

#include "Mixture/Render/Graph/RenderGraph.hpp"
#include <gtest/gtest.h>
#include <span>

namespace Mixture::Tests
{
    /** Exercise real transfer, compute and graphics command buffers without a drawable. */
    inline void ComputeCopyChain(RHI::IGraphicsContext& context, const void* code, size_t size, const char* entry,
                                 QueueMapping queues)
    {
        auto& device = context.GetDevice();
        ShaderReflectionData reflection;
        constexpr auto stage = RHI::ShaderStage::Compute;
        reflection.EntryPoints[stage] = entry;
        reflection.StorageBuffers.push_back({"Data", ShaderReflectionData::ResourceType::StorageBuffer, 0, 0, 4, 1});
        auto shader = device.CreateShader(code, size, stage, {15, 1, stage}, reflection);
        ASSERT_TRUE(shader);
        auto pipeline = device.CreateComputePipeline(*shader);
        ASSERT_TRUE(pipeline && pipeline->IsValid());

        // Repeat with a same-state compute write → compute read/write boundary.
        for (uint32_t passes : {1u, 2u})
        {
            const uint32_t value = 42 - passes;
            auto source = device.CreateBuffer({4, RHI::BufferUsage::TransferSrc}, std::as_bytes(std::span(&value, 1)));
            auto result = device.CreateBuffer({4, RHI::BufferUsage::TransferDst});
            ASSERT_TRUE(source && result);
            RenderGraph graph(device);
            graph.Retain(source);
            graph.Retain(result);
            graph.Retain(pipeline);
            const auto input = graph.ImportResource("Input", source, RHI::ExternalState::HostReady());
            const auto storage = graph.CreateResource("Data", RHI::BufferDesc{4, RHI::BufferUsage::Storage});
            const auto output = graph.ImportResource("Readback", result, RHI::ExternalState::HostReady());

            auto copy = [&](const char* name, QueueKind queue, RGResourceHandle src, RGResourceHandle dst)
            {
                graph.AddPass<int>(name, [&](RenderGraphBuilder& builder, int&)
                {
                    builder.SetQueue(queue);
                    builder.Use(src, RGStage::Transfer, RGAccess::Read, RHI::ResourceState::CopySource);
                    builder.Use(dst, RGStage::Transfer, RGAccess::Write, RHI::ResourceState::CopyDest);
                    builder.SetSideEffect();
                }, [=](const RenderGraphRegistry& registry, const int&, RHI::ICommandList* list)
                {
                    auto& from = *registry.GetBuffer(src);
                    auto& to = *registry.GetBuffer(dst);
                    EXPECT_THROW(list->CopyBuffer(from, to, 8), std::invalid_argument);
                    list->CopyBuffer(from, to, 4);
                });
            };
            copy("CopyIn", QueueKind::Transfer, input, storage);
            for (uint32_t pass = 0; pass < passes; ++pass)
            {
                graph.AddPass<int>("Increment", [&](RenderGraphBuilder& builder, int&)
                {
                    builder.SetQueue(QueueKind::Compute);
                    builder.Use(storage, RGStage::Compute, RGAccess::ReadWrite, RHI::ResourceState::UnorderedAccess);
                }, [&](const RenderGraphRegistry& registry, const int&, RHI::ICommandList* list)
                {
                    list->BindComputePipeline(*pipeline);
                    EXPECT_THROW(list->Dispatch(1, 1, 1), std::logic_error);
                    list->SetStorageBuffer(0, *registry.GetBuffer(storage));
                    EXPECT_THROW(list->Dispatch(0, 1, 1), std::invalid_argument);
                    list->Dispatch(1, 1, 1);
                });
            }
            copy("GraphicsRead", QueueKind::Graphics, storage, output);
            graph.Compile(queues);
            const auto tokens = graph.ExecuteBatches(context);
            ASSERT_EQ(tokens.size(), passes + 2u);
            EXPECT_EQ(tokens[0].Queue, queues.Transfer);
            EXPECT_EQ(tokens[1].Queue, queues.Compute);
            EXPECT_EQ(tokens.back().Queue, queues.Graphics);
            device.WaitForIdle();
            uint32_t readback = 0;
            result->Readback(std::as_writable_bytes(std::span(&readback, 1)));
            EXPECT_EQ(readback, 42u);
        }

        // Frame-local layout transitions must not leak into cached plans.
        RHI::TextureDesc desc;
        desc.Usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::Sampled;
        const uint32_t pixel = 0xFF00FF00;
        auto color = device.CreateTexture(desc, std::as_bytes(std::span(&pixel, 1)));
        ASSERT_TRUE(color);
        RenderGraph textureGraph(device);
        for (int i = 0; i < 2; ++i)
        {
            textureGraph.Clear();
            const auto image = textureGraph.ImportResource("color", color, RHI::ExternalState::HostReady());
            textureGraph.AddPass<int>("clear", [&](RenderGraphBuilder& builder, int&)
            {
                builder.Write(image);
                builder.SetSideEffect();
            }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
            textureGraph.Compile(queues);
            ASSERT_EQ(textureGraph.ExecuteBatches(context).size(), 1u);
            ASSERT_TRUE(color->History()->Last);
            EXPECT_EQ(color->History()->Last->Layout, RHI::ResourceState::RenderTarget);
            EXPECT_EQ(textureGraph.GetPlan().Passes.front().Barriers.front().Before, RHI::ResourceState::Undefined);
        }

        // Reuse a real immutable upload across independent graphs without a host
        // wait. The second compute pass is a cache hit with a different owner.
        const uint32_t initial = 40;
        auto persistent = device.CreateBuffer({4, RHI::BufferUsage::Storage}, std::as_bytes(std::span(&initial, 1)));
        auto output = device.CreateBuffer({4, RHI::BufferUsage::TransferDst});
        ASSERT_TRUE(persistent && output);
        RenderGraph compute(device), copy(device);
        for (int i = 0; i < 2; ++i)
        {
            compute.Clear();
            compute.Retain(pipeline);
            const auto data = compute.ImportResource("persistent", persistent, RHI::ExternalState::HostReady());
            compute.AddPass<int>("increment", [&](RenderGraphBuilder& builder, int&)
            {
                builder.SetQueue(QueueKind::Compute);
                builder.Use(data, RGStage::Compute, RGAccess::ReadWrite, RHI::ResourceState::UnorderedAccess);
                builder.SetSideEffect();
            }, [&](const RenderGraphRegistry& registry, const int&, RHI::ICommandList* list)
            {
                list->BindComputePipeline(*pipeline);
                list->SetStorageBuffer(0, *registry.GetBuffer(data));
                list->Dispatch(1, 1, 1);
            });
            compute.Compile(queues);
            EXPECT_EQ(compute.ReusedPlan(), i == 1);
            ASSERT_EQ(compute.ExecuteBatches(context).size(), 1u);

            copy.Clear();
            const auto source = copy.ImportResource("persistent", persistent);
            const auto dest = copy.ImportResource("readback", output, RHI::ExternalState::HostReady());
            copy.AddPass<int>("read", [&](RenderGraphBuilder& builder, int&)
            {
                builder.SetQueue(QueueKind::Transfer);
                builder.Use(source, RGStage::Transfer, RGAccess::Read, RHI::ResourceState::CopySource);
                builder.Use(dest, RGStage::Transfer, RGAccess::Write, RHI::ResourceState::CopyDest);
                builder.SetSideEffect();
            }, [=](const RenderGraphRegistry& registry, const int&, RHI::ICommandList* list)
            {
                list->CopyBuffer(*registry.GetBuffer(source), *registry.GetBuffer(dest), 4);
            });
            copy.Compile(queues);
            ASSERT_EQ(copy.ExecuteBatches(context).size(), 1u);
        }
        device.WaitForIdle();
        uint32_t result = 0;
        output->Readback(std::as_writable_bytes(std::span(&result, 1)));
        EXPECT_EQ(result, 42u);
    }
}
