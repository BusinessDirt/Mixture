#include "UploadFixtures.hpp"
#include "Platform/Vulkan/Resources/Buffer.hpp"
#include "TransientClear.hpp"
#include "Mixture/Core/FrameCoordinator.hpp"
#include "MaskedDraw.hpp"
#include "MaterialDraw.hpp"
#include "FrameRecovery.hpp"
#include "ComputeCopyChain.hpp"
#include "Mixture/Core/Application.hpp"
#include "Mixture/Util/FileStreamReader.hpp"
#include "Platform/Vulkan/Command/List.hpp"
#include "Platform/Vulkan/Context.hpp"
#include "Platform/Vulkan/Device.hpp"
#include "Platform/Vulkan/Queue.hpp"
#include "Platform/Vulkan/Resources/AllocationPolicy.hpp"
#include "Platform/Vulkan/Resources/Texture.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

namespace Mixture::Tests
{
    class VulkanGraphicsTests : public ::testing::Test
    {
    protected:
        // Inspect without polling, which would retire the slot and hide a missed release.
        static bool HasPendingSlot(const Vulkan::Device& device, RHI::QueueToken token)
        {
            std::lock_guard lock(device.m_QueueMutex);
            for (const auto& slot : device.m_Submissions)
                if (slot.Token.Queue == token.Queue && slot.Token.Value == token.Value)
                    return true;
            return false;
        }

        static void RejectUpload(Vulkan::Context& context)
        {
            // Hide the registered queues for one Submit call. The device itself
            // remains usable, so a later accidental replay would actually submit.
            auto& device = context.GetLogicalDevice();
            std::vector<vk::Queue> registered;
            device.m_Queues.swap(registered);
            EXPECT_THROW(context.SubmitPendingUploads(), std::invalid_argument);
            device.m_Queues.swap(registered);
        }

        void SetUp() override
        {
            directory = std::getenv("MIXTURE_VULKAN_TEST_SHADERS");
            if (!directory)
                GTEST_SKIP() << "Set MIXTURE_VULKAN_TEST_SHADERS per Tests/GRAPHICS.md";
            ASSERT_TRUE(glfwInit());
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
            window.reset(glfwCreateWindow(64, 64, "Vulkan hardware test", nullptr, nullptr));
            ASSERT_TRUE(window);
            app.Width = app.Height = 64;
        }

        void TearDown() override
        {
            if (directory)
            {
                window.reset();
                glfwTerminate();
            }
        }

        const char* directory = nullptr;
        std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window{nullptr, glfwDestroyWindow};
        ApplicationDescription app;
    };

    TEST_F(VulkanGraphicsTests, PlacedImagesRetireAsOneRegion)
    {
        Vulkan::Context context(app, window.get());
        RenderGraphResourceCache cache(context.GetDevice());
        RHI::TextureDesc desc;
        desc.Width = desc.Height = 4;
        desc.Usage = RHI::TextureUsage::ColorAttachment;
        cache.BeginRecording(0);
        auto first = cache.GetColorRegion(desc, 2);
        if (!first)
            GTEST_SKIP() << "Driver cannot place color images in shared memory";
        ASSERT_EQ(first->Images.size(), 2u);
        std::weak_ptr<void> backing = first->Storage;
        auto* original = first.get();
        Ref<RHI::ITexture> pin(first, first->Images.back().get());
        first.reset();
        cache.BeginRecording(1);
        auto otherSlot = cache.GetColorRegion(desc, 2);
        ASSERT_TRUE(otherSlot);
        EXPECT_NE(otherSlot.get(), original);
        cache.BeginRecording(0);
        auto anotherRecording = cache.GetColorRegion(desc, 2);
        ASSERT_TRUE(anotherRecording);
        EXPECT_NE(anotherRecording.get(), original);
        cache.Clear();
        EXPECT_FALSE(backing.expired());
        pin.reset();
        EXPECT_TRUE(backing.expired());

        cache.BeginRecording(1);
        auto recycled = cache.GetColorRegion(desc, 2);
        ASSERT_TRUE(recycled);
        recycled.reset();
        cache.BeginRecording(1);
        ASSERT_TRUE(cache.GetColorRegion(desc, 2));
        EXPECT_EQ(cache.FrameAllocations(), 0u);
        desc.Usage |= RHI::TextureUsage::Sampled;
        EXPECT_FALSE(cache.GetColorRegion(desc, 2));
        EXPECT_TRUE(cache.GetOrCreateTexture(desc));
    }

