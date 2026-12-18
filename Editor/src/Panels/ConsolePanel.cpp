#include "Panels/ConsolePanel.hpp"

#include <imgui.h>

namespace Mixture
{
    ConsolePanel::ConsolePanel()
        : IEditorPanel("Console", true)
    {}

    void ConsolePanel::AddLog(LogLevel level, const std::string& message)
    {
        s_Logs.Add(level, message);
    }

    void ConsolePanel::ClearLogs()
    {
        s_Logs.Clear();
    }

    void ConsolePanel::OnDrawImGui()
    {
        ImGui::Begin(m_Name.c_str(), &m_IsOpen);

        // Toolbar Controls
        if (ImGui::Button("Clear")) ClearLogs();
        ImGui::SameLine();
        ImGui::Checkbox("Auto-Scroll", &m_AutoScroll);
        ImGui::SameLine(0.0f, 20.0f);

        const auto logs = s_Logs.Snapshot();
        uint32_t infoCount = 0, warnCount = 0, errCount = 0;
        {
            for (const auto& log : logs)
            {
                if (log.Level == LogLevel::Info) infoCount++;
                else if (log.Level == LogLevel::Warning) warnCount++;
                else if (log.Level == LogLevel::Error) errCount++;
            }
        }

        char infoLabel[32], warnLabel[32], errLabel[32];
        snprintf(infoLabel, sizeof(infoLabel), "Info (%u)", infoCount);
        snprintf(warnLabel, sizeof(warnLabel), "Warn (%u)", warnCount);
        snprintf(errLabel, sizeof(errLabel), "Error (%u)", errCount);

        ImGui::Checkbox(infoLabel, &m_ShowInfo); ImGui::SameLine();
        ImGui::Checkbox(warnLabel, &m_ShowWarnings); ImGui::SameLine();
        ImGui::Checkbox(errLabel, &m_ShowErrors); ImGui::SameLine(0.0f, 20.0f);

        ImGui::SetNextItemWidth(200);
        ImGui::InputText("Filter", m_FilterBuffer, sizeof(m_FilterBuffer));

        ImGui::Separator();

        // Log Window Scroll Region
        if (ImGui::BeginChild("LogScrollRegion", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar))
        {
            for (const auto& log : logs)
            {
                if (!log.Matches(m_ShowInfo, m_ShowWarnings, m_ShowErrors, m_FilterBuffer)) continue;

                ImVec4 color{ 1.0f, 1.0f, 1.0f, 1.0f };
                if (log.Level == LogLevel::Warning) color = ImVec4{ 1.0f, 0.8f, 0.2f, 1.0f };
                else if (log.Level == LogLevel::Error) color = ImVec4{ 1.0f, 0.3f, 0.3f, 1.0f };

                ImGui::PushStyleColor(ImGuiCol_Text, color);
                ImGui::Text("[%s] %s", log.Timestamp.c_str(), log.Message.c_str());
                ImGui::PopStyleColor();
            }

            if (m_AutoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
                ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();

        ImGui::End();
    }
}
