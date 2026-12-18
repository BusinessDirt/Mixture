#pragma once

#include "Panels/IEditorPanel.hpp"
#include "ConsoleLogs.hpp"

namespace Mixture
{
    /**
     * @brief Panel responsible for displaying real-time engine logs and diagnostics.
     */
    class ConsolePanel final : public IEditorPanel
    {
    public:
        ConsolePanel();
        ~ConsolePanel() override { OnDetach(); }
        void OnAttach() override { s_Logs.Attach(); }
        void OnDetach() override { s_Logs.Detach(); }

        void OnDrawImGui() override;

        /** Adds a log message to the console panel. */
        static void AddLog(LogLevel level, const std::string& message);

        /** Clears all log entries. */
        void ClearLogs();

    private:
        inline static ConsoleLogs s_Logs;

        bool m_ShowInfo = true;
        bool m_ShowWarnings = true;
        bool m_ShowErrors = true;
        bool m_AutoScroll = true;
        char m_FilterBuffer[256]{};
    };
}