    TEST_F(VulkanGraphicsTests, WaitReleasesSubmissionWithoutPolling)
    {
        Vulkan::Context context(app, window.get());
        auto& device = static_cast<Vulkan::Device&>(context.GetDevice());
        const auto queue = context.GetGraphicsQueue().GetHandle();
        const auto first = device.Submit(queue, {});
        ASSERT_TRUE(HasPendingSlot(device, first));
        device.Wait(first);
        EXPECT_FALSE(HasPendingSlot(device, first));
        const auto next = device.Submit(queue, {});
        device.Wait(first);
        EXPECT_TRUE(HasPendingSlot(device, next));
        device.Wait(next);
        EXPECT_FALSE(HasPendingSlot(device, next));
    }

    TEST_F(VulkanGraphicsTests, GraphPresentationUsesOneInitialTransition)
    {
        Vulkan::Context context(app, window.get());
        RenderGraph graph(context.GetDevice());
        for (int i = 0; i < 4; ++i)
        {
            auto frame = context.Acquire();
            ASSERT_TRUE(frame);
            graph.Clear();
            const auto output = graph.ImportResource("SwapchainBackbuffer", *frame);
            graph.AddPass<int>("Clear", [output](RenderGraphBuilder& builder, int&)
            {
                builder.Write(output);
                builder.SetSideEffect();
            }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
            graph.Compile();
            ASSERT_EQ(graph.GetPlan().Passes.size(), 1u);
            EXPECT_TRUE(graph.GetPlan().Passes.front().Barriers.empty());
            auto commands = context.GetCommandBuffer();
            commands->Begin();
            graph.Execute(commands.get(), &context);
            commands->End();
            context.Submit(*commands);
            context.Present(std::move(*frame));
        }
    }

    TEST_F(VulkanGraphicsTests, RejectsNonPortableWorkgroups)
    {
        Vulkan::Context context(app, window.get());
        auto& device = context.GetDevice();
        constexpr auto stage = RHI::ShaderStage::Compute;
        ShaderReflectionData reflection;
        reflection.EntryPoints[stage] = "main";
        reflection.StorageBuffers.push_back({"Data", ShaderReflectionData::ResourceType::StorageBuffer, 0, 0, 4, 1});
        for (const auto* name : {"nonunit.spv", "specialized.spv"})
        {
            SCOPED_TRACE(name);
            FileStreamReader file(std::filesystem::path(directory) / name);
            const auto bytes = file.GetFileSize();
            ASSERT_TRUE(bytes && bytes <= 65536 && bytes % 4 == 0);
            Vector<uint32_t> words(bytes / 4);
            ASSERT_TRUE(file.ReadRaw(words.data(), bytes));
            auto shader = device.CreateShader(words.data(), bytes, stage, {17, 1, stage}, reflection);
            ASSERT_TRUE(shader);
            EXPECT_THROW(device.CreateComputePipeline(*shader), std::invalid_argument);
        }
    }

    TEST_F(VulkanGraphicsTests, RejectsPreinitializedBatchTextureBeforeRecording)
    {
        Vulkan::Context context(app, window.get());
        RenderGraph graph(context.GetDevice());
        RHI::TextureDesc desc;
        desc.InitialState = RHI::ResourceState::ShaderResource;
        const auto image = graph.CreateResource("Uninitialized", desc);
        bool recorded = false;
        graph.AddPass<int>("Clear", [&](RenderGraphBuilder& builder, int&)
        {
            builder.Write(image);
            builder.SetSideEffect();
        }, [&](const RenderGraphRegistry&, const int&, RHI::ICommandList*) { recorded = true; });
        graph.Compile(context.Queues());
        EXPECT_THROW(graph.ExecuteBatches(context), std::invalid_argument);
        EXPECT_FALSE(recorded);
    }

    TEST_F(VulkanGraphicsTests, RetryAcquire)
    {
        Vulkan::Context context(app, window.get());
        if (context.Queues().Transfer == context.Queues().Graphics)
            GTEST_SKIP() << "Separate transfer queue required for a native ownership transfer";
        auto& device = context.GetDevice();
        const uint32_t value = 73;
        auto input = device.CreateBuffer({4, RHI::BufferUsage::Storage}, std::as_bytes(std::span(&value, 1)));
        auto output = device.CreateBuffer({4, RHI::BufferUsage::TransferDst});
        ASSERT_TRUE(input && output);
        RenderGraph graph(device);
        const auto source = graph.ImportResource("upload", input, RHI::ExternalState::HostReady());
        const auto target = graph.ImportResource("result", output, RHI::ExternalState::HostReady());
        bool reject = true;
        graph.AddPass<int>("copy", [&](RenderGraphBuilder& builder, int&)
        {
            builder.SetQueue(QueueKind::Transfer);
            builder.Use(source, RGStage::Transfer, RGAccess::Read, RHI::ResourceState::CopySource);
            builder.Use(target, RGStage::Transfer, RGAccess::Write, RHI::ResourceState::CopyDest);
        }, [&](const RenderGraphRegistry& registry, const int&, RHI::ICommandList* list)
        {
            if (reject)
                throw std::runtime_error("reject after release");
            list->CopyBuffer(*registry.GetBuffer(source), *registry.GetBuffer(target), 4);
        });
        graph.Compile(context.Queues());
        EXPECT_THROW(graph.ExecuteFrame(context), std::runtime_error);
        ASSERT_TRUE(input->History()->Released);
        reject = false;
        graph.ExecuteFrame(context);
        EXPECT_FALSE(input->History()->Released);
        device.WaitForIdle();
        uint32_t result = 0;
        output->Readback(std::as_writable_bytes(std::span(&result, 1)));
        EXPECT_EQ(result, value);
    }

    TEST_F(VulkanGraphicsTests, RejectedUploadCannotReplay)
    {
        Vulkan::Context context(app, window.get());
        std::array<std::byte, 4> data{};
        auto texture = context.GetDevice().CreateTexture({}, data);
        ASSERT_TRUE(texture);
        RejectUpload(context);
        EXPECT_THROW(context.CanSubmitUploads(), std::runtime_error);
        EXPECT_THROW(context.FlushUploads(), std::runtime_error);
        EXPECT_FALSE(texture->History()->Last);
    }

    TEST_F(VulkanGraphicsTests, DrainRejectsActiveRecording)
    {
        Vulkan::Context context(app, window.get());
        AssetManager manager;
        manager.Init();
        manager.ConfigureUploads(context);
        const auto root = std::filesystem::temp_directory_path() / std::to_string(uint64_t(UUID()));
        std::filesystem::create_directories(root / "Mesh");
        std::ofstream(root / "Mesh/triangle") << RuntimeFixtures::Triangle;
        manager.SetAssetRoot(root);
        auto mesh = manager.GetAsset(AssetType::Mesh, "triangle");
        ASSERT_TRUE(mesh.ID.IsValid());
        {
            auto frame = context.Acquire();
            ASSERT_TRUE(frame);
            ASSERT_TRUE(context.UploadConflict());
            EXPECT_THROW(manager.WaitForIdle(), std::logic_error);
        }
        {
            auto list = context.GetCommandBuffer();
            ASSERT_TRUE(context.UploadConflict());
            EXPECT_THROW(manager.WaitForIdle(), std::logic_error);
        }
        ASSERT_FALSE(context.UploadConflict());
        manager.WaitForIdle();
        EXPECT_TRUE(manager.IsAssetLoaded(mesh.ID));
        manager.Shutdown();
        std::filesystem::remove_all(root);
    }

    TEST_F(VulkanGraphicsTests, TransferRead)
    {
        Vulkan::Context context(app, window.get());
        auto& device = context.GetLogicalDevice();
        const auto queues = context.Queues();
        for (auto mapping : {QueueMapping{queues.Graphics, queues.Graphics, queues.Graphics}, queues})
        {
            const uint32_t pixel = 0xff636261;
            Ref<RHI::ITexture> texture;
            ASSERT_NO_FATAL_FAILURE(UploadFixtures(context, texture));
            auto output = device.CreateBuffer({4, RHI::BufferUsage::TransferDst});
            ASSERT_TRUE(output);
            RenderGraph graph(device);
            const auto source = graph.ImportResource("pixel", texture, RHI::ExternalState::HostReady());
            const auto target = graph.ImportResource("result", output, RHI::ExternalState::HostReady());
            graph.AddPass<int>("read", [&](RenderGraphBuilder& builder, int&)
            {
                builder.SetQueue(QueueKind::Transfer);
                builder.Use(source, RGStage::Transfer, RGAccess::Read, RHI::ResourceState::CopySource);
                builder.Use(target, RGStage::Transfer, RGAccess::Write, RHI::ResourceState::CopyDest);
            }, [&](const RenderGraphRegistry& registry, const int&, RHI::ICommandList* list)
            {
                auto cmd = static_cast<Vulkan::CommandList&>(*list).GetGraphicsCommandBuffer();
                vk::BufferImageCopy copy;
                copy.imageSubresource = vk::ImageSubresourceLayers(vk::ImageAspectFlagBits::eColor, 0, 0, 1);
                copy.imageExtent = vk::Extent3D(1, 1, 1);
                cmd.copyImageToBuffer(static_cast<Vulkan::Texture&>(*registry.GetTexture(source)).GetImage(),
                    vk::ImageLayout::eTransferSrcOptimal,
                    static_cast<Vulkan::Buffer&>(*registry.GetBuffer(target)).GetHandle(), copy);
                vk::MemoryBarrier host(vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eHostRead);
                cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eHost, {}, host, {}, {});
            });
            graph.Compile(mapping);
            graph.ExecuteBatches(context);
            device.WaitForIdle();
            uint32_t result = 0;
            output->Readback(std::as_writable_bytes(std::span(&result, 1)));
            EXPECT_EQ(result, pixel);
        }
    }

