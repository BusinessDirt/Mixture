#include "UploadFixtures.hpp"
#include "TransientClear.hpp"
#include "Mixture/Render/Graph/RenderGraphDefinitions.hpp"
#include "RecordingList.hpp"
#include "Mixture/Core/Threading/TaskSystem.hpp"
#include <atomic>
#include <chrono>
#include <vector>
#include <gtest/gtest.h>
#include "Mixture/Core/FrameCoordinator.hpp"
#include "Mixture/Render/RHI/UploadArena.hpp"
#include <limits>
#include <stdexcept>
#include "Mixture/Core/Base.hpp"
#include "Mixture/Render/RenderStats.hpp"
#include "../../Editor/include/BenchmarkOptions.hpp"

namespace Mixture::Tests
{
    class AdmissionContext : public RHI::IGraphicsContext
    {
    public:
        RHI::CompletionFrontier Completion;
        RHI::CompletionSet Pending;
        unsigned Resets = 0, Releases = 0;
        RHI::GraphicsAPI GetAPI() const override { return RHI::GraphicsAPI::None; }
        RHI::IGraphicsDevice& GetDevice() const override { throw std::logic_error("No device"); }
        void OnResize(uint32_t, uint32_t) override {}
        uint32_t GetSwapchainWidth() const override { return 0; }
        uint32_t GetSwapchainHeight() const override { return 0; }
        uint32_t GetCurrentFrameIndex() const override { return 0; }
        bool SlotReady() override { return Completion.IsComplete(Pending); }
        void PrepareSlot() override { ++Resets; }
        RHI::ITexture* AcquireImage() override { return nullptr; }
        Scope<RHI::ICommandList> CreateList() override { return {}; }
        RHI::QueueToken SubmitList(bool) override { return {}; }
        void PresentImage() override {}
        void ReleaseFrame(bool) noexcept override { ++Releases; }
        RHI::QueueToken SubmitBatch(std::span<const RHI::CommandBatch>, std::span<const RHI::QueueToken>) override
        {
            Pending.Include({0, 1});
            return {0, 1};
        }
    };

    TEST(GraphicsTests, SlotCompletingDuringPumpSkipsSleep)
    {
        AdmissionContext context;
        context.Pending.Include({0, 1});
        FrameCoordinator coordinator(context);
        auto slot = Detail::WaitForFrameSlot(coordinator, [&]
        {
            context.Completion.Signal({0, 1});
            return true;
        }, [](auto) { ADD_FAILURE() << "Slept after slot completion"; });
        EXPECT_TRUE(slot);
        EXPECT_EQ(context.Resets, 1u);
    }

    TEST(GraphicsTests, DelayedSlotBacksOffUntilReady)
    {
        using namespace std::chrono_literals;
        AdmissionContext context;
        context.Pending.Include({0, 1});
        FrameCoordinator coordinator(context);
        std::vector<std::chrono::microseconds> delays;
        unsigned pumps = 0;
        auto slot = Detail::WaitForFrameSlot(coordinator, [&] { return ++pumps <= 7; }, [&](auto delay)
        {
            delays.push_back(delay);
            if (delays.size() == 7)
                context.Completion.Signal({0, 1});
        });
        EXPECT_TRUE(slot);
        EXPECT_EQ(pumps, 7u);
        EXPECT_EQ(delays, (std::vector{32us, 64us, 128us, 256us, 512us, 1000us, 1000us}));
        EXPECT_EQ(context.Resets, 1u);
    }

