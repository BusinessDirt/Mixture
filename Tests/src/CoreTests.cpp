#include "Mixture/Core/FrameClock.hpp"
#include <gtest/gtest.h>
#include "Mixture/Core/Base.hpp"
#include "Mixture/Core/Time.hpp"
#include "Mixture/Core/LayerStack.hpp"
#include "Mixture/Core/Application.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Core/Threading/TaskSystem.hpp"
#include "Opal/Log.hpp"
#include "Mixture/Events/ApplicationEvent.hpp"
#include "Mixture/Render/RenderStats.hpp"
#include <cstdlib>
#include <filesystem>
#include <thread>

namespace Mixture::Tests
{
    TEST(CoreTests, TickSequence)
    {
        FrameClock clock;
        EXPECT_EQ(clock.Advance(0.5 / 60).count, 0u);
        EXPECT_EQ(clock.Advance(0.5 / 60).count, 1u);
        const auto batch = clock.Advance(6.25 / 60);
        EXPECT_EQ(batch.count, 4u);
        EXPECT_EQ(batch.dropped, 2u);
        EXPECT_FLOAT_EQ(batch.alpha, 0.25f);
        clock.Pause();
        EXPECT_EQ(clock.Advance(10).count, 0u);
        clock.Step();
        EXPECT_EQ(clock.Advance(10).count, 1u);
        EXPECT_EQ(clock.Advance(10).count, 0u);
        clock.Resume();
        EXPECT_EQ(clock.Advance(10).count, 0u);
        EXPECT_FLOAT_EQ(clock.Advance(0.5 / 60).alpha, 1);
        EXPECT_EQ(clock.Advance(0.5 / 60).count, 1u);
        const auto six = clock.Advance(6.0 / 60);
        EXPECT_EQ(six.count, 4u);
        EXPECT_EQ(six.dropped, 2u);
    }

    TEST(CoreTests, InputEdges)
    {
        FrameClock clock;
        TickInput input;
        input.Press(Key::Space);
        struct Listener final : Layer
        {
            unsigned Held = 0, Presses = 0;
            void OnFixedUpdate(float, const TickInput& state) override
            {
                Held += state.Held(Key::Space);
                Presses += state.Presses(Key::Space);
            }
        };
        LayerStack stack;
        auto& first = stack.PushLayer<Listener>();
        auto& second = stack.PushLayer<Listener>();
        for (double elapsed : {0.25 / 60, 4.0 / 60})
        {
            const auto batch = clock.Advance(elapsed);
            for (unsigned i = 0; i < batch.count; ++i)
                stack.DispatchFixedUpdate(input);
        }
        for (auto* listener : {&first, &second})
        {
            EXPECT_EQ(listener->Held, 4u);
            EXPECT_EQ(listener->Presses, 1u);
        }
        input.Release(Key::Space);
        EXPECT_FALSE(input.Held(Key::Space));
        EXPECT_EQ(input.Releases(Key::Space), 1u);
    }


#if !defined(OPAL_DIST)
	TEST(CoreTests, DistinguishesUnavailableResidentMemoryFromZero)
	{
		RenderStats stats;
		stats.SetMemoryUsage(0, 0.0f);
		EXPECT_TRUE(stats.GetStats().HasSystemRAMUsage);
		stats.SetMemoryUsage(0, std::nullopt);
		EXPECT_FALSE(stats.GetStats().HasSystemRAMUsage);
	}
#endif

	TEST(CoreTests, DefaultLogFileResolverPreservesLogsDirectory)
	{
		auto resolver = Opal::ILogFileResolver::Create();
#if defined(OPAL_PLATFORM_DARWIN)
		const char* homeDir = std::getenv("HOME");
		ASSERT_NE(homeDir, nullptr);
		EXPECT_EQ(resolver->Resolve("latest.log"),
				  std::filesystem::path(homeDir) / "Library" / "Logs" / "MixtureEngine" / "latest.log");
#else
		EXPECT_EQ(resolver->Resolve("latest.log"), std::filesystem::path("logs/latest.log"));
#endif
	}

	TEST(CoreTests, LogBuilderDelegatesFilePathResolutionToConfiguredResolver)
	{
		class RecordingResolver final : public Opal::ILogFileResolver
		{
		public:
			explicit RecordingResolver(std::filesystem::path result) : Result(std::move(result)) {}

			std::filesystem::path Resolve(const std::filesystem::path& filename) const override
			{
				Requested = filename;
				return Result;
			}

			std::filesystem::path Result;
			mutable std::filesystem::path Requested;
		};

		const auto path = std::filesystem::temp_directory_path() / "MixtureStrategyTest.log";
		auto resolver = std::make_shared<RecordingResolver>(path);
		{
			Opal::LogBuilder builder;
			builder.UseFileResolver(resolver).UseFileSink("configured.log");
		}
		EXPECT_EQ(resolver->Requested, std::filesystem::path("configured.log"));
		EXPECT_TRUE(std::filesystem::exists(path));
		std::filesystem::remove(path);
	}