    TEST_F(VulkanGraphicsTests, SerialParity)
    {
        Vulkan::Context context(app, window.get());
        const auto queues = context.Queues();
        RenderGraph graph(context.GetDevice());
        for (auto mapping : {QueueMapping{queues.Graphics, queues.Graphics, queues.Graphics}, queues})
        {
            auto frame = context.Acquire();
            ASSERT_TRUE(frame);
            graph.Clear();
            const uint32_t value = 42;
            auto input = context.GetDevice().CreateBuffer({4, RHI::BufferUsage::Storage},
                std::as_bytes(std::span(&value, 1)));
            auto output = context.GetDevice().CreateBuffer({4, RHI::BufferUsage::TransferDst});
            ASSERT_TRUE(input && output);
            const auto source = graph.ImportResource("upload", input, RHI::ExternalState::HostReady());
            const auto target = graph.ImportResource("result", output, RHI::ExternalState::HostReady());
            const auto drawable = graph.ImportResource("drawable", *frame);
            Vector<int> order;
            graph.AddPass<int>("copy", [&](RenderGraphBuilder& builder, int&)
            {
                builder.SetQueue(QueueKind::Transfer);
                builder.Use(source, RGStage::Transfer, RGAccess::Read, RHI::ResourceState::CopySource);
                builder.Use(target, RGStage::Transfer, RGAccess::Write, RHI::ResourceState::CopyDest);
            }, [&](const RenderGraphRegistry& registry, const int&, RHI::ICommandList* list)
            {
                order.push_back(1);
                list->CopyBuffer(*registry.GetBuffer(source), *registry.GetBuffer(target), 4);
            });
            graph.AddPass<int>("clear", [&](RenderGraphBuilder& builder, int&)
            {
                builder.Write(drawable);
            }, [&](const RenderGraphRegistry&, const int&, RHI::ICommandList*) { order.push_back(2); });
            graph.Compile(mapping);
            const auto receipt = graph.ExecuteFrame(context);
            ASSERT_EQ(receipt.Tokens.size(), 2u);
            EXPECT_EQ(receipt.Tokens.front().Queue, mapping.Transfer);
            EXPECT_EQ(receipt.Tokens.back().Queue, mapping.Graphics);
            EXPECT_EQ(order, (Vector<int>{1, 2}));
            context.Present(std::move(*frame));
            context.GetDevice().WaitForIdle();
            uint32_t result = 0;
            output->Readback(std::as_writable_bytes(std::span(&result, 1)));
            EXPECT_EQ(result, value);
        }
    }