    TEST(GraphicsTests, RecordingThrows)
    {
        struct Context final : AdmissionContext
        {
            Scope<RHI::ICommandList> CreateList() override { return CreateScope<RecordingList>(); }
            RecordingGroup PrepareParallel(size_t) override
            {
                return {[](size_t, const RecordCommands& record)
                {
                    RecordingList worker;
                    record(worker);
                }, [] { ADD_FAILURE() << "Appended failed recording"; }};
            }
        } context;
        TaskSystem::Init(2);
        struct Stop { ~Stop() { TaskSystem::Shutdown(); } } stop;
        auto list = context.GetCommandBuffer();
        RenderStats stats;
        list->SetStats(stats);
        list->Begin();
        std::atomic<unsigned> completed{};
        EXPECT_THROW(context.RecordParallel(*list, 4, [&](auto&, size_t first, size_t)
        {
            if (!first)
                throw std::runtime_error("recording failed");
            ++completed;
        }), std::runtime_error);
        EXPECT_EQ(completed.load(), 3u);
#if !defined(OPAL_DIST)
        EXPECT_GT(stats.GetStats().WorkerScratchPeakBytes, 0u);
#endif
        auto pin = CreateRef<int>(1);
        std::weak_ptr<int> observer = pin;
        RHI::CommandBatch batch;
        batch.Record = [](auto&) {};
        batch.Accepted = [](auto) { throw std::runtime_error("after acceptance"); };
        EXPECT_THROW(context.Submit(std::span(&batch, 1), {std::move(pin)}), std::runtime_error);
        FrameCoordinator coordinator(context);
        EXPECT_FALSE(coordinator.TryAdmit());
        EXPECT_FALSE(observer.expired());
        context.Completion.Signal({0, 1});
        EXPECT_TRUE(coordinator.TryAdmit());
        EXPECT_TRUE(observer.expired());
    }

    TEST(GraphicsTests, FlushThenSkip)
    {
        AdmissionContext context;
        FrameCoordinator coordinator(context);
        auto slot = coordinator.TryAdmit();
        ASSERT_TRUE(slot);
        RHI::CommandBatch upload;
        upload.Record = [](RHI::ICommandList&) {};
        context.Submit(std::span(&upload, 1), {});
        EXPECT_FALSE(*slot);
        EXPECT_THROW(context.Acquire(std::move(*slot)), std::logic_error);
        EXPECT_FALSE(coordinator.TryAdmit());
        EXPECT_EQ(context.Resets, 1u);
        context.Completion.Signal({0, 1});
        slot = coordinator.TryAdmit();
        ASSERT_TRUE(slot);
        EXPECT_FALSE(context.Acquire(std::move(*slot)));
        EXPECT_EQ(context.Resets, 2u);
        EXPECT_EQ(context.Releases, 2u);
    }

    TEST(GraphicsTests, CollapsedQueues)
    {
        RGExecutionPlan plan;
        auto& resource = plan.Resources.emplace_back();
        resource.Handle = {0};
        resource.Type = RGResourceType::Buffer;
        resource.BufferDesc = {4, RHI::BufferUsage::Storage};
        auto& upload = plan.Passes.emplace_back();
        upload.Queue = QueueKind::Transfer;
        upload.BufferWrites.push_back(resource.Handle);
        upload.ExplicitUses.push_back({resource.Handle, RGStage::Transfer, RGAccess::Write, RHI::ResourceState::CopyDest});
        auto& consume = plan.Passes.emplace_back();
        consume.Reads.push_back(resource.Handle);
        plan.Compile({2, 2, 2});
        ASSERT_EQ(plan.Passes.size(), 2u);
        ASSERT_EQ(plan.Passes.back().Barriers.size(), 1u);
        EXPECT_FALSE(plan.Passes.back().Barriers.front().CrossesQueue());
        EXPECT_TRUE(plan.Submissions.Batches.front().Releases.empty());
        EXPECT_TRUE(plan.Submissions.Batches.back().Waits.empty());
    }

    TEST(GraphicsTests, DelayedQueues)
    {
        AdmissionContext context;
        FrameCoordinator coordinator(context);
        context.Pending.Include({0, 7});
        context.Pending.Include({1, 2});
        context.Completion.Signal({0, 8});
        EXPECT_FALSE(coordinator.TryAdmit());
        EXPECT_EQ(context.Resets, 0u);
        EXPECT_FALSE(coordinator.WaitForSlot([] { return false; }));
        EXPECT_EQ(context.Resets, 0u);
        context.Completion.Signal({1, 2});
        EXPECT_TRUE(coordinator.TryAdmit());
    }

    TEST(GraphicsTests, DeviceLost)
    {
        AdmissionContext context;
        FrameCoordinator coordinator(context);
        context.Pending.Include({0, 7});
        EXPECT_FALSE(coordinator.TryAdmit());
        context.Completion.Cancel();
        EXPECT_THROW(coordinator.TryAdmit(), std::runtime_error);
        EXPECT_THROW(context.Acquire(), std::runtime_error);
        EXPECT_EQ(context.Resets, 0u);
    }