	TEST(CoreTests, LoggerLookupUsesThreadLocalFastPath)
	{
		auto& registry = Opal::LogRegistry::Get();
		const auto before = registry.GetRegistryLookupCount();
		auto logger = registry.GetLogger("Tests/LoggingFastPath");
		const auto afterFirst = registry.GetRegistryLookupCount();
		for (size_t index = 0; index < 10000; ++index)
			EXPECT_EQ(registry.GetLogger("Tests/LoggingFastPath"), logger);

		EXPECT_EQ(afterFirst, before + 1);
		EXPECT_EQ(registry.GetRegistryLookupCount(), afterFirst);
	}

	TEST(CoreTests, LoggerLookupScalesAcrossThreads)
	{
		auto& registry = Opal::LogRegistry::Get();
		constexpr size_t ThreadCount = 8;
		constexpr size_t LookupsPerThread = 5000;
		const auto before = registry.GetRegistryLookupCount();

		std::vector<std::thread> threads;
		threads.reserve(ThreadCount);
		for (size_t threadIndex = 0; threadIndex < ThreadCount; ++threadIndex)
		{
			threads.emplace_back([&registry]
								 {
                for (size_t lookup = 0; lookup < LookupsPerThread; ++lookup)
                    registry.GetLogger("Tests/MultithreadedLogging"); });
		}
		for (auto& thread : threads)
			thread.join();

		EXPECT_LE(registry.GetRegistryLookupCount() - before, ThreadCount);
	}

	// --- Base.hpp Tests ---

	TEST(CoreTests, ScopeCreation)
	{
		auto scope = CreateScope<int>(42);
		EXPECT_NE(scope, nullptr);
		EXPECT_EQ(*scope, 42);
	}

	TEST(CoreTests, RefCreation)
	{
		auto ref = CreateRef<int>(100);
		EXPECT_NE(ref, nullptr);
		EXPECT_EQ(*ref, 100);
		EXPECT_EQ(ref.use_count(), 1);
		auto ref2 = ref;
		EXPECT_EQ(ref.use_count(), 2);
	}

	// --- Time.hpp Tests ---

	TEST(CoreTests, TimerFunctionality)
	{
		Timer timer;
		EXPECT_GE(timer.Elapsed(), 0.0f);

		// Sleep for a short duration to ensure timer advances
		// Note: Sleep might not be precise, so we check for > 0
		std::this_thread::sleep_for(std::chrono::milliseconds(10));

		EXPECT_GT(timer.Elapsed(), 0.001f);
		EXPECT_GT(timer.ElapsedMillis(), 1.0f);

		float delta = timer.Tick();
		EXPECT_GT(delta, 0.001f);

		// After tick, elapsed should be near 0 relative to previous Tick,
		// but it keeps counting.
		EXPECT_GE(timer.Elapsed(), 0.0f);
	}

	// --- LayerStack.hpp Tests ---

	class MockLayer : public Layer
	{
	public:
		MockLayer(const std::string& name) : Layer(name) {}

		void OnAttach() override
		{
			AttachCount++;
		}

		void OnDetach() override
		{
			DetachCount++;
		}

		void OnEvent(Event& event) override {}

		int AttachCount = 0;
		int DetachCount = 0;
	};

	TEST(CoreTests, EventDispatchSkipsRemovedAndNewLayers)
	{
		struct Receiver : MockLayer
		{
			Receiver() : MockLayer("Receiver") {}

			std::function<void()> Receive;

			void OnEvent(Event&) override
			{
				Receive();
			}
		};

		LayerStack stack;
		auto& first = stack.PushLayer<Receiver>();
		auto& second = stack.PushOverlay<Receiver>();
		first.Receive = []
		{ ADD_FAILURE(); };
		int calls = 0;
		second.Receive = [&]
		{
			if (++calls != 1)
				return;
			stack.PopLayer(&first);
			stack.PushLayer<Receiver>().Receive = [&]
			{ calls += 10; };
		};
		WindowCloseEvent event;
		stack.Dispatch(event);
		EXPECT_EQ(calls, 1);
		stack.Dispatch(event);
		EXPECT_EQ(calls, 12);
	}

	TEST(CoreTests, LayerStackPushPop)
	{
		LayerStack stack;
		auto layer1Owner = CreateScope<MockLayer>("Layer1");
		auto layer2Owner = CreateScope<MockLayer>("Layer2");
		auto overlay1Owner = CreateScope<MockLayer>("Overlay1");
		auto* layer1 = layer1Owner.get();
		auto* layer2 = layer2Owner.get();
		auto* overlay1 = overlay1Owner.get();

		stack.PushLayer(std::move(layer1Owner));
		stack.PushLayer(std::move(layer2Owner));
		stack.PushOverlay(std::move(overlay1Owner));

		// Order should be: Layer1, Layer2, Overlay1
		// Vector: [Layer1, Layer2, Overlay1]
		// LayerInsertIndex should point to Overlay1 (index 2)

		auto it = stack.begin();
		EXPECT_EQ(it->get(), layer1);
		EXPECT_EQ((++it)->get(), layer2);
		EXPECT_EQ((++it)->get(), overlay1);

		auto removedLayer = stack.PopLayer(layer1);
		// Expect: Layer2, Overlay1
		it = stack.begin();
		EXPECT_EQ(it->get(), layer2);
		EXPECT_EQ((++it)->get(), overlay1);

		auto removedOverlay = stack.PopOverlay(overlay1);
		// Expect: Layer2
		it = stack.begin();
		EXPECT_EQ(it->get(), layer2);
		EXPECT_EQ(stack.end(), ++it);

		EXPECT_EQ(removedLayer.get(), layer1);
		EXPECT_EQ(removedOverlay.get(), overlay1);
		stack.Shutdown();
		stack.Shutdown();
	}