    TEST_F(VulkanGraphicsTests, ComputeCopyChain)
    {
        Vulkan::Context context(app, window.get());
        FileStreamReader file(std::filesystem::path(directory) / "comp.spv");
        const auto bytes = file.GetFileSize();
        ASSERT_TRUE(bytes && bytes <= 65536 && bytes % 4 == 0);
        Vector<uint32_t> words(bytes / 4);
        ASSERT_TRUE(file.ReadRaw(words.data(), bytes));
        const auto queues = context.Queues();
        RecordProperty("graphicsQueue", static_cast<int>(queues.Graphics));
        RecordProperty("computeQueue", static_cast<int>(queues.Compute));
        RecordProperty("transferQueue", static_cast<int>(queues.Transfer));
        ComputeCopyChain(context, words.data(), bytes, "main", queues);
        if (context.SupportsCompute(queues.Graphics) && (queues.Transfer != queues.Graphics || queues.Compute != queues.Graphics))
            ComputeCopyChain(context, words.data(), bytes, "main", {queues.Graphics, queues.Graphics, queues.Graphics});
    }

    TEST_F(VulkanGraphicsTests, StagingAllocationsSurviveReplay)
    {
        Vulkan::Context context(app, window.get());
        auto& device = context.GetLogicalDevice();
        auto allocations = [&]
        {
            VmaTotalStatistics stats{};
            vmaCalculateStatistics(device.GetAllocator(), &stats);
            return stats.total.statistics.allocationCount;
        };
        const auto baseline = allocations();
        auto discarded = context.GetCommandBuffer();
        discarded->Begin();
        std::array<std::byte, 4> pixel{};
        auto image = device.CreateTexture({}, pixel);
        auto buffer = device.CreateBuffer({pixel.size(), RHI::BufferUsage::Storage}, pixel);
        ASSERT_TRUE(image && buffer);
        // Two destinations share one staging allocation.
        EXPECT_EQ(allocations(), baseline + 3);
        std::vector<std::byte> large(4 * 1024 * 1024 + 4);
        auto overflow = device.CreateBuffer({large.size(), RHI::BufferUsage::Vertex}, large);
        ASSERT_TRUE(overflow);
        EXPECT_EQ(allocations(), baseline + 5);
        discarded->End();
        discarded.reset();
        EXPECT_FALSE(image->History()->Last);
        EXPECT_FALSE(buffer->History()->Last);
        context.FlushUploads();
        ASSERT_NE(image->History()->Writer.Value, 0u);
        EXPECT_EQ(image->History()->Writer.Value, buffer->History()->Writer.Value);
        EXPECT_EQ(image->History()->Writer.Value, overflow->History()->Writer.Value);
        device.WaitForIdle();

        // Cycle the two slots. Only the dedicated staging buffer is released.
        for (int i = 0; i < 2; ++i)
        {
            auto list = context.GetCommandBuffer();
            list->Begin();
            list->End();
            context.Submit(*list);
        }
        EXPECT_EQ(allocations(), baseline + 4);
        auto another = device.CreateTexture({}, pixel);
        ASSERT_TRUE(another);
        EXPECT_EQ(allocations(), baseline + 5);
    }