    TEST(GraphicsTests, LeaseAbort)
    {
        AdmissionContext context;
        FrameCoordinator coordinator(context);
        {
            auto slot = coordinator.TryAdmit();
            ASSERT_TRUE(slot);
            auto moved = std::move(*slot);
            slot.reset();
            EXPECT_THROW(coordinator.TryAdmit(), std::logic_error);
            EXPECT_EQ(context.Releases, 0u);
        }
        EXPECT_EQ(context.Releases, 1u);
        EXPECT_TRUE(coordinator.TryAdmit());
        EXPECT_EQ(context.Releases, 2u);
    }

    TEST(GraphicsTests, RingWrap)
    {
        RHI::UploadArena arena(96);
        RHI::CompletionFrontier frontier;
        auto first = arena.Reserve(45, 24);
        first.Submit({1, 9});
        auto tail = arena.Reserve(26, 24);
        tail.Submit({0, 2});
        frontier.Signal({0, 9});
        arena.Collect(frontier);
        EXPECT_TRUE(arena.Reserve(1, 24).Dedicated());
        frontier.Signal({1, 9});
        arena.Collect(frontier);
        auto wrapped = arena.Reserve(95, 24);
        ASSERT_FALSE(wrapped.Dedicated());
        EXPECT_EQ(wrapped.Offset(), 0u);
    }

    TEST(GraphicsTests, StagingWrap)
    {
        RHI::UploadArena arena(256);
        RHI::CompletionFrontier completion;
        auto collect = [&] { arena.Collect(completion); };
        auto first = arena.Reserve(192, 64);
        ASSERT_FALSE(first.Dedicated());
        EXPECT_EQ(first.Offset(), 0u);
        EXPECT_TRUE(arena.Reserve(128, 64).Dedicated());
        first.Submit({0, 7});
        completion.Signal({0, 6});
        collect();
        EXPECT_TRUE(arena.Reserve(128, 64).Dedicated());
        auto tail = arena.Reserve(64, 64);
        EXPECT_EQ(tail.Offset(), 192u);
        tail.Submit({1, 3});
        completion.Signal({0, 7});
        collect();
        auto wrapped = arena.Reserve(128, 64);
        ASSERT_FALSE(wrapped.Dedicated());
        EXPECT_EQ(wrapped.Offset(), 0u);
        EXPECT_TRUE(arena.Reserve(129, 1).Dedicated());
        EXPECT_TRUE(arena.Reserve(257, 1).Dedicated());
        EXPECT_THROW(arena.Reserve(1, 0), std::invalid_argument);
        EXPECT_THROW(arena.Reserve(0, 1), std::invalid_argument);
        EXPECT_THROW(arena.Reserve(std::numeric_limits<size_t>::max(), 4), std::overflow_error);
        EXPECT_THROW(wrapped.Submit({0, 0}), std::invalid_argument);
        completion.Signal({1, 3});
        collect();
        EXPECT_EQ(arena.Reserve(16, 48).Offset(), 144u);
        // An abandoned reservation must free its range without a GPU signal.
        EXPECT_FALSE(arena.Reserve(128, 1).Dedicated());
    }

    TEST(GraphicsTests, RejectBenchmarkWithoutRenderStats)
    {
        for (const auto* option : {"--benchmark", "--shared-grid", "--distinct-grid"})
        {
            EXPECT_STREQ(BenchmarkError(option, false), "Benchmarks require render statistics. Run the Release Editor.");
            EXPECT_EQ(BenchmarkError(option, true), nullptr);
        }
        EXPECT_EQ(BenchmarkError("--no-ui", false), nullptr);
        EXPECT_EQ(BenchmarkError("--smoke-test", false), nullptr);
    }

