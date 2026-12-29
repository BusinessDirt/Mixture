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
            const auto input = graph.ImportResource("Input", source.get());
            const auto storage = graph.CreateResource("Data", RHI::BufferDesc{4, RHI::BufferUsage::Storage});
            const auto output = graph.ImportResource("Readback", result.get());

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
    }
}