    TEST_F(VulkanGraphicsTests, OffscreenUploadsCannotConsumeAnActiveLease)
    {
        Vulkan::Context context(app, window.get());
        auto frame = context.Acquire();
        ASSERT_TRUE(frame);
        std::array<std::byte, 4> pixel{};
        auto image = context.GetDevice().CreateTexture({}, pixel);
        ASSERT_TRUE(image);
        ASSERT_THROW(context.FlushUploads(), std::logic_error);
        EXPECT_FALSE(image->History()->Last);
        auto list = context.GetCommandBuffer();
        list->Begin();
        list->End();
        context.Submit(*list);
        context.Present(std::move(*frame));
        EXPECT_TRUE(image->History()->Last);
    }

    TEST_F(VulkanGraphicsTests, SeparateStreamsStencilAndResolve)
    {
        Vulkan::Context context(app, window.get());
		auto& device = static_cast<Vulkan::Device&>(context.GetDevice());
        const auto graphics = context.GetGraphicsQueue().GetHandle();
        const auto transfer = context.GetTransferQueue().GetHandle();
        const auto first = device.Submit(graphics, {});
        EXPECT_THROW(device.Submit(vk::Queue{}, {}), std::invalid_argument);
        const auto second = device.Submit(transfer, {});
        EXPECT_EQ(first.Queue == second.Queue, graphics == transfer);
        EXPECT_EQ(second.Value, graphics == transfer ? first.Value + 1 : 1u);
        RHI::CompletionSet uses;
        uses.Include(first);
        uses.Include(second);
        device.Wait(second);
        device.Wait(first);
        EXPECT_TRUE(device.IsComplete(uses));
        const auto next = device.Submit(graphics, {});
        EXPECT_EQ(next.Value, graphics == transfer ? second.Value + 1 : first.Value + 1);
        uses.Include(next);
        device.WaitForIdle();
        EXPECT_TRUE(device.IsComplete(uses));

        FrameCoordinator coordinator(context);
        {
            auto slot = coordinator.TryAdmit();
            ASSERT_TRUE(slot);
            std::array<std::byte, 4> bytes{};
            auto buffer = device.CreateTexture({}, bytes);
            ASSERT_TRUE(buffer);
            context.FlushUploads();
            EXPECT_FALSE(*slot);
            EXPECT_FALSE(context.CompletedFrameSlot());
        }
        // Unsubmitted recordings can be discarded with queued transfer copies.
        // A subsequent retry must not refer to a destroyed native destination.
        {
            auto abandoned = context.GetCommandBuffer();
            abandoned->Begin();
            std::array<std::byte, 4> data{};
            auto upload = device.CreateBuffer({.Size = data.size()}, data);
            ASSERT_TRUE(upload);
            abandoned->End();
            abandoned.reset();
            EXPECT_FALSE(context.CompletedFrameSlot());
        }
        CheckAbandonedList(context, [](RHI::ICommandList& list)
        {
            return static_cast<Vulkan::CommandList&>(list).GetGraphicsCommandBuffer();
        });
        for (unsigned i = 0; i < 4; ++i)
        {
            auto abandoned = context.Acquire();
            ASSERT_TRUE(abandoned);
            if (i % 2)
            {
                auto list = context.GetCommandBuffer();
                list->Begin();
                list->End();
                EXPECT_NE(context.Submit(*list).Value, 0u);
            }
            abandoned.reset();
            EXPECT_FALSE(context.CompletedFrameSlot());
            if (i == 0)
                context.OnResize(64, 64);
            auto frame = context.Acquire();
            ASSERT_TRUE(frame);
            auto list = context.GetCommandBuffer();
            list->Begin();
            list->End();
            EXPECT_NE(context.Submit(*list).Value, 0u);
            context.Present(std::move(*frame));
            EXPECT_EQ(frame->Image(), nullptr);
        }

        ShaderReflectionData reflection;
		reflection.EntryPoints[RHI::ShaderStage::Vertex] = "main";
		reflection.EntryPoints[RHI::ShaderStage::Fragment] = "main";
		reflection.InputAttributes = {{"position", 0, RHI::Format::R32G32_FLOAT, 8, 0},
									  {"color", 1, RHI::Format::R32G32B32A32_FLOAT, 16, 0}};
		auto shader = [&](const char* name, RHI::ShaderStage stage)
		{
			FileStreamReader file(std::filesystem::path(directory) / name);
			const auto bytes = file.GetFileSize();
			if (!bytes || bytes % 4 || bytes > 65536)
				throw std::runtime_error("Invalid fixture shader size");
			Vector<uint32_t> words(bytes / 4);
			if (!file.ReadRaw(words.data(), bytes))
				throw std::runtime_error("Truncated fixture shader");
			return device.CreateShader(words.data(), bytes, stage, {2, 1, stage}, reflection);
		};
		auto vertex = shader("vert.spv", RHI::ShaderStage::Vertex);
		auto fragment = shader("frag.spv", RHI::ShaderStage::Fragment);
		ASSERT_TRUE(vertex && fragment);

		RHI::TextureDesc invalid;
		invalid.Samples = 4;
		invalid.Usage = RHI::TextureUsage::ColorAttachment;
		std::array<std::byte, 4> pixel{};
		EXPECT_FALSE(device.CreateTexture(invalid, pixel));
		EXPECT_THROW((Vulkan::Texture(device.shared_from_this(), invalid, pixel)), std::invalid_argument);

		VkBufferCreateInfo info{};
		info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
		info.size = 64;
		info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		auto policy = Vulkan::AllocationPolicy::Upload(true);
		VmaAllocationInfo mapped{};

		struct Readback
		{
			VmaAllocator Allocator;
			VkBuffer Buffer{};
			VmaAllocation Memory{};

			~Readback()
			{
				vmaDestroyBuffer(Allocator, Buffer, Memory);
			}
		} readback{device.GetAllocator()};

		ASSERT_EQ(vmaCreateBuffer(readback.Allocator, &info, &policy, &readback.Buffer,
								  &readback.Memory, &mapped),
				  VK_SUCCESS);
		ASSERT_NE(mapped.pMappedData, nullptr);
        auto readPixels = [&](auto& list, auto& target, size_t size)
        {
            using State = RHI::ResourceState;
            list->PipelineBarrier(&target, State::RenderTarget, State::CopySource);
            auto cmd = static_cast<Vulkan::CommandList&>(*list).GetGraphicsCommandBuffer();
            vk::BufferImageCopy copy;
            copy.imageSubresource = vk::ImageSubresourceLayers(vk::ImageAspectFlagBits::eColor, 0, 0, 1);
            copy.imageExtent = vk::Extent3D(4, 4, 1);
            cmd.copyImageToBuffer(static_cast<Vulkan::Texture&>(target).GetImage(),
                vk::ImageLayout::eTransferSrcOptimal, readback.Buffer, copy);
            vk::MemoryBarrier host(vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eHostRead);
            cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eHost, {}, host, {}, {});
            list->End();
            EXPECT_NE(context.Submit(*list).Value, 0u);
            device.WaitForIdle();
            ASSERT_EQ(vmaInvalidateAllocation(readback.Allocator, readback.Memory, 0, size), VK_SUCCESS);
        };
        auto allocatedBytes = [&]()
        {
            VmaTotalStatistics totals{};
            vmaCalculateStatistics(device.GetAllocator(), &totals);
            return totals.total.statistics;
        };
        RHI::TextureDesc probe;
        probe.Width = probe.Height = 4;
        probe.Usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::TransferSource;
        const bool placementSupported = static_cast<bool>(device.CreateColorRegion(probe, 2));
        RecordProperty("PlacementSupported", placementSupported);
        VkDeviceSize pooledBytes = 0;
        for (bool reuse : {false, true})
        {
            RenderGraph graph(device);
            RenderStats graphStats;
            auto commands = context.GetCommandBuffer();
            commands->SetStats(graphStats);
            commands->Begin();
            const auto before = allocatedBytes();
            auto targets = RecordClears(graph, context, *commands, reuse);
            ASSERT_NE(targets[1], nullptr);
            ASSERT_NE(targets[0], nullptr);
            EXPECT_NE(static_cast<Vulkan::Texture&>(*targets[0]).GetImage(),
                      static_cast<Vulkan::Texture&>(*targets[1]).GetImage());
            auto& target = static_cast<Vulkan::Texture&>(*targets[1]);
            const auto after = allocatedBytes();
            const auto bytes = after.allocationBytes - before.allocationBytes;
            RecordProperty(reuse ? "ReuseBlocksBefore" : "PooledBlocksBefore", before.blockBytes);
            RecordProperty(reuse ? "ReuseBlocksAfter" : "PooledBlocksAfter", after.blockBytes);
            EXPECT_GT(bytes, 0u);
            const bool placed = reuse && placementSupported;
            EXPECT_EQ(graph.FrameAllocations(), placed ? 1u : 2u);
            EXPECT_EQ(after.allocationCount - before.allocationCount, placed ? 1u : 2u);
            if (reuse)
                EXPECT_EQ(bytes * (placed ? 2 : 1), pooledBytes);
            else
                pooledBytes = bytes;
            RecordProperty(reuse ? "ReuseBytes" : "PooledBytes", bytes);
#if !defined(OPAL_DIST)
            const auto barriers = graphStats.GetStats().BarrierCalls;
            EXPECT_EQ(barriers, placed ? 3u : 2u);
            RecordProperty(reuse ? "ReuseBarriers" : "PooledBarriers", barriers);
#endif
            readPixels(commands, target, 64);
            for (size_t i = 0; i < 16; ++i)
                EXPECT_EQ(static_cast<const uint32_t*>(mapped.pMappedData)[i], 0xff00ff00u);
        }
		auto draw = [&](auto& pass, auto& target, auto& pixels, auto encode, bool graph = false)
						{
            // This readback pass has no presentation dependency.
            RenderStats stats;
            auto list = context.GetCommandBuffer();
            list->SetStats(stats);
            list->Begin();
            using State = RHI::ResourceState;
            auto& color = pass.ColorAttachments.front();
            if (!graph)
                list->PipelineBarrier(color.Image, State::Undefined, State::RenderTarget);
            if (color.Resolve) list->PipelineBarrier(color.Resolve, State::Undefined, State::RenderTarget);
            if (pass.DepthAttachment)
                list->PipelineBarrier(pass.DepthAttachment->Image, State::Undefined, State::DepthStencilWrite);
            encode(*list);
            // The fixture pipeline has no descriptor sets. Both attempts must be suppressed.
            if (pass.DepthAttachment)
            {
                list->SetTexture(0, &target, 9);
                list->Draw(3, 1, 0, 0);
                list->Draw(3, 1, 0, 0);
            }
            if (!graph)
                list->EndRendering();
#if !defined(OPAL_DIST)
            EXPECT_EQ(stats.GetStats().DrawCalls, (graph || pass.DepthAttachment) ? 2u : 3u);
#endif
            readPixels(list, target, sizeof(pixels));
            std::memcpy(pixels.data(), mapped.pMappedData, sizeof(pixels));
        };
        CheckMaskedDraw(device, vertex, fragment, draw);
        CheckMaterialDraw(context, draw, device.GetPhysicalDevice().GetProperties().limits.maxBoundDescriptorSets > 4);
	}
} // namespace Mixture::Tests
