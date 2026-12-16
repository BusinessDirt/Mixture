#include <Mixture.hpp>
#include <Mixture/Core/Entrypoint.hpp>

#include "MainLayer.hpp"
#include "UILayer.hpp"

namespace Mixture
{
    class ExampleApp final : public Application
    {
    public:
        explicit ExampleApp(const ApplicationDescription& appDescription)
            : Application(appDescription)
        {
            bool smokeTest = false;
            for (int i = 1; i < appDescription.Args.Count; ++i)
                if (std::string_view(appDescription.Args[i]) == "--smoke-test") smokeTest = true;
            PushLayer<MainLayer>(smokeTest);
            if (appDescription.EnableImGui) PushOverlay<UILayer>();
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