	TEST(CoreTests, LayerStackIgnoresInvalidRemoval)
	{
		LayerStack stack;
		auto layerOwner = CreateScope<MockLayer>("Layer");
		auto overlayOwner = CreateScope<MockLayer>("Overlay");
		auto absent = CreateScope<MockLayer>("Absent");
		auto* layer = layerOwner.get();
		auto* overlay = overlayOwner.get();

		stack.PushLayer(std::move(layerOwner));
		stack.PushOverlay(std::move(overlayOwner));

		EXPECT_EQ(stack.PopLayer(absent.get()), nullptr);
		EXPECT_EQ(stack.PopOverlay(absent.get()), nullptr);
		EXPECT_EQ(stack.PopLayer(overlay), nullptr);
		EXPECT_EQ(stack.PopOverlay(layer), nullptr);

		EXPECT_EQ(layer->DetachCount, 0);
		EXPECT_EQ(overlay->DetachCount, 0);
		EXPECT_EQ(std::distance(stack.begin(), stack.end()), 2);

		auto removedLayer = stack.PopLayer(layer);
		auto removedOverlay = stack.PopOverlay(overlay);
		EXPECT_EQ(layer->DetachCount, 1);
		EXPECT_EQ(overlay->DetachCount, 1);
		EXPECT_NE(removedLayer, nullptr);
		EXPECT_NE(removedOverlay, nullptr);
		EXPECT_THROW(stack.PushLayer(nullptr), std::invalid_argument);
		EXPECT_THROW(stack.PushOverlay(nullptr), std::invalid_argument);
	}

	TEST(CoreTests, LayerStackConstructsOwnedLayersAndOverlays)
	{
		LayerStack stack;

		MockLayer& layer = stack.PushLayer<MockLayer>("ConstructedLayer");
		MockLayer& overlay = stack.PushOverlay<MockLayer>("ConstructedOverlay");

		EXPECT_EQ(layer.GetName(), "ConstructedLayer");
		EXPECT_EQ(overlay.GetName(), "ConstructedOverlay");
		EXPECT_EQ(layer.AttachCount, 1);
		EXPECT_EQ(overlay.AttachCount, 1);

		auto it = stack.begin();
		EXPECT_EQ(it->get(), &layer);
		EXPECT_EQ((++it)->get(), &overlay);
	}

	TEST(CoreTests, ApplicationExposesTypedLayerConstruction)
	{
		static_assert(requires(Application& application) {
			{ application.PushLayer<MockLayer>("Layer") } -> std::same_as<MockLayer&>;
			{ application.PushOverlay<MockLayer>("Overlay") } -> std::same_as<MockLayer&>;
		});
		SUCCEED();
	}

	// --- Application.hpp Tests ---

	TEST(CoreTests, CommandLineArgs)
	{
		const char* argv[] = {"app_name", "--arg1", "value1"};
		ApplicationCommandLineArgs args;
		args.Count = 3;
		args.Args = const_cast<char**>(argv);

		EXPECT_STREQ(args[0], "app_name");
		EXPECT_STREQ(args[1], "--arg1");
		EXPECT_STREQ(args[2], "value1");
	}

	TEST(CoreTests, CommandLineArgsRejectInvalidIndicesInReleaseBuilds)
	{
		char arg0[] = "app";
		char* values[] = {arg0};
		ApplicationCommandLineArgs args{1, values};
		EXPECT_THROW(args[-1], std::out_of_range);
		EXPECT_THROW(args[1], std::out_of_range);
		EXPECT_THROW((ApplicationCommandLineArgs{1, nullptr}[0]), std::out_of_range);
	}

	TEST(CoreTests, WindowRejectsInvalidDimensionsBeforePlatformStartup)
	{
		EXPECT_THROW(Window(WindowProps("Invalid", 0, 480)), std::invalid_argument);
	}

} // namespace Mixture::Tests

namespace Mixture::Tests
{
	TEST(CoreTests, FailedApplicationInitializationReleasesServicesForRetry)
	{
		ApplicationDescription invalid;
		invalid.Width = 0;
		for (int attempt = 0; attempt < 2; ++attempt)
		{
			EXPECT_THROW({ Application app(invalid); }, std::invalid_argument);
			EXPECT_FALSE(Application::IsCreated());
			EXPECT_FALSE(TaskSystem::IsInitialized());
			EXPECT_FALSE(AssetManager::Get().IsInitialized());
		}
	}
} // namespace Mixture::Tests
