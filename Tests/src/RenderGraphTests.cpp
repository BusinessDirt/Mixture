#include "RecordingList.hpp"
#include "Mixture/Render/Graph/TransientPlan.hpp"
#include <gtest/gtest.h>
#include "Mixture/Core/Threading/TaskSystem.hpp"
#include <array>
#include <latch>
#include <thread>

#include "Mixture/Render/Material.hpp"

#include "Mixture/Render/Graph/RenderGraph.hpp"
#include "Mixture/Render/SceneRenderer.hpp"
#include "../../Editor/include/BenchmarkOptions.hpp"
#include "Mixture/Render/Graph/RenderGraphDefinitions.hpp"
#include "Mixture/Render/Graph/RenderGraphResourceCache.hpp"
#include "Mixture/Render/Graph/RenderGraphRegistry.hpp"
#include "Mixture/Render/PipelineCache.hpp"
#include "Mixture/Render/ShaderLibrary.hpp"
#include "Mixture/Render/RHI/IGraphicsContext.hpp"
#include "Mixture/Render/RHI/Completion.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Platform/Vulkan/Device.hpp"
#include "Platform/Vulkan/Pipeline/Pipeline.hpp"
#include "Platform/Vulkan/Pipeline/Shader.hpp"
#include "Platform/Vulkan/Resources/Buffer.hpp"
#include "Platform/Vulkan/Resources/Texture.hpp"
#include "Platform/Vulkan/Resources/AllocationPolicy.hpp"
#include "Platform/Vulkan/SingleTimeCommand.hpp"
#include "Platform/Vulkan/FrameSubmission.hpp"
#include "Platform/Vulkan/ResourcePolicy.hpp"
#include "Platform/Vulkan/Descriptors/Builder.hpp"
#include "Platform/Vulkan/Instance.hpp"
#include "Platform/Vulkan/PhysicalDevice.hpp"

#include <filesystem>
#include <fstream>
#include <type_traits>
#include <chrono>

namespace Mixture::Tests
{
	namespace
	{
		RGPassNode MakePass(const char* name)
		{
			RGPassNode pass;
			pass.Name = name;
			return pass;
		}

		RGAttachmentInfo AttachmentWrite(RGResourceHandle handle)
		{
			RGAttachmentInfo write;
			write.Handle = handle;
			return write;
		}

		void ExpectOrder(const Vector<RGPassNode>& passes, std::initializer_list<const char*> expected)
		{
			ASSERT_EQ(passes.size(), expected.size());

			size_t index = 0;
			for (const char* name : expected)
			{
				EXPECT_EQ(passes[index].Name, name);
				++index;
			}
		}

		class MockTexture final : public RHI::ITexture
		{
		public:
			explicit MockTexture(const RHI::TextureDesc& desc)
				: m_Desc(desc)
			{
			}

			uint32_t GetWidth() const override
			{
				return m_Desc.Width;
			}

			uint32_t GetHeight() const override
			{
				return m_Desc.Height;
			}

			RHI::Format GetFormat() const override
			{
				return m_Desc.PixelFormat;
			}

			std::string_view GetDebugName() const override
			{
				return m_Desc.DebugName;
			}

		private:
			RHI::TextureDesc m_Desc;
		};

		class MockBuffer final : public RHI::IBuffer
		{
		public:
			explicit MockBuffer(const RHI::BufferDesc& desc)
				: m_Desc(desc)
			{
			}

			uint64_t GetSize() const override
			{
				return m_Desc.Size;
			}

			RHI::BufferUsage GetUsage() const override
			{
				return m_Desc.Usage;
			}

		private:
			RHI::BufferDesc m_Desc;
		};

		class MockShader final : public RHI::IShader
		{
		public:
			explicit MockShader(RHI::ShaderIdentity identity)
				: m_Identity(identity)
			{
			}

			RHI::ShaderIdentity GetIdentity() const override
			{
				return m_Identity;
			}

			RHI::ShaderStage GetStage() const override
			{
				return m_Identity.Stage;
			}

		private:
			RHI::ShaderIdentity m_Identity;
		};

		class MockPipeline final : public RHI::IPipeline
		{
		public:
			MockPipeline(size_t& destructionCount, bool valid)
				: m_DestructionCount(destructionCount), m_Valid(valid)
			{
			}

			~MockPipeline() override
			{
				++m_DestructionCount;
			}

			bool IsValid() const override
			{
				return m_Valid;
			}

			const ShaderReflectionData* GetShaderReflectionData() const override
			{
				return nullptr;
			}

		private:
			size_t& m_DestructionCount;
			bool m_Valid;
		};

		class MockGraphicsDevice final : public RHI::IGraphicsDevice
		{
		public:
			Ref<RHI::IShader> CreateShader(const void*, size_t, RHI::ShaderStage,
										   RHI::ShaderIdentity identity, const ShaderReflectionData&) override
			{
				return CreateRef<MockShader>(identity);
			}

			Ref<RHI::IBuffer> CreateBuffer(const RHI::BufferDesc& desc, std::span<const std::byte>) override
			{
				++BufferCreationCount;
				if (BufferCreationCount == FailBufferCreationAt)
					return nullptr;
				auto result = CreateRef<MockBuffer>(desc);
                LastBuffer = result;
                return result;
			}

			Ref<RHI::ITexture> CreateTexture(const RHI::TextureDesc& desc, std::span<const std::byte>) override
			{
				++TextureCreationCount;
				auto result = CreateRef<MockTexture>(desc);
                LastTexture = result;
                return result;
			}

			Ref<RHI::IPipeline> CreatePipeline(const RHI::PipelineDesc&) override
			{
				++PipelineCreationCount;
				return CreateRef<MockPipeline>(PipelineDestructionCount, NextPipelineValid);
			}

			void WaitForIdle() override {}

			std::weak_ptr<RHI::ITexture> LastTexture;
            std::weak_ptr<RHI::IBuffer> LastBuffer;
            size_t BufferCreationCount = 0;
			size_t FailBufferCreationAt = SIZE_MAX;
			size_t TextureCreationCount = 0;
			size_t PipelineCreationCount = 0;
			size_t PipelineDestructionCount = 0;
			bool NextPipelineValid = true;
		};

		class HeadlessGraphicsContext : public RHI::IGraphicsContext
		{
		public:
			RHI::GraphicsAPI GetAPI() const override
			{
				return RHI::GraphicsAPI::None;
			}

			RHI::IGraphicsDevice& GetDevice() const override
			{
				return m_Device;
			}

			void OnResize(uint32_t, uint32_t) override {}

			RHI::ITexture* AcquireImage() override
			{
				return nullptr;
			}

			void PrepareSlot() override {}
            void PresentImage() override {}
            void ReleaseFrame(bool) noexcept override {}
            RHI::QueueToken SubmitList(bool) override { throw std::logic_error("No queue"); }

			Scope<RHI::ICommandList> CreateList() override
			{
				return nullptr;
			}

			uint32_t GetSwapchainWidth() const override
			{
				return 0;
			}

			uint32_t GetSwapchainHeight() const override
			{
				return 0;
			}

			uint32_t GetCurrentFrameIndex() const override
			{
				return 0;
			}

			std::optional<uint32_t> CompletedFrameSlot() const override
			{
				return 0;
			}

		private:
			mutable MockGraphicsDevice m_Device;
		};

		template <typename T>
		concept HasImGuiLifecycle = requires(T& context, RHI::ICommandList* commandList) {
			context.BeginImGuiFrame();
			context.EndImGuiFrame();
			context.RenderImGui(commandList);
		};

		class StatefulTestPass final : public RenderPass
		{
		public:
			explicit StatefulTestPass(int& executions) : m_Executions(&executions) {}

			void Setup(RenderGraphBuilder& builder) override
			{
				builder.SetSideEffect();
			}

			void Execute(const RenderGraphRegistry&, RHI::ICommandList*) const override
			{
				++*m_Executions;
			}

		private:
			int* m_Executions;
		};

		static_assert(std::is_trivially_destructible_v<StatefulTestPass>);
	} // namespace

	static_assert(ShouldRunBenchmark(false, true));
	static_assert(ShouldRunBenchmark(true, false));
	static_assert(!ShouldRunBenchmark(false, false));

	static_assert(std::is_same_v<decltype(std::declval<Material&>().GetUniformBuffer(
									 std::declval<RHI::IGraphicsDevice&>(), uint32_t{})),
								 RHI::IBuffer*>);

	static_assert(std::is_same_v<decltype(ShaderLibrary::GetShader(
									 std::declval<AssetHandle>(), RHI::ShaderStage::Vertex)),
								 RHI::IShader*>);

	TEST(VulkanShaderTests, RejectsMalformedBytecodeBeforeCreatingModule)
	{
		const uint32_t header[] = {0x07230203u, 0x00010000u, 0, 1, 0};
		EXPECT_NO_THROW(Vulkan::Shader::ValidateBytecode(header, sizeof(header)));
		EXPECT_THROW(Vulkan::Shader::ValidateBytecode(nullptr, sizeof(header)), std::invalid_argument);
		EXPECT_THROW(Vulkan::Shader::ValidateBytecode(header, 3), std::invalid_argument);
		EXPECT_THROW(Vulkan::Shader::ValidateBytecode(header, sizeof(uint32_t)), std::invalid_argument);
		const uint32_t wrongMagic[] = {0xDEADBEEFu, 0, 0, 0, 0};
		EXPECT_THROW(Vulkan::Shader::ValidateBytecode(wrongMagic, sizeof(wrongMagic)), std::invalid_argument);
	}

    TEST(VulkanQueueTests, ExplicitBatchesPreferDistinctFamilies)
    {
        using Flags = vk::QueueFlagBits;
        const auto universal = Flags::eGraphics | Flags::eCompute | Flags::eTransfer;
        Vector<vk::QueueFamilyProperties> families(3);
        for (auto& family : families)
        {
            family.queueFlags = universal;
            family.queueCount = 1;
        }
        const auto distinct = Vulkan::ChooseCommandFamilies(families);
        EXPECT_EQ(distinct.Graphics, 0u);
        EXPECT_EQ(distinct.Compute, 1u);
        EXPECT_EQ(distinct.Transfer, 2u);
        families.resize(1);
        const auto shared = Vulkan::ChooseCommandFamilies(families);
        EXPECT_EQ(shared.Graphics, shared.Compute);
        EXPECT_EQ(shared.Graphics, shared.Transfer);
    }

