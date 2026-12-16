#include <Mixture.hpp>
#include <Mixture/Core/Entrypoint.hpp>

#include "MainLayer.hpp"
#include "UILayer.hpp"
#include <cstdio>

namespace Mixture
{
    // Collect completed-frame counters in memory. Emit only after sampling so
    // console and file I/O do not affect the measured frames.
    class BenchmarkLayer final : public Layer
    {
    public:
        BenchmarkLayer() : Layer("Benchmark") {}

        void OnUpdate(float) override
        {
            auto& app = Application::Get();
            const auto& stats = app.GetRenderStats().GetStats();
            if (++m_Frames <= 120) return;
            m_Samples[m_Frames - 121] = { stats.FrameTimeMs, stats.GraphCompileMs,
                stats.SystemRAMUsageMB, stats.DrawCalls, stats.RenderPassCount };
            if (m_Frames != 120 + m_Samples.size()) return;
            for (const auto& sample : m_Samples)
                std::printf("MIX_FRAME %.6f %.6f %.3f %u %u\n", sample.FrameMs, sample.CompileMs,
                    sample.RamMB, sample.Draws, sample.Passes);
            app.Close();
        }

    private:
        struct Sample { float FrameMs, CompileMs, RamMB; uint32_t Draws, Passes; };
        std::array<Sample, 600> m_Samples{};
        size_t m_Frames = 0;
    };

    class ExampleApp final : public Application
    {
    public:
        explicit ExampleApp(const ApplicationDescription& appDescription)
            : Application(appDescription)
        {
            bool smokeTest = false, benchmark = false;
            for (int i = 1; i < appDescription.Args.Count; ++i)
            {
                const std::string_view arg(appDescription.Args[i]);
                if (arg == "--smoke-test") smokeTest = true;
                if (arg == "--benchmark") benchmark = true;
            }
            PushLayer<MainLayer>(smokeTest);
            if (appDescription.EnableImGui) PushOverlay<UILayer>();
            if (benchmark && !smokeTest) PushOverlay<BenchmarkLayer>();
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
        desc.Args = args;

        const auto app = new ExampleApp(desc);
        return app;
    }
}