    TEST(GraphicsTests, BenchmarkWindows)
    {
        for (int run = 0; run < 3; ++run)
        {
            BenchmarkWindow window;
            for (size_t frame = 0; frame < 120; ++frame)
                EXPECT_FALSE(window.Next().has_value());
            for (size_t frame = 0; frame < 600; ++frame)
                EXPECT_EQ(window.Next(), frame);
            EXPECT_TRUE(window.Complete());
            EXPECT_FALSE(window.Next().has_value());
        }
        EXPECT_EQ(BenchmarkWorkload::Small().Draws, 1u);
        EXPECT_EQ(BenchmarkWorkload::Single().Draws, 4096u);
        EXPECT_EQ(BenchmarkWorkload::Single().Passes, 1u);
        EXPECT_EQ(BenchmarkWorkload::Many().Draws, 64u);
        EXPECT_EQ(BenchmarkWorkload::Many().Passes, 64u);
#if !defined(OPAL_DIST)
        RenderStats stats;
        RenderStats worker;
        worker.RecordStateCall();
        stats.MergeRecording(worker);
        EXPECT_EQ(stats.GetStats().NativeStateCalls, 1u);
        stats.RecordStaging(512);
        stats.RecordAcquisition(0.125, 0.25);
        EXPECT_EQ(stats.GetStats().ImageAcquireMs, 0.25);
        EXPECT_EQ(stats.GetStats().FrameWaitMs, 0.125);
        stats.RecordRecording(0.75, 0.125);
        stats.RecordSubmission(1.5, 3.0);
        EXPECT_EQ(stats.GetStats().StagingBytes, 512u);
        EXPECT_EQ(stats.GetStats().RecordingMs, 0.75);
        EXPECT_EQ(stats.GetStats().FrameWaitMs, 0.125);
        EXPECT_EQ(stats.GetStats().SubmissionMs, 1.5);
        EXPECT_EQ(stats.GetStats().GpuMs, 3.0);
        stats.RecordSubmission(2.5, std::nullopt);
        EXPECT_FALSE(stats.GetStats().GpuMs.has_value());
        EXPECT_EQ(stats.GetStats().StagingBytes, 0u);
        EXPECT_EQ(stats.GetStats().SubmittedFrames, 2u);
        stats.RecordDescriptorAllocation();
        stats.RecordBarrier();
        EXPECT_EQ(stats.GetStats().DescriptorAllocations, 1u);
        EXPECT_EQ(stats.GetStats().BarrierCalls, 1u);
        stats.ResetFrameStats();
        EXPECT_EQ(stats.GetStats().DescriptorAllocations, 0u);
        EXPECT_EQ(stats.GetStats().BarrierCalls, 0u);
        EXPECT_EQ(stats.GetStats().NativeStateCalls, 0u);
#endif
    }
}

