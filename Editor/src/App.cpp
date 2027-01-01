#include <Mixture.hpp>
#include <Mixture/Core/Entrypoint.hpp>

#include "MainLayer.hpp"
#include "SceneCommands.hpp"
#include "UILayer.hpp"
#include "SmokeLayer.hpp"
#include "BenchmarkOptions.hpp"
#include "Panels/ViewportPanel.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <chrono>

namespace Mixture
{
	using Clock = std::chrono::steady_clock;
	const auto EditorStart = Clock::now();

	// Collect completed-frame counters in memory. Emit only after sampling so
	// console and file I/O do not affect the measured frames.
	class BenchmarkLayer final : public Layer
	{
	public:
		explicit BenchmarkLayer(const MainLayer& scene) : Layer("Benchmark"), m_Scene(scene) {}

		void OnUpdate(float) override
		{
			auto& app = Application::Get();
			const auto& stats = app.GetRenderStats().GetStats();
			if (m_FirstUpdate == Clock::time_point{})
			{
				m_FirstUpdate = Clock::now();
				std::printf("MIX_BENCHMARK_V3 %.3f\n",
							std::chrono::duration<double, std::milli>(m_FirstUpdate - EditorStart).count());
			}
			if (!m_Scene.HasDrawnScene() || m_LastSubmission == stats.SubmittedFrames)
				return;
			if (m_LastSubmission == 0)
				std::printf("MIX_FIRST_DRAW %.3f\n",
							std::chrono::duration<double, std::milli>(Clock::now() - m_FirstUpdate).count());
			m_LastSubmission = stats.SubmittedFrames;
			const auto index = m_Window.Next();
			if (!index)
				return;
			m_Samples[*index] = stats;
			if (!m_Window.Complete())
				return;
			std::printf("MIX_API %s\n", stats.GraphicsAPI.c_str());
			for (const auto& sample : m_Samples)
			{
				std::printf("MIX_WORKER_PASSES %u\n", sample.ParallelPassCount);
				std::printf("MIX_RUNTIME %.6f %.6f %.6f %.6f %.6f %.6f %zu %zu %zu %zu\n",
							sample.FrameWaitMs, sample.ImageAcquireMs, sample.MaxRecordingQueueMs,
							sample.RecordingJoinMs, sample.PublicationMs, sample.EventToPresentMs.value_or(-1),
							sample.WorkerScratchPeakBytes, sample.DeclarationPeakBytes,
							sample.DeclarationFallbacks, sample.DeclarationExhaustions);
				std::printf("MIX_STATE_CALLS %zu\n", sample.NativeStateCalls);
			}
			for (const auto& sample : m_Samples)
				std::printf("MIX_FRAME %.6f %.6f %.3f %u %u %.6f %.6f %zu %.6f %.6f %zu %zu %zu %.6f\n",
							sample.FrameTimeMs, sample.GraphCompileMs,
							sample.HasSystemRAMUsage ? sample.SystemRAMUsageMB : -1.0f,
							sample.DrawCalls, sample.RenderPassCount, sample.RenderCpuMs,
							sample.GpuMs.value_or(-1), sample.TransientAllocations, sample.RecordingMs,
							sample.SubmissionMs, sample.DescriptorAllocations, sample.StagingBytes,
							sample.BarrierCalls, sample.FrameWaitMs);
			app.Close();
		}

	private:
		const MainLayer& m_Scene;
		Clock::time_point m_FirstUpdate{};

		std::array<RenderStatsData, BenchmarkWindow::Samples> m_Samples{};
		BenchmarkWindow m_Window;
		uint64_t m_LastSubmission = 0;
	};

	static void PopulateMaterialGrid(Scene& scene, bool distinct)
	{
		auto shared = Material::Create("Grid");
		for (int i = 0; i < 256; ++i)
		{
			auto entity = scene.CreateEntity("Tile " + std::to_string(i));
			auto material = distinct ? Material::Create("Tile") : shared;
			if (distinct)
				material->SetRoughness(0.1f + 0.8f * float(i) / 255.0f);
			entity.AddComponent<MeshRendererComponent>(material);
			auto& transform = entity.GetComponent<TransformComponent>();
			transform.Position = {(i % 16 - 7.5f) * 0.28f, (i / 16 - 7.5f) * 0.28f, -1.3f};
			transform.Scale = glm::vec3(0.18f);
		}
	}