    TEST(RenderGraphTests, KeepsAllRecordedGraphsUntilSlotCompletion)
    {
        struct Context final : HeadlessGraphicsContext
        {
            Scope<RHI::ICommandList> CreateList() override { return CreateScope<RecordingList>(); }
            RHI::QueueToken SubmitList(bool) override { return {0, 1}; }
        } context;
        auto& device = static_cast<MockGraphicsDevice&>(context.GetDevice());
        std::array<std::weak_ptr<int>, 2> pins;
        std::array<std::weak_ptr<RHI::ITexture>, 2> textures;
        std::array<std::weak_ptr<RHI::IBuffer>, 2> buffers;
        auto list = context.GetCommandBuffer();
        list->Begin();
        {
            RenderGraph graph(device);
            for (size_t i = 0; i < pins.size(); ++i)
            {
                graph.Clear();
                auto pin = CreateRef<int>(42);
                pins[i] = pin;
                graph.Retain(std::move(pin));
                const auto image = graph.CreateResource("Color", RHI::TextureDesc{});
                const auto data = graph.CreateResource("Data", RHI::BufferDesc{.Size = 16, .Usage = RHI::BufferUsage::Storage});
                graph.AddPass<int>("Record", [=](RenderGraphBuilder& builder, int&)
                {
                    builder.Write(image);
                    builder.Write(data);
                    builder.SetSideEffect();
                }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
                graph.Compile();
                graph.Execute(list.get(), &context);
                textures[i] = device.LastTexture;
                buffers[i] = device.LastBuffer;
            }
            EXPECT_NE(textures[0].lock(), textures[1].lock());
            EXPECT_NE(buffers[0].lock(), buffers[1].lock());
        }
        auto checkExpired = [&](bool expired)
        {
            for (size_t i = 0; i < pins.size(); ++i)
            {
                EXPECT_EQ(pins[i].expired(), expired);
                EXPECT_EQ(textures[i].expired(), expired);
                EXPECT_EQ(buffers[i].expired(), expired);
            }
        };
        checkExpired(false);
        list->End();
        context.Submit(*list);
        checkExpired(false);
        auto next = context.GetCommandBuffer();
        checkExpired(true);

        // An ended list abandoned before submission never reached the GPU.
        std::weak_ptr<int> discarded;
        next->Begin();
        {
            RenderGraph graph(device);
            auto pin = CreateRef<int>(42);
            discarded = pin;
            graph.Retain(std::move(pin));
            graph.Compile();
            graph.Execute(next.get(), &context);
        }
        next->End();
        EXPECT_FALSE(discarded.expired());
        next.reset();
        EXPECT_TRUE(discarded.expired());
    }

    TEST(RenderGraphTests, ReverseWorkerFinish)
    {
        using List = RecordingList;
        struct Context final : HeadlessGraphicsContext
        {
            List* Primary = nullptr;
            Vector<uint32_t> Submitted;
            std::latch* SecondFinished = nullptr;
            Scope<RHI::ICommandList> CreateList() override
            {
                auto list = CreateScope<List>();
                Primary = list.get();
                return list;
            }
            RecordingGroup PrepareParallel(size_t count) override
            {
                auto parts = CreateRef<Vector<Vector<uint32_t>>>(count);
                return {
                    [this, parts](size_t lane, const RecordCommands& record)
                    {
                        List worker;
                        record(worker);
                        parts->at(lane) = std::move(worker.Draws);
                        if (lane == 1 && SecondFinished)
                            SecondFinished->count_down();
                    },
                    [this, parts]
                    {
                        for (const auto& draws : *parts)
                            Primary->Draws.insert(Primary->Draws.end(), draws.begin(), draws.end());
                    }};
            }
            RHI::QueueToken SubmitList(bool) override
            {
                Submitted = Primary->Draws;
                return {0, 1};
            }
        } context;

        TaskSystem::Init(2);
        struct Stop { ~Stop() { TaskSystem::Shutdown(); } } stop;
        const auto application = std::this_thread::get_id();
        RenderGraph graph(context.GetDevice());
        for (int mode : {0, 1, 2})
        {
            graph.Clear();
            graph.SetParallelRecording(mode != 0);
            context.Submitted.clear();
            auto pin = CreateRef<int>(42);
            std::weak_ptr<int> observed = pin;
            graph.Retain(std::move(pin));
            std::latch secondDone(1);
            context.SecondFinished = &secondDone;
            std::array<std::thread::id, 3> threads{};
            for (uint32_t i = 0; i != 3; ++i)
            {
                graph.AddPass<int>(i == 2 ? "UI" : "Draw", [i](RenderGraphBuilder& builder, int&)
                {
                    builder.SetSideEffect();
                    if (i < 2)
                        builder.AllowParallelRecording();
                }, [&, i](const RenderGraphRegistry&, const int&, RHI::ICommandList* commands)
                {
                    threads[i] = std::this_thread::get_id();
                    if (mode == 1 && i == 0 && threads[i] != application)
                        secondDone.wait();
                    if (i == 0 && mode == 2)
                        throw std::runtime_error("worker failure");
                    commands->Draw(3 * (i + 1), 1, 0, 0);
                });
            }
            graph.Compile();
            auto list = context.GetCommandBuffer();
            RenderStats stats;
            list->SetStats(stats);
            list->Begin();
            if (mode == 2)
            {
                EXPECT_THROW(graph.Execute(list.get(), &context), std::runtime_error);
                EXPECT_TRUE(secondDone.try_wait());
                EXPECT_TRUE(observed.expired());
                EXPECT_TRUE(context.Submitted.empty());
                EXPECT_THROW(list->End(), std::logic_error);
                continue;
            }
            graph.Execute(list.get(), &context);
            list->End();
            context.Submit(*list);
            EXPECT_EQ(context.Submitted, (Vector<uint32_t>{3, 6, 9}));
            EXPECT_EQ(threads[2], application);
            EXPECT_EQ(threads[0] != application, mode != 0);
            EXPECT_EQ(threads[1] != application, mode != 0);
#if !defined(OPAL_DIST)
            EXPECT_EQ(stats.GetStats().DrawCalls, 3u);
            EXPECT_EQ(stats.GetStats().VertexCount, 18u);
            EXPECT_EQ(stats.GetStats().RenderPassCount, 3u);
            EXPECT_EQ(stats.GetStats().ParallelPassCount, mode ? 2u : 0u);
#endif
        }

        // A worker-safe flag alone must not bypass a dependency or reuse the
        // failed recording. Submit two writes to the same transient in order.
        context.SecondFinished = nullptr;
        graph.Clear();
        const auto target = graph.CreateResource("Target", RHI::TextureDesc{});
        for (int i : {0, 1})
        {
            graph.AddPass<int>("Dependent", [target](RenderGraphBuilder& builder, int&)
            {
                builder.AllowParallelRecording();
                builder.SetSideEffect();
                builder.Write(target);
            }, [i, application](const RenderGraphRegistry&, const int&, RHI::ICommandList* commands)
            {
                EXPECT_EQ(std::this_thread::get_id(), application);
                commands->Draw(i + 1, 1, 0, 0);
            });
        }
        graph.Compile();
        auto list = context.GetCommandBuffer();
        list->Begin();
        graph.Execute(list.get(), &context);
        list->End();
        context.Submit(*list);
        EXPECT_EQ(context.Submitted, (Vector<uint32_t>{1, 2}));
    }

    TEST(RenderGraphTests, BatchFailureRetainsAcceptedWork)
    {
        struct RejectSecond final : HeadlessGraphicsContext
        {
            bool Compute = false;
            int Attempts = 0;
            bool SupportsCompute(uint32_t) const override { return Compute; }
            RHI::QueueToken SubmitBatch(std::span<const RHI::CommandBatch>, std::span<const RHI::QueueToken> accepted) override
            {
                ++Attempts;
                if (!accepted.empty())
                    throw std::runtime_error("injected rejection");
                return {0, 1};
            }
        } context;
        Vector<RHI::CommandBatch> batches(3);
        batches[1].NeedsCompute = true;
        for (auto& batch : batches)
            batch.Record = [](RHI::ICommandList&) {};
        EXPECT_THROW(context.Submit(batches, {}), std::logic_error);
        EXPECT_EQ(context.Attempts, 0);
        context.Compute = true;
        auto pin = CreateRef<int>(1);
        std::weak_ptr<int> observed = pin;
        EXPECT_THROW(context.Submit(batches, {pin}), std::runtime_error);
        pin.reset();
        EXPECT_EQ(context.Attempts, 2);
        EXPECT_FALSE(observed.expired());
        // A rejected request must not retire previous work. A subsequent
        // synchronized slot reuse releases the first submission's pins.
        batches[0].Waits.push_back({1, RGStage::Compute});
        EXPECT_THROW(context.Submit(batches, {}), std::invalid_argument);
        EXPECT_FALSE(observed.expired());
        batches[0].Waits.clear();
        ASSERT_EQ(context.Submit(std::span(batches).first(1), {}).size(), 1u);
        EXPECT_TRUE(observed.expired());
    }

    void ExerciseHistory(bool retry)
    {
        struct Delayed final : HeadlessGraphicsContext
        {
            QueueMapping Queues() const override { return {0, 1, 2}; }
            bool SupportsCompute(uint32_t) const override { return true; }
            Vector<uint32_t> Waits;
            uint64_t Serial = 8;
            bool RejectConsumer = false;

            RHI::QueueToken SubmitBatch(std::span<const RHI::CommandBatch> batches,
                                        std::span<const RHI::QueueToken> accepted) override
            {
                const auto& batch = batches[accepted.size()];
                Waits.clear();
                for (auto wait : batch.Waits)
                    Waits.push_back(accepted[wait.Producer].Queue);
                if (RejectConsumer && !Waits.empty())
                    throw std::runtime_error("injected consumer rejection");
                return {batch.PhysicalQueue, ++Serial};
            }
        } context;
        auto buffer = CreateRef<MockBuffer>(RHI::BufferDesc{4, RHI::BufferUsage::Storage});
        RenderGraph reader(context.GetDevice()), writer(context.GetDevice());
        auto compile = [&](RenderGraph& graph, QueueKind queue, bool write)
        {
            graph.Clear();
            const auto handle = graph.ImportResource("persistent", buffer);
            graph.AddPass<int>("access", [&](RenderGraphBuilder& builder, int&)
            {
                builder.SetSideEffect();
                builder.SetQueue(queue);
                builder.Use(handle, RGStage::Transfer, write ? RGAccess::Write : RGAccess::Read,
                            write ? RHI::ResourceState::CopyDest : RHI::ResourceState::CopySource);
            }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
            graph.Compile(context.Queues());
        };
        compile(writer, QueueKind::Graphics, true);
        EXPECT_THROW(writer.ExecuteBatches(context), std::invalid_argument);
        const auto id = buffer->History();
        RHI::ResourceHistory::Export(id, {RHI::ResourceState::CopyDest, RGStage::Transfer, RGAccess::Write, 0}, {0, 8});
        compile(reader, QueueKind::Transfer, false);
        ASSERT_EQ(reader.ExecuteBatches(context).size(), 1u);
        EXPECT_EQ(context.Waits, Vector<uint32_t>{0});
        compile(reader, QueueKind::Compute, false);
        reader.ExecuteBatches(context);
        EXPECT_GT(id->Readers.Value(2), 0u);
        EXPECT_GT(id->Readers.Value(1), 0u);
        compile(writer, QueueKind::Graphics, true);
        EXPECT_TRUE(writer.ReusedPlan());
        writer.ExecuteBatches(context);
        std::sort(context.Waits.begin(), context.Waits.end());
        EXPECT_EQ(context.Waits, (Vector<uint32_t>{1, 2}));
        EXPECT_TRUE(id->Readers.Empty());

        compile(reader, QueueKind::Compute, false);
        ASSERT_TRUE(reader.ReusedPlan());
        ASSERT_EQ(reader.ExecuteFrame(context).Tokens.size(), 1u);
        EXPECT_EQ(context.Waits, Vector<uint32_t>{0});
        if (!retry)
            return;
        writer.ExecuteBatches(context);
        context.RejectConsumer = true;
        auto pin = CreateRef<int>(42);
        std::weak_ptr<int> observed = pin;
        reader.Retain(std::move(pin));
        EXPECT_THROW(reader.ExecuteFrame(context), std::runtime_error);
        reader.Clear();
        EXPECT_FALSE(observed.expired());
        compile(reader, QueueKind::Compute, false);
        ASSERT_TRUE(id->Released);
        const auto released = id->Released->Token.Value;
        EXPECT_EQ(released, context.Serial);
        EXPECT_THROW(reader.ExecuteBatches(context), std::runtime_error);
        ASSERT_TRUE(id->Released);
        EXPECT_EQ(id->Released->Token.Value, released);
        context.RejectConsumer = false;
        const auto receipt = reader.ExecuteFrame(context);
        EXPECT_EQ(context.Waits, Vector<uint32_t>{0});
        EXPECT_FALSE(id->Released);
        EXPECT_TRUE(observed.expired());
        EXPECT_EQ(receipt.Accepted.Value(1), context.Serial);
        EXPECT_GT(receipt.Accepted.Value(0), released);
    }

    TEST(RenderGraphTests, RetryAcquire)
    {
        ExerciseHistory(true);
    }

    TEST(RenderGraphTests, CacheHitNewWriter)
    {
        ExerciseHistory(false);
    }

    TEST(RenderGraphTests, RetryAcquirePreservesReleasedExtent)
    {
        struct Context final : HeadlessGraphicsContext
        {
            QueueMapping Queues() const override { return {0, 1, 2}; }
            bool SupportsCompute(uint32_t) const override { return true; }
            uint64_t Serial = 0;
            bool Reject = true;
            Vector<RHI::Barrier> Transfers;
            RHI::QueueToken SubmitBatch(std::span<const RHI::CommandBatch> batches,
                                        std::span<const RHI::QueueToken> accepted) override
            {
                const auto& batch = batches[accepted.size()];
                if (Reject && batch.PhysicalQueue == 1)
                    throw std::runtime_error("rejected acquire");
                Vector<RHI::Barrier> transitions;
                RecordingList list;
                list.Transitions = &transitions;
                batch.Record(list);
                for (const auto& barrier : transitions)
                    if (barrier.SourceQueue != barrier.DestinationQueue)
                        Transfers.push_back(barrier);
                return {batch.PhysicalQueue, ++Serial};
            }
        } context;
        auto buffer = CreateRef<MockBuffer>(RHI::BufferDesc{16, RHI::BufferUsage::Storage});
        auto history = buffer->History();
        history->Split(4);
        RenderGraph graph(context.GetDevice());
        auto run = [&](bool produce, uint64_t count)
        {
            graph.Clear();
            const auto data = graph.ImportResource("storage", buffer, RHI::ExternalState::HostReady());
            auto execute = [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {};
            if (produce)
                graph.AddPass<int>("producer", [&](RenderGraphBuilder& b, int&) { b.WriteVersion(data, {}); }, execute);
            graph.AddPass<int>("consumer", [&](RenderGraphBuilder& b, int&)
            {
                b.SetQueue(QueueKind::Compute);
                b.WriteVersion(data, {0, count});
            }, execute);
            graph.Compile(context.Queues());
            graph.ExecuteFrame(context);
        };
        EXPECT_THROW(run(true, 16), std::runtime_error);
        ASSERT_EQ(context.Transfers.size(), 1u);
        EXPECT_TRUE(context.Transfers.front().Release);
        EXPECT_EQ(context.Transfers.front().Count, 16u);
        context.Reject = false;
        EXPECT_THROW(run(false, 8), std::logic_error);
        EXPECT_EQ(context.Serial, 1u);
        EXPECT_FALSE(history->Boundaries.contains(8));
        run(false, 16);
        ASSERT_EQ(context.Transfers.size(), 2u);
        EXPECT_FALSE(context.Transfers.back().Release);
        EXPECT_EQ(context.Transfers.back().Offset, 0u);
        EXPECT_EQ(context.Transfers.back().Count, 16u);
        EXPECT_FALSE(history->Released);
        EXPECT_FALSE(history->Boundaries.at(4).Released);
    }

    TEST(RenderGraphTests, DisjointPersistentRangesKeepSeparateOwners)
    {
        struct Context final : HeadlessGraphicsContext
        {
            QueueMapping Queues() const override { return {0, 1, 2}; }
            bool SupportsCompute(uint32_t) const override { return true; }
            uint64_t Serial = 0;
            RHI::QueueToken SubmitBatch(std::span<const RHI::CommandBatch> batches,
                                        std::span<const RHI::QueueToken> accepted) override
            {
                const auto& batch = batches[accepted.size()];
                EXPECT_TRUE(batch.Waits.empty());
                return {batch.PhysicalQueue, ++Serial};
            }
        } context;
        auto buffer = CreateRef<MockBuffer>(RHI::BufferDesc{16, RHI::BufferUsage::Storage});
        RenderGraph graph(context.GetDevice());
        const auto data = graph.ImportResource("storage", buffer, RHI::ExternalState::HostReady());
        auto execute = [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {};
        graph.AddPass<int>("first", [&](RenderGraphBuilder& b, int&) { b.WriteVersion(data, {0, 8}); }, execute);
        graph.AddPass<int>("second", [&](RenderGraphBuilder& b, int&)
        {
            b.SetQueue(QueueKind::Compute);
            b.WriteVersion(data, {8, 8});
        }, execute);
        graph.Compile(context.Queues());
        for (unsigned i = 0; i < 2; ++i)
        {
            const auto receipt = graph.ExecuteFrame(context);
            EXPECT_EQ(buffer->History()->Writer.Value, receipt.Accepted.Value(0));
            EXPECT_EQ(buffer->History()->Boundaries.at(8).Writer.Value, receipt.Accepted.Value(1));
            EXPECT_EQ(context.Serial, 2 * (i + 1));
        }
    }

    TEST(RenderGraphTests, InvalidExternalStateNeverReleasesOwnership)
    {
        struct Tracking final : HeadlessGraphicsContext
        {
            int Submissions = 0;
            int Flushes = 0;
            QueueMapping Queues() const override { return {0, 1, 2}; }
            void FlushUploads() override { ++Flushes; }
            RHI::QueueToken SubmitBatch(std::span<const RHI::CommandBatch> batches,
                                        std::span<const RHI::QueueToken> accepted) override
            {
                ++Submissions;
                return {batches[accepted.size()].PhysicalQueue, static_cast<uint64_t>(Submissions)};
            }
        } context;
        auto reject = [&](auto allocation, RHI::AccessState access)
        {
            RenderGraph graph(context.GetDevice());
            const auto handle = graph.ImportResource("external", allocation, RHI::ExternalState{access, {}});
            graph.AddPass<int>("consume", [&](RenderGraphBuilder& builder, int&)
            {
                builder.SetQueue(QueueKind::Transfer);
                builder.Use(handle, RGStage::Transfer, RGAccess::Write, RHI::ResourceState::CopyDest);
                builder.SetSideEffect();
            }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
            graph.Compile(context.Queues());
            EXPECT_THROW(graph.ExecuteBatches(context), std::invalid_argument);
            const auto history = allocation->History();
            EXPECT_FALSE(history->Last);
            EXPECT_FALSE(history->Released);
            EXPECT_TRUE(history->Readers.Empty());
            EXPECT_EQ(history->Writer.Value, 0u);
            EXPECT_EQ(context.Submissions, 0);
            EXPECT_EQ(context.Flushes, 0);
        };
        using State = RHI::ResourceState;
        auto storage = [] { return CreateRef<MockBuffer>(RHI::BufferDesc{4, RHI::BufferUsage::Storage}); };
        reject(storage(), {State::CopyDest, RGStage::Fragment, RGAccess::Write, 0});
        reject(storage(), {State::CopyDest, RGStage::Transfer, RGAccess::Read, 0});
        reject(storage(), {State::RenderTarget, RGStage::ColorOutput, RGAccess::Write, 0});
        reject(storage(), {State::IndexBuffer, RGStage::VertexInput, RGAccess::Read, 0});
        reject(storage(), {State::ShaderResource, RGStage::Fragment, RGAccess::Read, 1});
        reject(storage(), {State::UnorderedAccess, RGStage::Compute, static_cast<RGAccess>(255), 0});
        reject(CreateRef<MockTexture>(RHI::TextureDesc{}), {State::IndexBuffer, RGStage::VertexInput, RGAccess::Read, 0});
        reject(CreateRef<MockTexture>(RHI::TextureDesc{}), {State::DepthStencilWrite, RGStage::DepthStencil, RGAccess::Write, 0});
    }

    TEST(RenderGraphTests, RejectUnsubmittedReadiness)
    {
        HeadlessGraphicsContext context;
        RenderGraph graph(context.GetDevice());
        auto buffer = CreateRef<MockBuffer>(RHI::BufferDesc{4, RHI::BufferUsage::Storage});
        RHI::ExternalState initial{{RHI::ResourceState::CopyDest, RGStage::Transfer, RGAccess::Write, 0}, {0, 17}};
        auto data = graph.ImportResource("unpublished", buffer, initial);
        graph.AddPass<int>("copy", [&](RenderGraphBuilder& builder, int&)
        {
            builder.Use(data, RGStage::Transfer, RGAccess::Read, RHI::ResourceState::CopySource);
            builder.SetSideEffect();
        }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
        graph.Compile();
        EXPECT_THROW(graph.ExecuteBatches(context), std::invalid_argument);
        EXPECT_FALSE(buffer->History()->Last);
    }

    TEST(RenderGraphTests, PersistentViewportReusesOnlyCompletedGraphicsSlots)
    {
        struct Context final : HeadlessGraphicsContext
        {
            MockTexture DrawableImage{RHI::TextureDesc{}};
            std::optional<uint32_t> Completed{0};
            uint64_t Serial = 0;
            RHI::ITexture* AcquireImage() override { return &DrawableImage; }
            std::optional<uint32_t> CompletedFrameSlot() const override { return Completed; }
            QueueMapping Queues() const override { return {0, 1, 2}; }
            RHI::QueueToken SubmitBatch(std::span<const RHI::CommandBatch> batches,
                                        std::span<const RHI::QueueToken> accepted) override
            {
                return {batches[accepted.size()].PhysicalQueue, ++Serial};
            }
        } context;
        auto& device = static_cast<MockGraphicsDevice&>(context.GetDevice());
        RenderGraph graph(device);
        auto viewport = CreateRef<MockTexture>(RHI::TextureDesc{});
        auto execute = [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {};
        auto run = [&](bool present, bool transfer)
        {
            graph.Clear();
            auto lease = present ? context.Acquire() : std::nullopt;
            auto target = graph.ImportResource("viewport", viewport, RHI::ExternalState::HostReady());
            auto scratch = graph.CreateResource("scratch", RHI::TextureDesc{});
            graph.AddPass<int>("clear", [&](RenderGraphBuilder& builder, int&)
            {
                RGAttachmentInfo color;
                color.Handle = scratch;
                color.LoadOp = RHI::LoadOp::Clear;
                builder.Write(color);
            }, execute);
            graph.AddPass<int>("scene", [&](RenderGraphBuilder& builder, int&)
            {
                builder.Read(scratch);
                RGAttachmentInfo color;
                color.Handle = target;
                color.LoadOp = RHI::LoadOp::Clear;
                builder.Write(color);
                builder.SetRoot(RGRoot::Export);
            }, execute);
            if (transfer)
            {
                graph.AddPass<int>("copy", [&](RenderGraphBuilder& builder, int&)
                {
                    builder.SetQueue(QueueKind::Transfer);
                    builder.Use(scratch, RGStage::Transfer, RGAccess::Read, RHI::ResourceState::CopySource);
                    builder.SetSideEffect();
                }, execute);
            }
            graph.Compile(context.Queues());
            graph.ExecuteFrame(context);
            if (lease)
                context.Present(std::move(*lease));
            return device.TextureCreationCount;
        };
        EXPECT_EQ(run(true, false), 1u);
        EXPECT_EQ(run(true, false), 1u);
        EXPECT_EQ(run(false, false), 2u);
        context.Completed.reset();
        EXPECT_EQ(run(true, false), 3u);
        context.Completed = 0;
        EXPECT_EQ(run(true, true), 4u);
        EXPECT_EQ(run(true, false), 4u);
    }

    TEST(RenderGraphTests, SceneSamplingAfterReadback)
    {
        struct Context final : HeadlessGraphicsContext
        {
            uint64_t Serial = 0;
            RHI::QueueToken SubmitBatch(std::span<const RHI::CommandBatch> batches,
                                        std::span<const RHI::QueueToken> accepted) override
            {
                return {batches[accepted.size()].PhysicalQueue, ++Serial};
            }
        } context;
        RHI::TextureDesc desc;
        desc.Width = desc.Height = 4;
        desc.PixelFormat = RHI::Format::R8G8B8A8_UNORM;
        desc.Usage = RHI::TextureUsage::Sampled | RHI::TextureUsage::TransferSource;
        auto image = CreateRef<MockTexture>(desc);
        auto execute = [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {};
        auto transfer = [&](RenderGraph& graph, const Ref<RHI::ITexture>& texture)
        {
            const auto data = graph.ImportResource("readback", texture, RHI::ExternalState::HostReady());
            graph.AddPass<int>("copy", [&](RenderGraphBuilder& builder, int&)
            {
                builder.SetQueue(QueueKind::Transfer);
                builder.SetRoot(RGRoot::Export);
                builder.Use(data, RGStage::Transfer, RGAccess::Read, RHI::ResourceState::CopySource);
            }, execute);
        };
        RenderGraph prior(context.GetDevice());
        transfer(prior, image);
        prior.Compile(context.Queues());
        prior.ExecuteFrame(context);
        ASSERT_TRUE(image->History()->Last);
        EXPECT_EQ(image->History()->Last->Layout, RHI::ResourceState::CopySource);

        RenderGraph graph(context.GetDevice());
        transfer(graph, CreateRef<MockTexture>(desc));
        auto& device = context.GetDevice();
        desc.Usage = RHI::TextureUsage::ColorAttachment;
        auto output = graph.CreateResource("scene", desc);
        SceneRenderer renderer(device);
        RHI::MaterialTable table(0);
        SceneView view;
        view.Draws.push_back({glm::mat4(1.0f), MaterialData{}});
        view.Draws.back().AlbedoMaps = table.Pin(table.Publish({image}, 0));
        auto vertices = device.CreateBuffer({64, RHI::BufferUsage::Vertex}, {});
        ASSERT_TRUE(renderer.AddPass(graph, output, view, vertices, 3, 0, true));
        graph.Compile(context.Queues());
        graph.ExecuteFrame(context);
        EXPECT_EQ(image->History()->Last->Layout, RHI::ResourceState::ShaderResource);
    }

    TEST(RenderGraphTests, ResourceHistoryIsPerAllocation)
    {
        alignas(MockBuffer) std::byte bytes[sizeof(MockBuffer)];
        auto* buffer = new (bytes) MockBuffer({4, RHI::BufferUsage::Storage});
        const auto old = buffer->History();
        RHI::ResourceHistory::Export(old, {RHI::ResourceState::CopyDest, RGStage::Transfer, RGAccess::Write, 0}, {0, 2});
        std::destroy_at(buffer);
        buffer = new (bytes) MockBuffer({4, RHI::BufferUsage::Storage});
        EXPECT_NE(old, buffer->History());
        EXPECT_FALSE(buffer->History()->Last);
        std::destroy_at(buffer);
    }

    TEST(RenderGraphTests, Overwrite)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        const auto color = graph.CreateResource("Color", RHI::TextureDesc{});
        const auto execute = [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {};
        ResourceVersion latest;
        graph.AddPass<int>("Unused", [&](RenderGraphBuilder& b, int&) { b.Write(color); }, execute);
        graph.AddPass<int>("Replace", [&](RenderGraphBuilder& b, int&) { latest = b.WriteVersion(color, {}); }, execute);
        graph.AddPass<int>("Load", [&](RenderGraphBuilder& b, int&)
        {
            RGAttachmentInfo output;
            output.Handle = latest.Resource;
            output.LoadOp = RHI::LoadOp::Load;
            b.Write(output);
            b.SetSideEffect();
        }, execute);
        graph.Compile();
        ExpectOrder(graph.GetPlan().Passes, {"Replace", "Load"});
        EXPECT_GT(graph.GetPlan().Submissions.AdjacencyAllocations, 0u);
    }

    TEST(RenderGraphTests, Roots)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        const auto data = graph.CreateResource("Data", RHI::BufferDesc{16, RHI::BufferUsage::Storage});
        for (auto root : {RGRoot::Export, RGRoot::Effect, RGRoot::Readback, RGRoot::Presentation})
            graph.AddPass<int>("Root", [&](RenderGraphBuilder& b, int&)
            {
                b.WriteVersion(data, {});
                b.SetRoot(root);
            }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
        graph.Compile();
        ASSERT_EQ(graph.GetPlan().Passes.size(), 4u);
    }

    TEST(RenderGraphTests, RejectsMixedVersionAndWholeReads)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        const auto data = graph.CreateResource("Data", RHI::BufferDesc{16, RHI::BufferUsage::Storage});
        const auto execute = [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {};
        ResourceVersion first;
        graph.AddPass<int>("First", [&](RenderGraphBuilder& b, int&) { first = b.WriteVersion(data, {0, 8}); }, execute);
        graph.AddPass<int>("Second", [&](RenderGraphBuilder& b, int&) { b.WriteVersion(data, {8, 8}); }, execute);
        graph.AddPass<int>("Consume", [&](RenderGraphBuilder& b, int&)
        {
            b.Read(data);
            b.ReadVersion(first, {0, 8});
        }, execute);
        EXPECT_THROW(graph.Compile(), std::invalid_argument);
    }

    TEST(RenderGraphTests, PartialOverwrite)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        const auto data = graph.CreateResource("Data", RHI::BufferDesc{16, RHI::BufferUsage::Storage});
        const auto execute = [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {};
        ResourceVersion first;
        graph.AddPass<int>("First", [&](RenderGraphBuilder& b, int&) { first = b.WriteVersion(data, {0, 8}); }, execute);
        graph.AddPass<int>("Second", [&](RenderGraphBuilder& b, int&) { b.WriteVersion(data, {8, 8}); }, execute);
        graph.AddPass<int>("Read", [&](RenderGraphBuilder& b, int&) { b.ReadVersion(first, {0, 8}); }, execute);
        graph.AddPass<int>("Both", [&](RenderGraphBuilder& b, int&) { b.Read(data); }, execute);
        graph.Compile();
        ExpectOrder(graph.GetPlan().Passes, {"First", "Second", "Read", "Both"});
        EXPECT_TRUE(graph.GetPlan().Submissions.Batches[1].Predecessors.empty());
        EXPECT_EQ(graph.GetPlan().Submissions.Batches[3].Predecessors, (Vector<size_t>{0, 1}));
    }

    void ExpectVersionError(UseRange range, bool overwrite, const char* reason)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        const auto data = graph.CreateResource("Pixels", RHI::BufferDesc{16, RHI::BufferUsage::Storage});
        const auto execute = [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {};
        ResourceVersion first;
        graph.AddPass<int>("Produce", [&](RenderGraphBuilder& b, int&) { first = b.WriteVersion(data, {0, 8}); }, execute);
        if (overwrite)
            graph.AddPass<int>("Overwrite", [&](RenderGraphBuilder& b, int&) { b.Write(data); b.SetSideEffect(); }, execute);
        graph.AddPass<int>("Consume", [&](RenderGraphBuilder& b, int&) { b.ReadVersion(first, range); }, execute);
        try
        {
            graph.Compile();
            FAIL() << "Expected compilation failure";
        }
        catch (const std::invalid_argument& error)
        {
            const std::string message = error.what();
            EXPECT_NE(message.find("Consume"), std::string::npos);
            EXPECT_NE(message.find("Pixels"), std::string::npos);
            EXPECT_NE(message.find(reason), std::string::npos);
        }
    }

    TEST(RenderGraphTests, InvalidRange)
    {
        ExpectVersionError({15, 2}, false, "range");
        ExpectVersionError({1, 0}, false, "range");
    }

    TEST(RenderGraphTests, VersionRangeInvalidatesCache)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        auto record = [&](UseRange range)
        {
            graph.Clear();
            const auto color = graph.CreateResource("Color", RHI::TextureDesc{});
            graph.AddPass<int>("WriteMip", [&](RenderGraphBuilder& builder, int&)
            {
                builder.WriteVersion(color, range);
            }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
            graph.Compile();
        };
        record({0, 1});
        record({0, 1});
        EXPECT_TRUE(graph.ReusedPlan());
        EXPECT_THROW(record({1, 1}), std::invalid_argument);
    }

    TEST(RenderGraphTests, RejectsUninitializedLegacyReads)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        const auto data = graph.CreateResource("Data", RHI::BufferDesc{16, RHI::BufferUsage::Storage});
        graph.AddPass<int>("Read", [&](RenderGraphBuilder& builder, int&) { builder.Read(data); },
            [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
        EXPECT_THROW(graph.Compile(), std::invalid_argument);
    }

    TEST(RenderGraphTests, Cycle)
    {
        ExpectVersionError({0, 8}, true, "cycle");
    }

    static CompiledRenderGraph ClearPair(RGRoot firstRoot = RGRoot::None)
    {
        RGExecutionPlan frame;
        for (uint32_t id : {0u, 1u})
        {
            auto& resource = frame.Resources.emplace_back();
            resource.Handle = {id};
            resource.Type = RGResourceType::Texture;
            resource.TextureDesc.Usage = RHI::TextureUsage::ColorAttachment;
            auto& pass = frame.Passes.emplace_back(MakePass(id ? "Green" : "Red"));
            if (!id)
                pass.Root = firstRoot;
            pass.HasSideEffects = true;
            RGAttachmentInfo clear;
            clear.Handle = {id};
            pass.Writes.push_back(clear);
        }
        GraphPlanCache cache;
        GraphTimings timings;
        bool hit = false;
        return *cache.Resolve(frame, {}, 0, timings, hit).Plan;
    }

    TEST(TransientPlanTests, AliasChainFollowsFirstUseRegardlessOfHandleOrder)
    {
        auto graph = ClearPair();
        graph.Attachments.push_back(graph.Attachments.front());
        graph.Lifetimes = {{1, 1}, {2, 2}, {0, 0}};
        auto third = graph.Submissions.Batches.front();
        graph.Submissions.Batches.push_back(third);
        auto& batches = graph.Submissions.Batches;
        batches[0].Uses.front().Resource = {2};
        batches[1].Uses.front().Resource = {0};
        batches[2].Uses.front().Resource = {1};
        const auto plan = PlanRegions(graph, {true});
        ASSERT_EQ(plan.Aliases.size(), 2u);
        EXPECT_EQ(plan.Aliases[0].Previous.ID, 2u);
        EXPECT_EQ(plan.Aliases[0].Next.ID, 0u);
        EXPECT_EQ(plan.Aliases[1].Previous.ID, 0u);
        EXPECT_EQ(plan.Aliases[1].Next.ID, 1u);
    }

    TEST(TransientPlanTests, Overlap)
    {
        auto graph = ClearPair();
        graph.Submissions.Batches.at(1).PhysicalQueue = 1;
        EXPECT_TRUE(PlanRegions(graph, {true}).Aliases.empty());
        graph.Submissions.Batches.at(1).PhysicalQueue = 0;
        graph.Lifetimes.at(0).second = 1;
        graph.Submissions.Batches.at(1).Uses.push_back(graph.Submissions.Batches.front().Uses.front());
        EXPECT_TRUE(PlanRegions(graph, {true}).Aliases.empty());
    }

    TEST(TransientPlanTests, OrderedReuse)
    {
        auto graph = ClearPair();
        EXPECT_TRUE(PlanRegions(graph, {}).Aliases.empty());
        EXPECT_TRUE(PlanRegions(ClearPair(RGRoot::Export), {true}).Aliases.empty());
        EXPECT_TRUE(PlanRegions(ClearPair(RGRoot::Readback), {true}).Aliases.empty());
        auto plan = PlanRegions(graph, {true});
        ASSERT_EQ(plan.Aliases.size(), 1u);
        EXPECT_EQ(plan.Aliases.front().Previous.ID, 0u);
        EXPECT_EQ(plan.Aliases.front().Next.ID, 1u);
        graph.Attachments.at(1).Width++;
        EXPECT_TRUE(PlanRegions(graph, {true}).Aliases.empty());
    }

    TEST(TransientPlanTests, RejectLoad)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        auto handle = graph.CreateResource("Uninitialized", RHI::TextureDesc{});
        graph.AddPass<int>("Load", [=](RenderGraphBuilder& builder, int&)
        {
            RGAttachmentInfo output;
            output.Handle = handle;
            output.LoadOp = RHI::LoadOp::Load;
            builder.Write(output);
            builder.SetSideEffect();
        }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
        EXPECT_THROW(graph.Compile(), std::invalid_argument);
    }

    TEST(RenderGraphTests, MissingProducer)
    {
        ExpectVersionError({8, 8}, false, "producer");
    }

    TEST(RenderGraphTests, QueueHazards)
    {
        MockGraphicsDevice device;
        HeadlessGraphicsContext context;
        RenderGraph graph(device);
        bool executed = false;
        auto record = [&](QueueMapping queues, QueueKind consumer, RGStage stage)
        {
            graph.Clear();
            auto data = graph.CreateResource("Data", RHI::BufferDesc{16, RHI::BufferUsage::Storage});
            auto add = [&](const char* name, QueueKind queue, RGStage useStage, RGAccess access, RHI::ResourceState state)
            {
                graph.AddPass<int>(name, [&](RenderGraphBuilder& builder, int&)
                {
                    builder.SetQueue(queue);
                    builder.Use(data, useStage, access, state);
                    builder.SetSideEffect();
                }, [&](const RenderGraphRegistry&, const int&, RHI::ICommandList*) { executed = true; });
            };
            add("Upload", QueueKind::Transfer, RGStage::Transfer, RGAccess::Write, RHI::ResourceState::CopyDest);
            add("Modify", QueueKind::Compute, RGStage::Compute, RGAccess::ReadWrite, RHI::ResourceState::UnorderedAccess);
            add("Consume", consumer, stage, RGAccess::Read, RHI::ResourceState::UnorderedAccess);
            add("Overwrite", QueueKind::Graphics, RGStage::Fragment, RGAccess::Write, RHI::ResourceState::UnorderedAccess);
            graph.Compile(queues);
            return graph.ReusedPlan();
        };

        const QueueMapping distinct{0, 1, 2};
        EXPECT_FALSE(record(distinct, QueueKind::Graphics, RGStage::Fragment));
        EXPECT_TRUE(record(distinct, QueueKind::Graphics, RGStage::Fragment));
        const auto& plan = graph.GetPlan();
        const auto& batches = plan.Submissions.Batches;
        ASSERT_EQ(batches.size(), 4u);
        ExpectOrder(plan.Passes, {"Upload", "Modify", "Consume", "Overwrite"});
        for (size_t i = 1; i <= 2; ++i)
        {
            EXPECT_EQ(batches[i].Predecessors, Vector<size_t>{i - 1});
            ASSERT_EQ(batches[i].Waits.size(), 1u);
            EXPECT_EQ(batches[i].Waits.front().Producer, i - 1);
            ASSERT_EQ(batches[i - 1].Releases.size(), 1u);
            ASSERT_EQ(plan.Passes[i].Barriers.size(), 1u);
            EXPECT_EQ(plan.Passes[i].Barriers.front().SourceQueue, batches[i - 1].PhysicalQueue);
            EXPECT_EQ(batches[i - 1].Releases.front().DestinationQueue, batches[i].PhysicalQueue);
        }
        EXPECT_EQ(batches[2].Waits.front().Stages, RGStage::Fragment);
        ASSERT_EQ(plan.Passes[3].Barriers.size(), 1u);
        const auto& overwrite = plan.Passes[3].Barriers.front();
        EXPECT_EQ(overwrite.Before, overwrite.After);
        EXPECT_EQ(overwrite.SourceAccess, RGAccess::Read);
        EXPECT_EQ(overwrite.DestinationAccess, RGAccess::Write);
        EXPECT_TRUE(batches[3].Waits.empty());
        EXPECT_THROW(graph.Execute(nullptr, &context), std::logic_error);
        EXPECT_FALSE(executed);

        EXPECT_FALSE(record(distinct, QueueKind::Graphics, RGStage::Vertex));
        EXPECT_FALSE(record({}, QueueKind::Graphics, RGStage::Vertex));
        for (const auto& batch : batches)
        {
            EXPECT_TRUE(batch.Waits.empty());
            EXPECT_TRUE(batch.Releases.empty());
        }
        EXPECT_FALSE(record({}, QueueKind::Graphics, RGStage::Compute));
        EXPECT_FALSE(record({}, QueueKind::Compute, RGStage::Compute));
        EXPECT_THROW(record({}, QueueKind::Transfer, RGStage::Fragment), std::invalid_argument);
    }

    TEST(RenderGraphTests, RejectsIncompatibleBufferUsesBeforeCulling)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        const RHI::BufferDesc desc{16, RHI::BufferUsage::Vertex};
        MockBuffer external(desc);
        auto compile = [&](bool imported, RGStage stage, RGAccess access, RHI::ResourceState state)
        {
            graph.Clear();
            const auto buffer = imported ? graph.ImportResource("External", &external) : graph.CreateResource("Local", desc);
            if (!imported && access == RGAccess::Read)
                graph.AddPass<int>("InitializeVertex", [&](RenderGraphBuilder& builder, int&)
                {
                    builder.Use(buffer, RGStage::Transfer, RGAccess::Write, RHI::ResourceState::CopyDest);
                }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
            graph.AddPass<int>("CheckUsage", [&](RenderGraphBuilder& builder, int&)
            {
                if (stage == RGStage::Compute)
                    builder.SetQueue(QueueKind::Compute);
                builder.Use(buffer, stage, access, state);
            }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
            graph.Compile();
        };
        for (bool imported : {false, true})
        {
            EXPECT_THROW(compile(imported, RGStage::Compute, RGAccess::Write, RHI::ResourceState::UnorderedAccess), std::invalid_argument);
            EXPECT_THROW(compile(imported, RGStage::VertexInput, RGAccess::Read, RHI::ResourceState::IndexBuffer), std::invalid_argument);
            EXPECT_THROW(compile(imported, RGStage::Transfer, RGAccess::Read, RHI::ResourceState::CopySource), std::invalid_argument);
            EXPECT_NO_THROW(compile(imported, RGStage::VertexInput, RGAccess::Read, RHI::ResourceState::VertexAndConstantBuffer));
            EXPECT_NO_THROW(compile(imported, RGStage::Transfer, RGAccess::Write, RHI::ResourceState::CopyDest));
        }
    }

    TEST(RenderGraphTests, RejectsUnsupportedStagesBeforeRecording)
    {
        MockGraphicsDevice device;
        HeadlessGraphicsContext context;
        RenderGraph graph(device);
        const auto buffer = graph.CreateResource("Storage", RHI::BufferDesc{16, RHI::BufferUsage::Storage});
        graph.AddPass<int>("Initialize", [&](RenderGraphBuilder& builder, int&)
        {
            builder.Write(buffer);
        }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
        graph.AddPass<int>("ImplicitGraphics", [&](RenderGraphBuilder& builder, int&)
        {
            builder.Use(buffer, RGStage::Compute, RGAccess::Read, RHI::ResourceState::ShaderResource);
        }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) { FAIL() << "Unexpected execution"; });
        graph.Compile();
        EXPECT_THROW(graph.Execute(nullptr, &context), std::logic_error);
        EXPECT_THROW(graph.Compile({RHI::CompletionSet::Capacity, 0, 0}), std::invalid_argument);
        EXPECT_THROW(graph.Execute(nullptr, &context), std::logic_error);
    }

    TEST(RenderGraphTests, QueueReaderScopes)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        const auto buffer = graph.CreateResource("Storage", RHI::BufferDesc{16, RHI::BufferUsage::Storage});
        auto add = [&](QueueKind queue, RGStage stage, RGAccess access)
        {
            graph.AddPass<int>("Access", [&](RenderGraphBuilder& builder, int&)
            {
                builder.SetQueue(queue);
                builder.Use(buffer, stage, access, RHI::ResourceState::UnorderedAccess);
                builder.SetSideEffect();
            }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
        };
        add(QueueKind::Compute, RGStage::Compute, RGAccess::Write);
        add(QueueKind::Graphics, RGStage::Fragment, RGAccess::Read);
        add(QueueKind::Graphics, RGStage::Vertex, RGAccess::Read);
        add(QueueKind::Compute, RGStage::Compute, RGAccess::Read);
        graph.Compile({0, 1, 2});
        const auto& plan = graph.GetPlan();
        const auto& batches = plan.Submissions.Batches;
        ASSERT_EQ(batches.size(), 4u);
        const auto readers = RGStage::Fragment | RGStage::Vertex;
        ASSERT_EQ(batches[0].Releases.size(), 1u);
        EXPECT_EQ(batches[0].Releases.front().DestinationStages, readers);
        ASSERT_EQ(batches[1].Waits.size(), 1u);
        EXPECT_EQ(batches[1].Waits.front().Stages, readers);
        ASSERT_EQ(plan.Passes[1].Barriers.size(), 1u);
        EXPECT_EQ(plan.Passes[1].Barriers.front().DestinationStages, readers);
        EXPECT_TRUE(plan.Passes[2].Barriers.empty());
        ASSERT_EQ(batches[2].Releases.size(), 1u);
        EXPECT_EQ(batches[2].Releases.front().SourceStages, readers);
        ASSERT_EQ(batches[3].Waits.size(), 1u);
        EXPECT_EQ(batches[3].Waits.front().Producer, 2u);
    }

	TEST(RenderGraphTests, PreservesIndependentPassOrder)
	{
		Vector<RGPassNode> passes;
		passes.push_back(MakePass("First"));
		passes.push_back(MakePass("Second"));
		passes.push_back(MakePass("Third"));

		ASSERT_TRUE(RenderGraphAlgorithms::SortPasses(passes));
		ExpectOrder(passes, {"First", "Second", "Third"});
	}

    TEST(RenderGraphTests, AlternatingAB)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        int calls = 0;
        for (int i = 0; i < 4; ++i)
        {
            graph.Clear();
            graph.AddPass<StatefulTestPass>("Base", calls);
            if (i % 2)
                graph.AddPass<StatefulTestPass>("Dynamic", calls);
            graph.Compile();
            EXPECT_EQ(graph.ReusedPlan(), i >= 2);
            EXPECT_EQ(graph.GetPlan().Passes.size(), 1u + i % 2);
        }
    }

    TEST(RenderGraphTests, HashCollision)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device, [](const Vector<uint64_t>&) -> size_t { return 0; });
        int calls = 0;
        for (int i = 0; i < 3; ++i)
        {
            graph.Clear();
            graph.AddPass<StatefulTestPass>("Base", calls);
            graph.Compile({static_cast<uint32_t>(i % 2), 0, 0});
            EXPECT_EQ(graph.ReusedPlan(), i == 2);
            EXPECT_EQ(graph.GetPlan().Submissions.Batches.at(0).PhysicalQueue, i % 2);
        }
    }

    TEST(RenderGraphTests, EvictedPlanStaysPinnedUntilInstanceRelease)
    {
        GraphPlanCache cache;
        bool hit = false;
        GraphTimings timings;
        auto record = [&](uint64_t epoch)
        {
            RGExecutionPlan frame;
            frame.Passes.push_back(MakePass("Base"));
            return cache.Resolve(frame, {}, epoch, timings, hit);
        };
        auto first = record(0);
        std::weak_ptr<const CompiledRenderGraph> pinned = first.Plan;
        for (uint64_t epoch = 1; epoch <= 8; ++epoch)
            record(epoch);
        auto replacement = record(0);
        EXPECT_FALSE(hit);
        EXPECT_NE(first.Plan, replacement.Plan);
        ASSERT_EQ(first.Plan->Passes.size(), 1u);
        first = {};
        EXPECT_TRUE(pinned.expired());
        record(0);
        EXPECT_TRUE(hit);
        EXPECT_EQ(timings.Compilation, 0.f);
    }

    TEST(RenderGraphTests, Resize)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        for (uint32_t i = 0; i < 3; ++i)
        {
            graph.Clear();
            RHI::TextureDesc desc;
            desc.Width = i ? 128 : 64;
            graph.CreateResource("Output", desc);
            graph.Compile({}, i == 2 ? 1 : 0);
            EXPECT_FALSE(graph.ReusedPlan());
        }
    }

    TEST(RenderGraphTests, Rebind)
    {
        MockGraphicsDevice device;
        RenderGraph graph(device);
        MockTexture first(RHI::TextureDesc{}), second(RHI::TextureDesc{});
        int calls = 0;
        for (auto* texture : {&first, &second})
        {
            graph.Clear();
            auto color = graph.ImportResource("Scene", texture);
            graph.AddPass<int>("Draw", [&](RenderGraphBuilder& builder, int&)
            {
                RGAttachmentInfo info;
                info.Handle = color;
                info.ClearColor[0] = texture == &first ? 0.f : 1.f;
                builder.Write(info);
            }, [texture, &first, &calls](const RenderGraphRegistry&, const int&, RHI::ICommandList*)
            {
                calls += texture == &first ? 1 : 2;
            });
            graph.Compile();
            EXPECT_EQ(graph.ReusedPlan(), texture == &second);
            EXPECT_EQ(graph.GetPlan().Resources.at(0).ExternalTexture, texture);
            const auto& pass = graph.GetPlan().Passes.at(0);
            EXPECT_EQ(pass.Writes.at(0).ClearColor[0], texture == &first ? 0.f : 1.f);
            pass.Execute(RenderGraphRegistry{}, nullptr);
        }
        EXPECT_EQ(calls, 3);
    }

	TEST(RenderGraphTests, ReusesOnlyLayoutAndRefreshesImportsAndCallbacks)
	{
		MockGraphicsDevice device;
		RenderGraph graph(device);
		HeadlessGraphicsContext context;
		RHI::TextureDesc desc;
		MockTexture first(desc), second(desc);
		desc.Width = 256;
		MockTexture resized(desc);
		int a = 0, b = 0;
		auto record = [&](MockTexture& texture, int& executions, bool extra)
		{
			graph.Clear();
			graph.ImportResource("Scene", &texture);
			graph.AddPass<StatefulTestPass>("Stateful", executions);
			if (extra)
				graph.AddPass<StatefulTestPass>("Extra", executions);
			graph.Compile();
			EXPECT_EQ(graph.GetPlan().Resources.front().ExternalTexture, &texture);
			graph.Execute(nullptr, &context);
			return graph.ReusedPlan();
		};
		EXPECT_FALSE(record(first, a, false));
		EXPECT_TRUE(record(second, b, false));
		EXPECT_EQ(a, 1);
		EXPECT_EQ(b, 1);
		EXPECT_FALSE(record(resized, b, false));
		EXPECT_FALSE(record(resized, b, true));
		EXPECT_TRUE(record(resized, b, true));
		EXPECT_EQ(b, 6);
	}

	TEST(RenderGraphTests, AttachmentLoadInvalidatesCachedCullingAndLifetimes)
	{
		MockGraphicsDevice device;
		RenderGraph graph(device);
		auto record = [&](RHI::LoadOp load)
		{
			graph.Clear();
			auto color = graph.CreateResource("Color", RHI::TextureDesc{});
			auto execute = [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {};
			graph.AddPass<int>("First", [&](RenderGraphBuilder& builder, int&)
							   { builder.Write(color); }, execute);
			graph.AddPass<int>("Second", [&](RenderGraphBuilder& builder, int&)
							   {
                RGAttachmentInfo info;
                info.Handle = color;
                info.LoadOp = load;
                builder.Write(info);
                builder.SetSideEffect(); }, execute);
			graph.Compile();
			return graph.GetPlan().Passes.size();
		};
		EXPECT_EQ(record(RHI::LoadOp::Clear), 1u);
		EXPECT_EQ(record(RHI::LoadOp::Clear), 1u);
		EXPECT_TRUE(graph.ReusedPlan());
		EXPECT_EQ(record(RHI::LoadOp::Load), 2u);
		EXPECT_FALSE(graph.ReusedPlan());
		EXPECT_EQ(record(RHI::LoadOp::Load), 2u);
		EXPECT_TRUE(graph.ReusedPlan());
		EXPECT_EQ(graph.GetPlan().Resources.front().LastPassIndex, 1);
		ASSERT_EQ(graph.GetPlan().Releases.size(), 2u);
		EXPECT_EQ(graph.GetPlan().Releases.back().size(), 1u);
	}

	TEST(RenderGraphTests, ExecutesClassBasedPasses)
	{
		MockGraphicsDevice device;
		HeadlessGraphicsContext context;
		RenderGraph graph(device);
		int executions = 0;

		graph.AddPass<StatefulTestPass>("Stateful", executions);
		graph.Compile();
		graph.Execute(nullptr, &context);

		EXPECT_EQ(executions, 1);
	}

	class LegacyGraphicsContext final : public HeadlessGraphicsContext
	{
	public:
		std::optional<uint32_t> CompletedFrameSlot() const override
		{
			return RHI::IGraphicsContext::CompletedFrameSlot();
		}
	};

	static_assert(!std::is_abstract_v<LegacyGraphicsContext>);

	TEST(RenderGraphTests, LegacyContextCanOmitOptionalCompletedFrameSlot)
	{
		LegacyGraphicsContext context;
		EXPECT_EQ(context.CompletedFrameSlot(), std::nullopt);
	}

	TEST(SceneRendererTests, ReportsMaterialBufferAllocationFailure)
	{
		MockGraphicsDevice device;
		RenderGraph graph(device);
		RHI::TextureDesc targetDesc;
		MockTexture target(targetDesc);
		auto output = graph.ImportResource("Output", &target);
		RHI::BufferDesc vertexDesc;
		vertexDesc.Size = 64;
		vertexDesc.Usage = RHI::BufferUsage::Vertex;
		auto vertices = device.CreateBuffer(vertexDesc, {});
		SceneView view;
		view.Draws.push_back({glm::mat4(1.0f), MaterialData{}});
		SceneRenderer renderer(device);
		device.FailBufferCreationAt = device.BufferCreationCount + 3;
		EXPECT_FALSE(renderer.AddPass(graph, output, view, vertices, 3, 0));
		EXPECT_TRUE(graph.GetPlan().Passes.empty());
	}

	TEST(VulkanSubmissionTests, SkipsEveryIdleQueueCombination)
	{
		for (int mask = 0; mask < 4; ++mask)
		{
			Vulkan::FrameQueueActivity activity;
			activity.Graphics = true;
			activity.Transfer = (mask & 1) != 0;
			activity.Compute = (mask & 2) != 0;

			const auto plan = Vulkan::BuildFrameSubmissionPlan(activity);
			EXPECT_EQ(plan.SubmitTransfer, activity.Transfer);
			EXPECT_EQ(plan.SubmitCompute, activity.Compute);
			EXPECT_EQ(plan.WaitForTransfer, activity.Transfer);
			EXPECT_EQ(plan.WaitForCompute, activity.Compute);
		}
	}

	TEST(VulkanDescriptorTests, BuilderOwnsCopiedDescriptorInformation)
	{
		static_assert(std::is_same_v<decltype(std::declval<Vulkan::DescriptorBuilder&>().BindBuffer(
										 0, std::declval<const vk::DescriptorBufferInfo&>())),
									 Vulkan::DescriptorBuilder&>);
		static_assert(std::is_same_v<decltype(std::declval<Vulkan::DescriptorBuilder&>().BindImage(
										 0, std::declval<const vk::DescriptorImageInfo&>())),
									 Vulkan::DescriptorBuilder&>);
		SUCCEED();
	}

	TEST(VulkanPipelineLayoutTests, MergesGraphicsAndComputeReflectionBySetAndBinding)
	{
		ShaderReflectionData vertex;
		vertex.UniformBuffers.push_back({"Globals", ShaderReflectionData::ResourceType::UniformBuffer, 0, 0, 64, 1});
		vertex.PushConstants.push_back({"Draw", 0, 16, 0});

		ShaderReflectionData fragment;
		fragment.UniformBuffers.push_back({"Globals", ShaderReflectionData::ResourceType::UniformBuffer, 0, 0, 64, 1});
		fragment.Textures.push_back({"Albedo", ShaderReflectionData::ResourceType::SampledImage, 1, 2, 0, 1});

		ShaderReflectionData compute;
		compute.StorageImages.push_back({"Output", ShaderReflectionData::ResourceType::StorageImage, 2, 1, 0, 1});

		const auto layout = Vulkan::BuildPipelineLayoutDescription({{&vertex, RHI::ShaderStage::Vertex},
																	{&fragment, RHI::ShaderStage::Fragment},
																	{&compute, RHI::ShaderStage::Compute}});

		ASSERT_EQ(layout.Sets.size(), 3u);
		ASSERT_EQ(layout.Sets[0].size(), 1u);
		EXPECT_EQ(layout.Sets[0][0].stageFlags,
				  vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment);
		EXPECT_EQ(layout.Sets[1][0].descriptorType, vk::DescriptorType::eCombinedImageSampler);
		EXPECT_EQ(layout.Sets[2][0].descriptorType, vk::DescriptorType::eStorageImage);
		ASSERT_EQ(layout.PushConstants.size(), 1u);
		EXPECT_EQ(layout.PushConstants[0].size, 16u);
	}

	TEST(VulkanSynchronizationTests, MapsEveryResourceStateToConcreteSynchronization)
	{
		const auto renderTarget = Vulkan::MapResourceState(RHI::ResourceState::RenderTarget);
		EXPECT_EQ(renderTarget.Layout, vk::ImageLayout::eColorAttachmentOptimal);
		EXPECT_TRUE(static_cast<bool>(renderTarget.Access & vk::AccessFlagBits::eColorAttachmentWrite));

		const auto copyDestination = Vulkan::MapResourceState(RHI::ResourceState::CopyDest);
		EXPECT_EQ(copyDestination.Layout, vk::ImageLayout::eTransferDstOptimal);
		EXPECT_EQ(copyDestination.Stages, vk::PipelineStageFlagBits::eTransfer);

		const auto shaderResource = Vulkan::MapResourceState(RHI::ResourceState::ShaderResource);
		EXPECT_EQ(shaderResource.Layout, vk::ImageLayout::eShaderReadOnlyOptimal);
		EXPECT_TRUE(static_cast<bool>(shaderResource.Access & vk::AccessFlagBits::eShaderRead));
	}

	TEST(VulkanQueueTests, DeduplicatesDistinctQueueFamilyConfigurations)
	{
		Vulkan::QueueFamilyIndices indices;
		indices.Graphics = 3;
		indices.Present = 7;
		indices.Transfer = 5;
		indices.Compute = 3;
		EXPECT_EQ(Vulkan::CollectQueueFamilyIndices(indices), (Vector<uint32_t>{3, 5, 7}));
	}

	TEST(VulkanCapabilityTests, RejectsMissingRequiredCapabilities)
	{
		Vector<vk::ExtensionProperties> noExtensions;
		EXPECT_FALSE(Vulkan::Instance::HasRequiredExtensions(noExtensions, {VK_KHR_SURFACE_EXTENSION_NAME}));
		EXPECT_FALSE(Vulkan::PhysicalDevice::HasRequiredExtensions(noExtensions));
		EXPECT_FALSE(Vulkan::PhysicalDevice::HasRequiredFeatures(true, false, true));
		EXPECT_FALSE(Vulkan::PhysicalDevice::HasUsableSurface({}, {}));

		vk::ExtensionProperties swapchainExtension;
		std::strncpy(swapchainExtension.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_MAX_EXTENSION_NAME_SIZE - 1);
		EXPECT_TRUE(Vulkan::PhysicalDevice::HasRequiredExtensions({swapchainExtension}));
		EXPECT_TRUE(Vulkan::PhysicalDevice::HasRequiredFeatures(true, true, true));
		EXPECT_TRUE(Vulkan::PhysicalDevice::HasUsableSurface(
			{vk::SurfaceFormatKHR{}}, {vk::PresentModeKHR::eFifo}));
	}

	TEST(VulkanTexturePolicyTests, SupportsAllUsageAndAspectClasses)
	{
		const auto usage = Vulkan::MapTextureUsage(
			RHI::TextureUsage::Sampled | RHI::TextureUsage::Storage |
			RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::DepthStencilAttachment |
			RHI::TextureUsage::TransferSource | RHI::TextureUsage::TransferDestination);
		EXPECT_TRUE(static_cast<bool>(usage & vk::ImageUsageFlagBits::eSampled));
		EXPECT_TRUE(static_cast<bool>(usage & vk::ImageUsageFlagBits::eStorage));
		EXPECT_TRUE(static_cast<bool>(usage & vk::ImageUsageFlagBits::eColorAttachment));
		EXPECT_TRUE(static_cast<bool>(usage & vk::ImageUsageFlagBits::eDepthStencilAttachment));
		EXPECT_TRUE(static_cast<bool>(usage & vk::ImageUsageFlagBits::eTransferSrc));
		EXPECT_TRUE(static_cast<bool>(usage & vk::ImageUsageFlagBits::eTransferDst));
		EXPECT_EQ(Vulkan::GetImageAspect(RHI::Format::R8G8B8A8_UNORM), vk::ImageAspectFlagBits::eColor);
		EXPECT_EQ(Vulkan::GetImageAspect(RHI::Format::D32_FLOAT), vk::ImageAspectFlagBits::eDepth);
		EXPECT_EQ(Vulkan::GetImageAspect(RHI::Format::D24_UNORM_S8_UINT),
				  vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil);
	}

	TEST(RenderGraphTests, RejectsDuplicateResourceNames)
	{
		MockGraphicsDevice device;
		RenderGraph graph(device);
		RHI::TextureDesc textureDesc;
		RHI::BufferDesc bufferDesc;

		graph.CreateResource("SharedName", textureDesc);
		EXPECT_THROW(graph.CreateResource("SharedName", bufferDesc), std::invalid_argument);
		EXPECT_EQ(graph.GetResource("SharedName").ID, 0u);

		MockTexture imported(textureDesc);
		EXPECT_THROW(graph.ImportResource("SharedName", &imported), std::invalid_argument);
		EXPECT_THROW(graph.CreateResource("SharedName", textureDesc), std::invalid_argument);
	}

	TEST(RenderGraphTests, IndexedLookupScalesAcrossRepresentativeGraphSizes)
	{
		MockGraphicsDevice device;
		RenderGraph graph(device);
		RHI::TextureDesc desc;

		constexpr size_t ResourceCount = 10000;
		for (size_t index = 0; index < ResourceCount; ++index)
			graph.CreateResource("Resource-" + std::to_string(index), desc);

		const auto start = std::chrono::steady_clock::now();
		for (size_t index = 0; index < ResourceCount; ++index)
			EXPECT_EQ(graph.GetResource("Resource-" + std::to_string(index)).ID, index);
		const auto elapsed = std::chrono::steady_clock::now() - start;

		EXPECT_LT(elapsed, std::chrono::seconds(2));
	}

	TEST(RenderGraphTests, PlanRecordsTransitionsAndOnlyReleasesTransientResources)
	{
		RGExecutionPlan plan;
		auto& temp = plan.Resources.emplace_back();
		temp.Type = RGResourceType::Texture;
		temp.Handle = RGResourceHandle{0};
		auto& output = plan.Resources.emplace_back();
		output.Type = RGResourceType::ImportedTexture;
		output.Handle = RGResourceHandle{1};
		plan.Passes.push_back(MakePass("Write"));
		plan.Passes.back().Writes.push_back(AttachmentWrite(RGResourceHandle{0}));
		plan.Passes.push_back(MakePass("Copy"));
		plan.Passes.back().Reads.push_back(RGResourceHandle{0});
		plan.Passes.back().Writes.push_back(AttachmentWrite(RGResourceHandle{1}));
		plan.Compile();

		ExpectOrder(plan.Passes, {"Write", "Copy"});
		EXPECT_EQ(plan.Resources[0].FirstPassIndex, 0);
		EXPECT_EQ(plan.Resources[0].LastPassIndex, 1);
		ASSERT_EQ(plan.Passes[1].Barriers.size(), 2u);
		EXPECT_EQ(plan.Passes[1].Barriers[0].Before, RHI::ResourceState::RenderTarget);
		EXPECT_EQ(plan.Passes[1].Barriers[0].After, RHI::ResourceState::ShaderResource);
		ASSERT_EQ(plan.Releases.size(), 2u);
		EXPECT_TRUE(plan.Releases[0].empty());
		ASSERT_EQ(plan.Releases[1].size(), 1u);
		EXPECT_EQ(plan.Releases[1].front().ID, 0u);
	}

	TEST(RenderGraphTests, RejectsInvalidDependenciesAndCyclicAliases)
	{
		RGExecutionPlan plan;
		plan.Passes.push_back(MakePass("BadRead"));
		plan.Passes.back().Reads.push_back(RGResourceHandle{1});
		EXPECT_THROW(plan.Compile(), std::out_of_range);
		MockGraphicsDevice device;
		RenderGraph graph(device);
		graph.AddAlias("A", "B");
		graph.AddAlias("B", "A");
		EXPECT_THROW((void)graph.GetResource("A"), std::logic_error);
	}

	TEST(RenderGraphTests, PreservesReadAfterWriteDependency)
	{
		const RGResourceHandle resource{0};
		Vector<RGPassNode> passes;
		passes.push_back(MakePass("Writer"));
		passes.back().Writes.push_back(AttachmentWrite(resource));
		passes.push_back(MakePass("Reader"));
		passes.back().Reads.push_back(resource);

		ASSERT_TRUE(RenderGraphAlgorithms::SortPasses(passes));
		ExpectOrder(passes, {"Writer", "Reader"});
	}

	TEST(RenderGraphTests, PreservesAllReadersBeforeALaterWriter)
	{
		const RGResourceHandle resource{0};
		Vector<RGPassNode> passes;
		passes.push_back(MakePass("First reader"));
		passes.back().Reads.push_back(resource);
		passes.push_back(MakePass("Second reader"));
		passes.back().Reads.push_back(resource);
		passes.push_back(MakePass("Writer"));
		passes.back().BufferWrites.push_back(resource);

		ASSERT_TRUE(RenderGraphAlgorithms::SortPasses(passes));
		ExpectOrder(passes, {"First reader", "Second reader", "Writer"});
	}

	TEST(RenderGraphTests, PreservesWriteAfterWriteDependency)
	{
		const RGResourceHandle resource{0};
		Vector<RGPassNode> passes;
		passes.push_back(MakePass("First writer"));
		passes.back().Writes.push_back(AttachmentWrite(resource));
		passes.push_back(MakePass("Second writer"));
		passes.back().Writes.push_back(AttachmentWrite(resource));

		ASSERT_TRUE(RenderGraphAlgorithms::SortPasses(passes));
		ExpectOrder(passes, {"First writer", "Second writer"});
	}

	TEST(RenderGraphTests, DeduplicatesRepeatedAndReadWriteAccesses)
	{
		const RGResourceHandle resource{0};
		Vector<RGPassNode> passes;
		passes.push_back(MakePass("Producer"));
		passes.back().BufferWrites.push_back(resource);
		passes.push_back(MakePass("Read modifier"));
		passes.back().Reads.push_back(resource);
		passes.back().Reads.push_back(resource);
		passes.back().BufferWrites.push_back(resource);
		passes.push_back(MakePass("Consumer"));
		passes.back().Reads.push_back(resource);

		ASSERT_TRUE(RenderGraphAlgorithms::SortPasses(passes));
		ExpectOrder(passes, {"Producer", "Read modifier", "Consumer"});
	}

	TEST(RenderGraphTests, CullsPassesWhoseTransientOutputsAreUnused)
	{
		const RGResourceHandle liveTransient{0};
		const RGResourceHandle importedOutput{1};
		const RGResourceHandle deadTransient{2};

		Vector<RGResourceNode> resources(3);
		resources[0].Handle = liveTransient;
		resources[0].Type = RGResourceType::Texture;
		resources[1].Handle = importedOutput;
		resources[1].Type = RGResourceType::ImportedTexture;
		resources[2].Handle = deadTransient;
		resources[2].Type = RGResourceType::Texture;

		Vector<RGPassNode> passes;
		passes.push_back(MakePass("Dead producer"));
		passes.back().Writes.push_back(AttachmentWrite(deadTransient));
		passes.push_back(MakePass("Live producer"));
		passes.back().Writes.push_back(AttachmentWrite(liveTransient));
		passes.push_back(MakePass("Output"));
		passes.back().Reads.push_back(liveTransient);
		passes.back().Writes.push_back(AttachmentWrite(importedOutput));

		RenderGraphAlgorithms::CullPasses(passes, resources);

		ExpectOrder(passes, {"Live producer", "Output"});
	}

	TEST(RenderGraphTests, RetainsExplicitSideEffectsAndPassesWithoutWrites)
	{
		const RGResourceHandle transient{0};
		Vector<RGResourceNode> resources(1);
		resources[0].Handle = transient;
		resources[0].Type = RGResourceType::Buffer;
        resources[0].BufferDesc.Size = 16;

		Vector<RGPassNode> passes;
		passes.push_back(MakePass("Explicit side effect"));
		passes.back().BufferWrites.push_back(transient);
		passes.back().HasSideEffects = true;
		passes.push_back(MakePass("Undeclared external work"));

		RenderGraphAlgorithms::CullPasses(passes, resources);

		ExpectOrder(passes, {"Explicit side effect", "Undeclared external work"});
	}

	TEST(RenderGraphTests, CalculatesLifetimesOnlyForLiveResourceUses)
	{
		const RGResourceHandle liveResource{0};
		const RGResourceHandle unusedResource{1};
		Vector<RGResourceNode> resources(2);
		resources[0].Handle = liveResource;
		resources[1].Handle = unusedResource;

		Vector<RGPassNode> passes;
		passes.push_back(MakePass("Producer"));
		passes.back().BufferWrites.push_back(liveResource);
		passes.push_back(MakePass("Consumer"));
		passes.back().Reads.push_back(liveResource);

		RenderGraphAlgorithms::CalculateResourceLifetimes(passes, resources);

		EXPECT_EQ(resources[0].FirstPassIndex, 0);
		EXPECT_EQ(resources[0].LastPassIndex, 1);
		EXPECT_EQ(resources[1].FirstPassIndex, -1);
		EXPECT_EQ(resources[1].LastPassIndex, -1);
	}

	TEST(RenderGraphTests, DumpsEscapedDeterministicDiagnosticsForMultipleGraphs)
	{
		MockGraphicsDevice device;
		RenderGraph firstGraph(device);
		RenderGraph secondGraph(device);

		RHI::BufferDesc bufferDesc;
		bufferDesc.Size = 64;
		firstGraph.CreateResource("Buffer \"one\"\\path", bufferDesc);
		firstGraph.AddPass<int>("Pass \"one\"\nline", [](RenderGraphBuilder& builder, int&)
								{ builder.SetSideEffect(); }, [](const RenderGraphRegistry&, const int&, RHI::ICommandList*) {});
		secondGraph.CreateResource("Second", bufferDesc);

		const auto directory = std::filesystem::temp_directory_path() /
							   ("mixture-render-graph-" + std::to_string(reinterpret_cast<uintptr_t>(&device)));
		const auto firstPath = directory / "first.json";
		const auto secondPath = directory / "second.json";

		ASSERT_TRUE(firstGraph.DumpDiagnostics(firstPath));
		ASSERT_TRUE(secondGraph.DumpDiagnostics(secondPath));

		auto readFile = [](const std::filesystem::path& path)
		{
			std::ifstream input(path);
			return std::string(std::istreambuf_iterator<char>(input), {});
		};

		const std::string firstDump = readFile(firstPath);
		EXPECT_NE(firstDump.find("Buffer \\\"one\\\"\\\\path"), std::string::npos);
		EXPECT_NE(firstDump.find("Pass \\\"one\\\"\\nline"), std::string::npos);
		EXPECT_NE(readFile(secondPath).find("\"name\": \"Second\""), std::string::npos);

		ASSERT_TRUE(firstGraph.DumpDiagnostics(firstPath));
		EXPECT_EQ(readFile(firstPath), firstDump);

		std::error_code error;
		std::filesystem::remove_all(directory, error);
	}

	TEST(RenderGraphTests, DeclaresResolveAsIndependentWrite)
	{
		MockGraphicsDevice device;
		RenderGraph graph(device);
		RGPassNode pass;
		RenderGraphBuilder builder(graph, pass);
		RHI::TextureDesc desc;
		desc.Usage = RHI::TextureUsage::ColorAttachment;
		auto target = builder.CreateTexture("Resolved", desc);
		desc.Samples = 4;
		auto write = AttachmentWrite(builder.CreateTexture("MSAA", desc));
		write.Resolve = write.Handle;
		EXPECT_THROW(builder.Write(write), std::invalid_argument);
		EXPECT_TRUE(pass.Writes.empty());
		write.Resolve = target;
		builder.Write(write);
		ASSERT_EQ(pass.Writes.size(), 2u);
		EXPECT_TRUE(pass.Writes[1].ResolveOnly);
		EXPECT_EQ(pass.Writes[1].Handle, target);
		EXPECT_THROW(builder.Write(target), std::invalid_argument);
	}

	TEST(RenderGraphTests, PacksVertexStreamsIndependently)
	{
		ShaderReflectionData reflection;
		reflection.InputAttributes = {{"uv", 1, RHI::Format::R32G32_FLOAT, 8, 0},
									  {"position", 0, RHI::Format::R32G32B32_FLOAT, 12, 0}};
		RHI::PipelineDesc desc;
		EXPECT_EQ(RHI::BuildVertexLayout(desc, reflection).value().Strides[0], 20u);
		desc.VertexBindings = {0, 1};
		const auto layout = RHI::BuildVertexLayout(desc, reflection);
		ASSERT_TRUE(layout);
		EXPECT_EQ(layout->Strides[0], 12u);
		EXPECT_EQ(layout->Strides[1], 8u);
		EXPECT_EQ(layout->Attributes[1].Offset, 0u);
		desc.VertexBindings = {0, 11};
		EXPECT_FALSE(RHI::BuildVertexLayout(desc, reflection));
	}

	TEST(RenderGraphTests, DepthStencilDiagnosticsIncludeMasksAndReference)
	{
		RHI::DepthStencilState state;
		state.stencilTest = state.replaceOnPass = true;
		state.stencilCompareOp = RHI::CompareOp::Equal;
		state.stencilReference = 17;
		state.stencilReadMask = 15;
		state.stencilWriteMask = 240;
		const auto description = RHI::ToString(state);
		for (auto field : {"StencilTest: true", "StencilCompareOp: Equal", "ReplaceOnPass: true",
						   "StencilReference: 17", "StencilReadMask: 15", "StencilWriteMask: 240"})
			EXPECT_NE(description.find(field), std::string::npos) << field;
	}

	TEST(RenderGraphTests, BlendingRequiresKnownNormalizedOrFloatingColor)
	{
		EXPECT_TRUE(RHI::IsBlendable(RHI::Format::R8G8B8A8_UNORM));
		EXPECT_TRUE(RHI::IsBlendable(RHI::Format::R16G16B16A16_FLOAT));
		EXPECT_FALSE(RHI::IsBlendable(RHI::Format::R32G32B32A32_INT));
		EXPECT_FALSE(RHI::IsBlendable(RHI::Format::R32_UINT));
		EXPECT_FALSE(RHI::IsBlendable(RHI::Format::D32_FLOAT));
		EXPECT_FALSE(RHI::IsBlendable(RHI::Format::Undefined));
	}

	TEST(RenderGraphTests, NewVersionPreservesOldTextureForLaterReaders)
	{
		MockGraphicsDevice device;
		RenderGraph graph(device);
		auto producer = MakePass("Producer");
		auto transform = MakePass("Transform");
		auto consumer = MakePass("Consumer");
		RenderGraphBuilder first(graph, producer), next(graph, transform), last(graph, consumer);
		const auto old = first.CreateTexture("Old", {});
		EXPECT_EQ(first.Write(old), old);
		next.Read(old);
		const auto fresh = next.WriteNewVersion(old, "Fresh");
		EXPECT_NE(old, fresh);
		last.Read(old);
		last.Read(fresh);
		EXPECT_EQ(consumer.Reads.at(0), old);
		EXPECT_EQ(consumer.Reads.at(1), fresh);
		EXPECT_EQ(transform.Writes.at(0).Handle, fresh);
		EXPECT_THROW(next.WriteNewVersion(old, "Fresh"), std::invalid_argument);

		Vector<RGPassNode> passes;
		passes.push_back(std::move(producer));
		passes.push_back(std::move(transform));
		passes.push_back(std::move(consumer));
		ASSERT_TRUE(RenderGraphAlgorithms::SortPasses(passes));
		ExpectOrder(passes, {"Producer", "Transform", "Consumer"});
		Vector<RGResourceNode> resources(2);
		resources[0].Handle = old;
		resources[1].Handle = fresh;
		RenderGraphAlgorithms::CalculateResourceLifetimes(passes, resources);
		EXPECT_EQ(resources[0].FirstPassIndex, 0);
		EXPECT_EQ(resources[0].LastPassIndex, 2);
		EXPECT_EQ(resources[1].FirstPassIndex, 1);
		EXPECT_EQ(resources[1].LastPassIndex, 2);
	}

	TEST(RenderGraphTests, RejectsInvalidHandlesAndHandleOverflow)
	{
		MockGraphicsDevice device;
		RenderGraph graph(device);
		EXPECT_FALSE(RGResourceHandle::FromIndex(RGResourceHandle::InvalidID).IsValid());
		EXPECT_TRUE(RGResourceHandle::FromIndex(RGResourceHandle::InvalidID - 1).IsValid());
		EXPECT_THROW(graph.GetResourceNode({}), std::out_of_range);
		EXPECT_THROW(graph.ImportResource("NullTexture", static_cast<RHI::ITexture*>(nullptr)), std::invalid_argument);

		const auto buffer = graph.CreateResource("Buffer", RHI::BufferDesc{16, RHI::BufferUsage::Storage});
		EXPECT_THROW(graph.GetTextureDesc(buffer), std::invalid_argument);

		RGPassNode pass;
		RenderGraphBuilder builder(graph, pass);
		EXPECT_THROW(builder.Read(RGResourceHandle{}), std::out_of_range);
		EXPECT_THROW(builder.Write(RGResourceHandle{}), std::out_of_range);
	}

	TEST(RenderGraphTests, PropagatesPassArenaExhaustion)
	{
		struct LargePassData
		{
			std::array<std::byte, 40 * 1024> Payload{};
		};

		MockGraphicsDevice device;
		RenderGraph graph(device);
		auto setup = [](RenderGraphBuilder&, LargePassData&) {};
		auto execute = [](const RenderGraphRegistry&, const LargePassData&, RHI::ICommandList*) {};
		graph.AddPass<LargePassData>("Fits", setup, execute);
		EXPECT_THROW(graph.AddPass<LargePassData>("Exhausts", setup, execute), std::bad_alloc);
	}

	TEST(RenderGraphResourceCacheTests, WaitsForTheOwningSlotAndSeparatesTextureUsage)
	{
		MockGraphicsDevice device;
		RenderGraphResourceCache cache(device);
		auto resource = std::make_shared<int>(42);
		std::weak_ptr<int> observed = resource;
		cache.BeginFrame(0, {resource});
		resource.reset();
		RHI::TextureDesc desc;
		auto sampled = cache.GetOrCreateTexture(desc);
		EXPECT_THROW(cache.BeginFrame(std::nullopt), std::logic_error);
		EXPECT_FALSE(cache.GetOrCreateTexture(desc));
		cache.BeginFrame(1);
		EXPECT_FALSE(observed.expired());
		EXPECT_NE(cache.GetOrCreateTexture(desc), sampled);
		cache.BeginFrame(0);
		EXPECT_TRUE(observed.expired());
		desc.Usage |= RHI::TextureUsage::ColorAttachment;
		EXPECT_NE(cache.GetOrCreateTexture(desc), sampled);
	}

	TEST(RenderGraphResourceCacheTests, ReusesDescriptorsWithoutDependingOnLogicalNames)
	{
		MockGraphicsDevice device;
		RenderGraphResourceCache cache(device);
		RHI::TextureDesc firstDesc;
		firstDesc.Width = 128;
		firstDesc.Height = 128;
		firstDesc.DebugName = "First logical name";

		cache.BeginFrame(0);
		auto first = cache.GetOrCreateTexture(firstDesc);

		RHI::TextureDesc renamedDesc = firstDesc;
		renamedDesc.DebugName = "Different logical name";
		cache.BeginFrame(0);
		auto reused = cache.GetOrCreateTexture(renamedDesc);

		EXPECT_EQ(first.get(), reused.get());
		EXPECT_EQ(device.TextureCreationCount, 1);
	}

	TEST(RenderGraphResourceCacheTests, KeepsConcurrentVirtualResourcesDistinct)
	{
		MockGraphicsDevice device;
		RenderGraphResourceCache cache(device);
		RHI::BufferDesc desc;
		desc.Size = 1024;
		desc.Usage = RHI::BufferUsage::Storage;

		cache.BeginFrame(0);
		auto first = cache.GetOrCreateBuffer(desc);
		auto second = cache.GetOrCreateBuffer(desc);

		EXPECT_NE(first.get(), second.get());
		EXPECT_EQ(device.BufferCreationCount, 2);
	}

	TEST(RenderGraphResourceCacheTests, RetiresResourcesUnusedForACompletedFrameSlot)
	{
		MockGraphicsDevice device;
		RenderGraphResourceCache cache(device);
		RHI::TextureDesc desc;

		cache.BeginFrame(0);
		std::weak_ptr<RHI::ITexture> retired = cache.GetOrCreateTexture(desc);
		ASSERT_FALSE(retired.expired());

		cache.BeginFrame(0); // Mark the entry unused for this completed slot.
		EXPECT_FALSE(retired.expired());
		cache.BeginFrame(0); // The slot is synchronized again; retirement is safe.
		EXPECT_TRUE(retired.expired());
	}

	TEST(RenderGraphRegistryTests, ReleasesTransientMappingsAtTheEndOfTheirLifetime)
	{
		RenderGraphRegistry registry;
		RHI::TextureDesc textureDesc;
		RHI::BufferDesc bufferDesc;
		MockTexture texture(textureDesc);
		MockBuffer buffer(bufferDesc);
		const RGResourceHandle textureHandle{0};
		const RGResourceHandle bufferHandle{1};

		registry.RegisterTexture(textureHandle, &texture);
		registry.RegisterBuffer(bufferHandle, &buffer);
		ASSERT_EQ(registry.GetTexture(textureHandle), &texture);
		ASSERT_EQ(registry.GetBuffer(bufferHandle), &buffer);

		registry.UnregisterTexture(textureHandle);
		registry.UnregisterBuffer(bufferHandle);
		EXPECT_EQ(registry.GetTexture(textureHandle), nullptr);
		EXPECT_EQ(registry.GetBuffer(bufferHandle), nullptr);
	}

	TEST(RenderServiceLifecycleTests, InitializationAndShutdownAreIdempotent)
	{
		MockGraphicsDevice device;
		AssetManager::Get().Init();

		PipelineCache::Init(device);
		PipelineCache::Init(device);
		ShaderLibrary::Init(device);
		ShaderLibrary::Init(device);

		EXPECT_TRUE(PipelineCache::IsInitialized());
		EXPECT_TRUE(ShaderLibrary::IsInitialized());

		ShaderLibrary::Shutdown();
		ShaderLibrary::Shutdown();
		PipelineCache::Shutdown();
		PipelineCache::Shutdown();

		EXPECT_FALSE(PipelineCache::IsInitialized());
		EXPECT_FALSE(ShaderLibrary::IsInitialized());
		AssetManager::Get().Shutdown();
	}

	TEST(VulkanResourceLifetimeTests, ResourceConstructorsRequireSharedDeviceOwnership)
	{
		using namespace Vulkan;

		static_assert(std::is_base_of_v<std::enable_shared_from_this<Device>, Device>);
		static_assert(std::is_constructible_v<Device, Ref<Instance>, Ref<PhysicalDevice>>);
		static_assert(!std::is_constructible_v<Device, Instance&, PhysicalDevice&>);

		static_assert(std::is_constructible_v<Buffer, Ref<Device>, const RHI::BufferDesc&, std::span<const std::byte>>);
		static_assert(!std::is_constructible_v<Buffer, const RHI::BufferDesc&, std::span<const std::byte>>);

		static_assert(std::is_constructible_v<Texture, Ref<Device>, const RHI::TextureDesc&, std::span<const std::byte>>);
		static_assert(!std::is_constructible_v<Texture, const RHI::TextureDesc&, std::span<const std::byte>>);

		static_assert(std::is_constructible_v<Shader, Ref<Device>, const void*, size_t,
											  RHI::ShaderStage, RHI::ShaderIdentity, const ShaderReflectionData&>);
		static_assert(!std::is_constructible_v<Shader, const void*, size_t, RHI::ShaderStage,
											   RHI::ShaderIdentity, const ShaderReflectionData&>);

		static_assert(std::is_constructible_v<Pipeline, Ref<Device>, const RHI::PipelineDesc&>);
		static_assert(!std::is_constructible_v<Pipeline, const RHI::PipelineDesc&>);

		SUCCEED();
	}

	TEST(VulkanAllocationPolicyTests, OrdinaryResourcesRemainEligibleForSuballocation)
	{
		const VmaAllocationCreateInfo allocation = Vulkan::AllocationPolicy::DeviceLocal();

		EXPECT_EQ(allocation.usage, VMA_MEMORY_USAGE_AUTO);
		EXPECT_EQ(allocation.flags & VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT, 0u);
	}

	TEST(VulkanAllocationPolicyTests, IntegratedUniformsAllowMappedOrStagedMemory)
	{
		const auto integrated = Vulkan::AllocationPolicy::UniformUpload(VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU);
		EXPECT_NE(integrated.flags & VMA_ALLOCATION_CREATE_MAPPED_BIT, 0u);
		EXPECT_NE(integrated.flags & VMA_ALLOCATION_CREATE_HOST_ACCESS_ALLOW_TRANSFER_INSTEAD_BIT, 0u);
		const auto discrete = Vulkan::AllocationPolicy::UniformUpload(VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);
		EXPECT_EQ(discrete.flags, Vulkan::AllocationPolicy::DeviceLocal().flags);
	}

	TEST(VulkanAllocationPolicyTests, UploadBuffersRemainSuballocatable)
	{
		const VmaAllocationCreateInfo transient = Vulkan::AllocationPolicy::Upload();
		const VmaAllocationCreateInfo mapped = Vulkan::AllocationPolicy::Upload(true);

		EXPECT_NE(transient.flags & VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT, 0u);
		EXPECT_EQ(transient.flags & VMA_ALLOCATION_CREATE_MAPPED_BIT, 0u);
		EXPECT_EQ(transient.flags & VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT, 0u);

		EXPECT_NE(mapped.flags & VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT, 0u);
		EXPECT_NE(mapped.flags & VMA_ALLOCATION_CREATE_MAPPED_BIT, 0u);
		EXPECT_EQ(mapped.flags & VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT, 0u);
	}

	TEST(VulkanUploadTests, UploadAPIIsAsynchronousAndInstrumented)
	{
		using SubmitResult = decltype(Vulkan::SingleTimeCommand::Submit(
			std::declval<const std::function<void(vk::CommandBuffer)>&>()));
		static_assert(std::is_same_v<SubmitResult, Vulkan::SingleTimeCommand::Completion>);
		static_assert(std::is_same_v<Vulkan::SingleTimeCommand::Completion, std::shared_future<void>>);

		Vulkan::SingleTimeCommand::Statistics statistics;
		EXPECT_EQ(statistics.UploadCount, 0u);
		EXPECT_EQ(statistics.BatchCount, 0u);
		EXPECT_EQ(statistics.CommandBufferCount, 0u);
		EXPECT_EQ(statistics.FenceCount, 0u);
	}

	TEST(VulkanUploadTests, RejectsMismatchedAndOverflowingUploadSizes)
	{
		RHI::BufferDesc buffer;
		buffer.Size = 8;
		std::array<std::byte, 4> shortBuffer{};
		EXPECT_FALSE(RHI::IsBufferUploadValid(buffer, shortBuffer));
		EXPECT_TRUE(RHI::IsBufferUploadValid(buffer, {}));

		RHI::TextureDesc texture;
		texture.Width = 2;
		texture.Height = 2;
		texture.PixelFormat = RHI::Format::R8G8B8A8_UNORM;
		std::array<std::byte, 15> shortTexture{};
		EXPECT_FALSE(RHI::IsTextureUploadValid(texture, shortTexture));
		EXPECT_EQ(RHI::GetTextureUploadSize(texture), 16u);

		texture.Width = std::numeric_limits<uint32_t>::max();
		texture.Height = std::numeric_limits<uint32_t>::max();
		EXPECT_FALSE(RHI::GetTextureUploadSize(texture).has_value());
	}

	TEST(GraphicsContextContractTests, SupportsAContextWithoutImGui)
	{
		static_assert(!HasImGuiLifecycle<RHI::IGraphicsContext>);
		static_assert(std::is_default_constructible_v<HeadlessGraphicsContext>);

		HeadlessGraphicsContext context;
		EXPECT_EQ(context.GetAPI(), RHI::GraphicsAPI::None);
		EXPECT_FALSE(context.Acquire());
		EXPECT_EQ(context.GetCommandBuffer(), nullptr);
	}

    TEST(PipelineCacheTests, DelayedUploadActivatesNativeShaderBeforePublication)
    {
        MockGraphicsDevice device;
        auto& assets = AssetManager::Get();
        const auto root = std::filesystem::temp_directory_path() / std::to_string(uint64_t(UUID()));
        std::filesystem::create_directories(root / "Shader");
        std::ofstream(root / "Shader/live.spv") << "live";
        struct Cleanup
        {
            std::filesystem::path Root;
            ~Cleanup()
            {
                ShaderLibrary::Shutdown();
                PipelineCache::Shutdown();
                AssetManager::Get().Shutdown();
                std::filesystem::remove_all(Root);
            }
        } cleanup{root};

        auto reader = IAssetExecutor::Create();
        auto* queue = reader.get();
        assets.Init(std::move(reader));
        assets.SetAssetRoot(root);
        PipelineCache::Init(device);
        ShaderLibrary::Init(device);
        assets.GetAsset(AssetType::Shader, "live.spv");
        assets.WaitForIdle();
        const auto handle = assets.GetAsset(AssetType::Shader, "live.spv");
        const auto prior = assets.PinResident(handle.ID);
        ASSERT_TRUE(prior.Asset);
        auto shader = ShaderLibrary::AcquireShader(handle, RHI::ShaderStage::Vertex);
        ASSERT_TRUE(shader);
        RHI::PipelineDesc descriptor;
        descriptor.VertexShader = shader.get();
        auto first = PipelineCache::AcquirePipeline(descriptor);
        ASSERT_TRUE(first);
        RHI::CompletionFrontier frontier;
        assets.SetUploadBackend([] { return RHI::QueueToken{0, 1}; },
                                [&](const auto& uses) { return frontier.IsComplete(uses); });
        int completed = 0;
        assets.SetUploader(AssetType::Shader, [&](const auto&)
        {
            return [&]
            {
                EXPECT_EQ(assets.PinResident(handle.ID).Asset, prior.Asset);
                ++completed;
            };
        });
        ASSERT_TRUE(assets.ReloadAsset(handle.ID));
        queue->WaitForIdle();
        queue->WaitForDecodes();
        assets.PublishPending();
        EXPECT_EQ(completed, 0);
        EXPECT_EQ(assets.PinResident(handle.ID).Asset, prior.Asset);
        frontier.Signal({0, 1});
        assets.PublishPending();
        EXPECT_EQ(completed, 1);
        EXPECT_NE(assets.PinResident(handle.ID).Asset, prior.Asset);
        auto next = ShaderLibrary::AcquireShader(handle, RHI::ShaderStage::Vertex);
        ASSERT_TRUE(next);
        EXPECT_EQ(next->GetIdentity().Version, shader->GetIdentity().Version + 1);
        EXPECT_EQ(device.PipelineCreationCount, 2u);
        descriptor.VertexShader = next.get();
        EXPECT_NE(PipelineCache::AcquirePipeline(descriptor), first);
        EXPECT_EQ(device.PipelineCreationCount, 2u);
    }

	TEST(PipelineCacheTests, ShaderReloadReleasesAndRecreatesDependentPipelines)
	{
		MockGraphicsDevice device;
		PipelineCache::Init(device);
		ShaderLibrary::Init(device);

		const UUID shaderAssetID(0xC0FFEE);
		MockShader firstVersion({static_cast<uint64_t>(shaderAssetID), 1, RHI::ShaderStage::Vertex});
		RHI::PipelineDesc desc;
		desc.VertexShader = &firstVersion;

		RHI::IPipeline* firstPipeline = PipelineCache::GetPipeline(desc);
		ASSERT_NE(firstPipeline, nullptr);
		EXPECT_EQ(device.PipelineCreationCount, 1u);
		EXPECT_EQ(device.PipelineDestructionCount, 0u);

		MockShader equivalentFirstVersion(
			{static_cast<uint64_t>(shaderAssetID), 1, RHI::ShaderStage::Vertex});
		desc.VertexShader = &equivalentFirstVersion;
		EXPECT_EQ(PipelineCache::GetPipeline(desc), firstPipeline);
		EXPECT_EQ(device.PipelineCreationCount, 1u);

		ShaderLibrary::Reload(AssetHandle{shaderAssetID, 0});
		EXPECT_EQ(device.PipelineDestructionCount, 1u);

		MockShader secondVersion({static_cast<uint64_t>(shaderAssetID), 2, RHI::ShaderStage::Vertex});
		desc.VertexShader = &secondVersion;
		ASSERT_NE(PipelineCache::GetPipeline(desc), nullptr);
		EXPECT_EQ(device.PipelineCreationCount, 2u);

		ShaderLibrary::Shutdown();
		PipelineCache::Shutdown();
		EXPECT_EQ(device.PipelineDestructionCount, 2u);
	}

	TEST(PipelineCacheTests, ReplacementIsTransactionalAndLeavesOtherShadersAlone)
	{
		MockGraphicsDevice device;
		PipelineCache::Init(device);
		MockShader oldStage({42, 1, RHI::ShaderStage::Vertex});
		MockShader newStage({42, 2, RHI::ShaderStage::Vertex});
		MockShader unrelated({77, 1, RHI::ShaderStage::Vertex});
		RHI::PipelineDesc desc, other;
		desc.VertexShader = &oldStage;
		other.VertexShader = &unrelated;
		auto initial = PipelineCache::AcquirePipeline(desc);
		auto untouched = PipelineCache::AcquirePipeline(other);
		auto resolve = [&](RHI::ShaderIdentity identity)
		{
			EXPECT_EQ(identity.StableID, 42u);
			return &newStage;
		};
		device.NextPipelineValid = false;
		EXPECT_FALSE(PipelineCache::PrepareReplacement(42, resolve));
		EXPECT_EQ(PipelineCache::AcquirePipeline(desc), initial);
		device.NextPipelineValid = true;
		auto commit = PipelineCache::PrepareReplacement(42, resolve);
		ASSERT_TRUE(commit);
		EXPECT_EQ(PipelineCache::AcquirePipeline(desc), initial);
		commit();
		desc.VertexShader = &newStage;
		EXPECT_NE(PipelineCache::AcquirePipeline(desc), initial);
		EXPECT_EQ(PipelineCache::AcquirePipeline(other), untouched);
		EXPECT_EQ(device.PipelineCreationCount, 4u);
		EXPECT_TRUE(initial->IsValid());
		PipelineCache::Shutdown();
	}

	TEST(PipelineCacheTests, DoesNotCacheInvalidPipelines)
	{
		MockGraphicsDevice device;
		device.NextPipelineValid = false;
		PipelineCache::Init(device);

		MockShader shader({42, 1, RHI::ShaderStage::Vertex});
		RHI::PipelineDesc desc;
		desc.VertexShader = &shader;
		EXPECT_EQ(PipelineCache::GetPipeline(desc), nullptr);
		EXPECT_EQ(device.PipelineCreationCount, 1u);
		EXPECT_EQ(device.PipelineDestructionCount, 1u);

		device.NextPipelineValid = true;
		EXPECT_NE(PipelineCache::GetPipeline(desc), nullptr);
		EXPECT_EQ(device.PipelineCreationCount, 2u);
		PipelineCache::Shutdown();
	}

} // namespace Mixture::Tests

namespace Mixture::Tests
{
    TEST(RenderGraphTests, CancelledCompletionDrainsLaterAcceptedWork)
    {
        RHI::CompletionFrontier frontier;
        frontier.Submit(0, [](RHI::QueueToken) {});
        bool pending = false;
        const auto later = frontier.Submit(0, [&](RHI::QueueToken) { pending = true; });

        // The first callback fails after the second submission was accepted.
        frontier.Cancel();
        EXPECT_THROW(frontier.Drain([&]
        {
            frontier.Signal(later);
            pending = false;
        }), std::runtime_error);
        EXPECT_FALSE(pending);
    }

    TEST(RenderGraphTests, CompletionFrontier)
    {
        RHI::CompletionFrontier frontier;
        const auto submit = [&](uint32_t queue)
        {
            return frontier.Submit(queue, [](RHI::QueueToken) {});
        };
        constexpr uint32_t graphics = 0, computeAlias = 0, transfer = 1;
        EXPECT_EQ(submit(graphics).Value, 1u);
        EXPECT_EQ(submit(computeAlias).Value, 2u);
        EXPECT_THROW(frontier.Submit(graphics, [](RHI::QueueToken)
        {
            throw std::runtime_error("rejected submission");
        }), std::runtime_error);
        EXPECT_FALSE(frontier.HasSubmitted({graphics, 3}));
        EXPECT_EQ(submit(graphics).Value, 3u);
        EXPECT_TRUE(frontier.HasSubmitted({graphics, 3}));
        for (int i = 4; i <= 6; ++i)
            submit(graphics);
        RHI::CompletionSet required;
        required.Include(submit(graphics));
        required.Include({graphics, 2});
        submit(transfer);
        submit(transfer);
        required.Include(submit(transfer));
        EXPECT_EQ(required.Value(graphics), 7u);
        EXPECT_EQ(required.Value(transfer), 3u);
        frontier.Signal({graphics, 6});
        frontier.Signal({transfer, 2});
        EXPECT_FALSE(frontier.IsComplete(required));
        frontier.Signal({graphics, 7});
        EXPECT_FALSE(frontier.IsComplete(required));
        frontier.Signal({transfer, 3});
        frontier.Signal({transfer, 1});
        EXPECT_TRUE(frontier.IsComplete(required));
        EXPECT_THROW(submit(RHI::CompletionSet::Capacity), std::out_of_range);
        required.Include(submit(transfer));
        EXPECT_FALSE(frontier.IsComplete(required));
        frontier.Cancel();
        EXPECT_THROW(frontier.IsComplete(required), std::runtime_error);
        EXPECT_THROW(submit(transfer), std::runtime_error);
    }
}