#if defined(OPAL_PLATFORM_DARWIN)
#include "Mixture/Core/Application.hpp"
#include "Mixture/Core/Threading/TaskSystem.hpp"
#include "MaskedDraw.hpp"
#include "MaterialDraw.hpp"
#include "FrameRecovery.hpp"
#include "ComputeCopyChain.hpp"
#include "Opal/Formatters/MetalFormatters.hpp"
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
				if (!device->GetHandle())
					GTEST_SKIP() << "Metal device unavailable";
				ASSERT_NE(device->GetCommandQueue(), nullptr);
				reflection.EntryPoints[RHI::ShaderStage::Vertex] = "fullscreen";
				reflection.EntryPoints[RHI::ShaderStage::Fragment] = "copyPixel";
				reflection.PushConstants.push_back({"depth", 0, 4, static_cast<uint32_t>(RHI::ShaderStage::Vertex), 4});
				reflection.PushConstants.push_back({"scale", 0, 4, static_cast<uint32_t>(RHI::ShaderStage::Fragment), 2});
				auto shader = [&](RHI::ShaderStage stage)
				{
					return device->CreateShader(Source.data(), Source.size(), stage, {1, 1, stage}, reflection);
				};
				vertex = shader(RHI::ShaderStage::Vertex);
				reflection.Textures.push_back({"src", ShaderReflectionData::ResourceType::SampledImage, 2, 4, 0, 1, 0});
				fragment = shader(RHI::ShaderStage::Fragment);
				ASSERT_TRUE(vertex && fragment);
			}
		};
	} // namespace

	TEST(MetalFrameTests, OwnerSubmitsAndWaitsForBorrowedCommandBuffer)
	{
		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		auto device = CreateRef<Metal::Device>();
		if (!device->GetHandle())
			GTEST_SKIP() << "Metal device unavailable";
		ASSERT_NE(device->GetCommandQueue(), nullptr);
		auto* submission = device->GetCommandQueue()->commandBuffer();
		ASSERT_NE(submission, nullptr);
		Metal::CommandList commands(*submission);
		commands.Begin();
		commands.End();
		EXPECT_EQ(submission->status(), MTL::CommandBufferStatusNotEnqueued);
		RHI::CompletionSet uses;
        const auto token = device->Submit(*submission);
        uses.Include(token);
        EXPECT_EQ(token.Value, 1u);
        EXPECT_THROW(device->Submit(*submission), std::invalid_argument);
        device->WaitForIdle();
        EXPECT_TRUE(device->IsComplete(uses));
        // Idle markers must drain even when the frontier cannot publish another token.
        auto* next = device->GetCommandQueue()->commandBuffer();
        ASSERT_NE(next, nullptr);
        EXPECT_EQ(device->Submit(*next).Value, token.Value + 1);
        device->WaitForIdle();
		EXPECT_EQ(submission->status(), MTL::CommandBufferStatusCompleted);
	}

	TEST(MetalFrameTests, ComputeCopyChain)
    {
        auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
        auto probe = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
        if (!probe)
            GTEST_SKIP() << "Metal device unavailable";
        Metal::Context context(ApplicationDescription{}, nullptr);
        constexpr std::string_view source = R"(
            #include <metal_stdlib>
            using namespace metal;
            kernel void increment(device uint& value [[buffer(0)]]) { value++; }
        )";
        ComputeCopyChain(context, source.data(), source.size(), "increment", context.Queues());
    }

    TEST(MetalFrameTests, Unsupported)
    {
        auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
        auto probe = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
        if (!probe)
            GTEST_SKIP() << "Metal device unavailable";
        Metal::Context context(ApplicationDescription{}, nullptr);
        for (bool reuse : {false, true})
        {
            RenderGraph graph(context.GetDevice());
            auto commands = context.GetCommandBuffer();
            commands->Begin();
            auto targets = RecordClears(graph, context, *commands, reuse);
            ASSERT_NE(targets[1], nullptr);
            ASSERT_NE(targets[0], targets[1]);
            commands->End();
            context.Submit(*commands);
            context.GetDevice().WaitForIdle();
            std::array<uint32_t, 16> pixels{};
            auto* output = static_cast<Metal::Texture*>(targets[1])->GetHandle();
            output->getBytes(pixels.data(), 16, MTL::Region(0, 0, 4, 4), 0);
            for (auto pixel : pixels)
                EXPECT_EQ(pixel, 0xff00ff00u);
        }
    }

    TEST(MetalFrameTests, PrimaryRecordingResumesAfterParallelGroups)
    {
        auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
        auto probe = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
        if (!probe)
            GTEST_SKIP() << "Metal device unavailable";
        TaskSystem::Init(2);
        struct Stop { ~Stop() { TaskSystem::Shutdown(); } } stop;
        Metal::Context context(ApplicationDescription{}, nullptr);
        auto commands = context.GetCommandBuffer();
        commands->Begin();
        auto& primary = static_cast<Metal::CommandList&>(*commands);
        for (int group = 0; group < 2; ++group)
        {
            auto before = NS::RetainPtr(primary.GetCommandBuffer());
            ASSERT_TRUE(context.RecordParallel(primary, 2, [](RHI::ICommandList&, size_t, size_t) {}));
            ASSERT_NE(primary.GetCommandBuffer(), nullptr);
            EXPECT_NE(primary.GetCommandBuffer(), before.get());
        }
        commands->End();
        context.Submit(*commands);
        context.GetDevice().WaitForIdle();
    }

    TEST(MetalFrameTests, TransferRead)
    {
        auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
        auto probe = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
        if (!probe)
            GTEST_SKIP() << "Metal device unavailable";
        Metal::Context context(ApplicationDescription{}, nullptr);
        Ref<RHI::ITexture> texture;
        ASSERT_NO_FATAL_FAILURE(UploadFixtures(context, texture));
        uint32_t pixel = 0;
        static_cast<Metal::Texture&>(*texture).GetHandle()->getBytes(&pixel, 4, MTL::Region(0, 0, 1, 1), 0);
        EXPECT_EQ(pixel, 0xff636261u);
        EXPECT_EQ(context.GetCurrentFrameIndex(), 0u);
    }

    TEST(MetalFrameTests, MissingDrawableDoesNotAdvanceTheFrame)
	{
		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		auto probe = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
		if (!probe)
			GTEST_SKIP() << "Metal device unavailable";
		Metal::Context context(ApplicationDescription{}, nullptr);
		for (int i = 0; i < 4; ++i)
		{
			EXPECT_FALSE(context.Acquire());
			EXPECT_EQ(context.GetCurrentFrameIndex(), 0u);
		}
	}

	TEST(MetalFrameTests, AcquireRecovery)
	{
		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		auto probe = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
		if (!probe || !glfwInit())
			GTEST_SKIP() << "Windowed Metal unavailable";

		struct Terminate
		{
			~Terminate()
			{
				glfwTerminate();
			}
		} terminate;

		glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
		glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
		std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
			glfwCreateWindow(64, 64, "Frame test", nullptr, nullptr), glfwDestroyWindow);
		ASSERT_TRUE(window);
		Metal::Context context(ApplicationDescription{}, window.get());
		static_assert(!std::is_copy_constructible_v<RHI::FrameLease>);
        static_assert(std::is_nothrow_move_constructible_v<RHI::FrameLease>);
        {
            auto commands = context.GetCommandBuffer();
            ASSERT_TRUE(commands);
            EXPECT_THROW(context.Submit(*commands), std::logic_error);
            commands->Begin();
            commands->End();
            EXPECT_NE(context.Submit(*commands).Value, 0u);
            EXPECT_THROW(context.Submit(*commands), std::logic_error);
            EXPECT_FALSE(context.CompletedFrameSlot());
        }
        const auto firstSlot = context.GetCurrentFrameIndex();
        {
            auto abandoned = context.Acquire();
            ASSERT_TRUE(abandoned);
            EXPECT_THROW(context.Acquire(), std::logic_error);
            EXPECT_THROW(context.Present(std::move(*abandoned)), std::logic_error);
        }
        {
            auto frame = context.Acquire();
            ASSERT_TRUE(frame);
            auto recording = context.GetCommandBuffer();
            recording->Begin();
            RHI::RenderingInfo pass;
            pass.ColorAttachments.emplace_back().Image = frame->Image();
            recording->BeginRendering(pass);
            frame.reset();
            EXPECT_THROW(recording->End(), std::logic_error);
            EXPECT_THROW(context.Submit(*recording), std::logic_error);
        }
        CheckAbandonedList(context, [](RHI::ICommandList& list)
        {
            return static_cast<Metal::CommandList&>(list).GetCommandBuffer();
        });
        EXPECT_EQ(context.GetCurrentFrameIndex(), firstSlot);
        EXPECT_EQ(context.GetSwapchain()->GetCurrentTexture(), nullptr);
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
			ASSERT_EQ(slot, (firstSlot + i) % 2);
            auto acquired = context.Acquire();
            ASSERT_TRUE(acquired);
            auto frame = std::move(*acquired);
            EXPECT_EQ(acquired->Image(), nullptr);
            auto* target = frame.Image();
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
			EXPECT_NE(context.Submit(*commands).Value, 0u);
            EXPECT_FALSE(context.CompletedFrameSlot());
            context.Present(std::move(frame));
            EXPECT_EQ(frame.Image(), nullptr);
            EXPECT_THROW(context.Present(std::move(frame)), std::logic_error);
		}
	}

	TEST(MetalGraphicsTestsInvalid, FormatsUnlistedTextureUsageBits)
	{
		EXPECT_EQ(MTL::TextureUsageToString(MTL::TextureUsageShaderAtomic), "ShaderAtomic");
		const auto unknown = static_cast<MTL::TextureUsage>(1u << 20);
		EXPECT_EQ(MTL::TextureUsageToString(unknown), "Unknown");
		EXPECT_EQ(MTL::TextureUsageToString(unknown | MTL::TextureUsageShaderRead), "ShaderRead | Unknown");
	}

	TEST(MetalGraphicsTestsInvalid, InvalidDescriptorsFailBeforeEncoding)
	{
		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		auto device = CreateRef<Metal::Device>();
		if (!device->GetHandle())
			GTEST_SKIP() << "Metal device unavailable";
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
		EXPECT_FALSE(device->CreateShader(nullptr, 0, stage, {1, 1, stage}, {}));
		EXPECT_FALSE(device->CreateShader(Source.data(), Source.size(), stage, {}, {}));
	}

	TEST(MetalGraphicsTestsAdvanced, SeparateStreamsStencilAndResolve)
	{
		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		auto probe = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
        if (!probe)
            GTEST_SKIP() << "Metal unavailable";
        Metal::Context context(ApplicationDescription{}, nullptr);
        auto* device = &context.GetMetalDevice();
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
		reflection.InputAttributes = {{"position", 0, RHI::Format::R32G32_FLOAT, 8, 0},
									  {"color", 1, RHI::Format::R32G32B32A32_FLOAT, 16, 0}};
		auto shader = [&](RHI::ShaderStage stage)
		{
			return device->CreateShader(code.data(), code.size(), stage, {2, 1, stage}, reflection);
		};
		auto vertex = shader(RHI::ShaderStage::Vertex);
		auto fragment = shader(RHI::ShaderStage::Fragment);
		ASSERT_TRUE(vertex && fragment);
		RHI::PipelineDesc invalid;
		invalid.VertexShader = vertex.get();
		invalid.FragmentShader = fragment.get();
		invalid.DepthAttachmentFormat = RHI::Format::D32_FLOAT;
		invalid.DepthStencil.stencilTest = true;
		EXPECT_FALSE(device->CreatePipeline(invalid));

		auto draw = [&](auto& pass, auto& target, auto& pixels, auto encode, bool graph = false)
						{
            RenderStats stats;
            auto commands = context.GetCommandBuffer();
            commands->SetStats(stats);
            commands->Begin();
            encode(*commands);
            if (!graph)
                commands->EndRendering();
            commands->End();
            context.Submit(*commands);
            device->WaitForIdle();
            auto* texture = static_cast<Metal::Texture*>(&target)->GetHandle();
            texture->getBytes(pixels.data(), 16, MTL::Region(0, 0, 4, 4), 0);
        };
        CheckMaskedDraw(*device, vertex, fragment, draw);
        CheckMaterialDraw(context, draw);
	}

    TEST(GraphicsTests, EncoderInvalidation)
    {
        auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
        auto device = CreateRef<Metal::Device>();
        if (!device->GetHandle())
            GTEST_SKIP() << "Metal unavailable";
        RHI::TextureDesc color;
        color.Width = color.Height = 4;
        color.Usage = RHI::TextureUsage::ColorAttachment;
        auto target = device->CreateTexture(color, {});
        ASSERT_TRUE(target);
        RHI::RenderingInfo pass;
        pass.ColorAttachments.emplace_back().Image = target.get();
        pass.RenderAreaWidth = pass.RenderAreaHeight = 4;
        RenderStats stats;
        Metal::CommandList list(*device);
        list.SetStats(stats);
        list.Begin();
        for (unsigned encoder = 0; encoder < 2; ++encoder)
        {
            list.BeginRendering(pass);
            for (unsigned i = 0; i < 2; ++i)
            {
                list.SetViewport(0, 0, 4, 4);
                list.SetScissor(0, 0, 4, 4);
            }
#if !defined(OPAL_DIST)
            EXPECT_EQ(stats.GetStats().NativeStateCalls, 2 * (encoder + 1));
#endif
            EXPECT_THROW(list.Draw(3, 1, 0, 0), std::logic_error);
            list.EndRendering();
        }
        list.End();
        device->WaitForIdle();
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
		desc.ColorAttachmentFormats = {color.PixelFormat};
		desc.DepthAttachmentFormat = depthDesc.PixelFormat;
		desc.Rasterizer.cullMode = RHI::CullMode::None;
		auto pipeline = device->CreatePipeline(desc);
		ASSERT_TRUE(pipeline && pipeline->IsValid());

		constexpr uint32_t indices[] = {0, 0, 1, 2, 3};
		RHI::BufferDesc buffer;
		buffer.Size = sizeof(indices);
		buffer.Usage = RHI::BufferUsage::Index;
		auto index = device->CreateBuffer(buffer, std::as_bytes(std::span(indices)));
		ASSERT_TRUE(index);

		RenderStats stats;
		Metal::CommandList commands(*device);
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
		const Pixel green{0, 255, 0, 255};
		const Pixel black{0, 0, 0, 255};
		EXPECT_EQ(pixels[0], green);
		EXPECT_EQ(pixels[1], GetParam().count >= 2 ? green : black);
		EXPECT_EQ(pixels[5], GetParam().count >= 3 ? green : black);
		EXPECT_EQ(pixels[10], GetParam().count == 4 ? green : black);
	}

	using Topology = RHI::PrimitiveTopology;
	INSTANTIATE_TEST_SUITE_P(Draw, MetalGraphicsTests, testing::Values(DrawCase{Topology::PointList, 1, false}, DrawCase{Topology::PointList, 1, true}, DrawCase{Topology::LineList, 2, false}, DrawCase{Topology::LineList, 2, true}, DrawCase{Topology::TriangleList, 3, false}, DrawCase{Topology::TriangleList, 3, true}, DrawCase{Topology::TriangleStrip, 4, false}, DrawCase{Topology::TriangleStrip, 4, true}));
} // namespace Mixture::Tests
#endif