	class ExampleApp final : public Application
	{
	public:
		explicit ExampleApp(const ApplicationDescription& appDescription)
			: Application(appDescription)
		{
			bool smokeTest = false, benchmark = false, stress = false;
			bool grid = false, distinct = false;
			bool saveFixture = false, openFixture = false, playFixture = false;
			auto workload = BenchmarkWorkload::Small();
			bool parallel = false;
			for (int i = 1; i < appDescription.Args.Count; ++i)
			{
				const std::string_view arg(appDescription.Args[i]);
				if (arg == "--playable-save")
					saveFixture = true;
				if (arg == "--playable-play")
				{
					playFixture = true;
					openFixture = true;
				}
				if (arg == "--playable-open")
					openFixture = true;
				if (arg == "--smoke-test")
					smokeTest = true;
				if (arg == "--stress-resources")
					stress = true;
				if (arg == "--shared-grid")
					grid = true;
				if (arg == "--distinct-grid")
					grid = distinct = true;
				if (arg == "--parallel-recording")
					parallel = true;
				if (arg == "--single-pass")
					workload = BenchmarkWorkload::Single();
				if (arg == "--many-pass")
					workload = BenchmarkWorkload::Many();
				if (arg == "--benchmark")
					benchmark = true;
			}
			workload.Parallel = parallel;
			auto& scene = PushLayer<MainLayer>(smokeTest, benchmark ? workload : BenchmarkWorkload::Small());
			const bool runBenchmark = ShouldRunBenchmark(benchmark, grid);
			if (runBenchmark && grid)
				PopulateMaterialGrid(*scene.GetScene(), distinct);
			auto* ui = appDescription.EnableImGui ? &PushOverlay<UILayer>(scene.GetScene()) : nullptr;
			if (ui)
				ui->SetSceneChanged([&scene](Ref<Scene> next)
									{ scene.SetScene(std::move(next)); });
			if (ui)
				ui->ConfigurePlay([&scene]
								  { return scene.CurrentActions(); }, smokeTest && playFixture);
			if (ui && smokeTest && (saveFixture || openFixture))
			{
				ui->Context().Defer([saveFixture](EditorContext& editor)
									{
                    const auto root=IAssetFileResolver::DefaultRoot();
                    if (saveFixture)
                    {
                        if (std::filesystem::exists(root/"Scene/Main.mxscene"))
                            throw std::runtime_error("Fixture requires a fresh scene");
                        auto mesh=ImportMeshFile("triangle.glb",root);
                        if (!mesh || !AssetRegistry::Get().RegisterAsset(*mesh))
                            throw std::runtime_error(mesh ? "Mesh registry conflict" : mesh.error());
                        auto world=editor.GetScene();
                        auto cube=world->GetEntityByName("Cube");
                        if (cube.IsValid())
                            world->DestroyEntity(cube);
                        auto parent=world->CreateEntityWithUUID(201,"Parent");
                        auto child=world->CreateEntityWithUUID(202,"Triangle");
                        child.SetParent(parent);
                        child.AddComponent<MeshRendererComponent>();
                        child.GetComponent<TransformComponent>().Position.x=0.25f;
                        if (!editor.Assign(202,{mesh->ID,AssetType::Mesh}) || !editor.Assign(202,{72,AssetType::Material}) ||
                            !editor.Assign(202,{103,AssetType::AudioClip}) || !editor.UndoAssignment() || !editor.RedoAssignment())
                            throw std::runtime_error("Fixture assignment failed");
                        SaveProjectScene(editor,root);
                    }
                    else
                        OpenProjectScene(editor,root);
                    auto child=editor.GetScene()->GetEntityByUUID(202);
                    if (!child.IsValid() || !child.HasParent() || child.GetParent().GetUUID()!=UUID(201) ||
                        child.GetComponent<TransformComponent>().Position.x!=0.25f)
                        throw std::runtime_error("Fixture hierarchy mismatch");
                    const auto& mesh=child.GetComponent<MeshRendererComponent>();
                    OPAL_INFO("Scene","Playable mesh {} material {}",static_cast<uint64_t>(mesh.MeshID),static_cast<uint64_t>(mesh.MaterialID)); });
			}
			if (smokeTest && stress)
				PushOverlay<SmokeLayer>(ui ? ui->GetPanel<ViewportPanel>() : nullptr);
			if (runBenchmark && !smokeTest)
				PushOverlay<BenchmarkLayer>(scene);
		}
	};

	Application* CreateApplication(ApplicationCommandLineArgs args)
	{
		ApplicationDescription desc = ApplicationDescription();
		desc.Name = "ExampleApp";
		desc.Width = 1280;
		desc.Height = 720;
		desc.Version = "1.0.0";
#if defined(OPAL_PLATFORM_DARWIN)
		desc.API = RHI::GraphicsAPI::Metal;
#else
		desc.API = RHI::GraphicsAPI::Vulkan;
#endif
		desc.EnableImGui = true;
		for (int i = 1; i < args.Count; ++i)
		{
			const std::string_view option(args[i]);
#if defined(OPAL_DIST)
			if (const auto* error = BenchmarkError(option, false))
			{
				std::fprintf(stderr, "%s\n", error);
				std::exit(EXIT_FAILURE);
			}
#endif
			if (option == "--vulkan")
				desc.API = RHI::GraphicsAPI::Vulkan;
			if (option == "--no-ui")
				desc.EnableImGui = false;
		}
		desc.Args = args;

		const auto app = new ExampleApp(desc);
		return app;
	}
} // namespace Mixture
