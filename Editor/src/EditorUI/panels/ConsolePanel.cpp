#include "EditorUI/panels/ConsolePanel.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <imgui.h>
#include <mutex>
#include <vector>

namespace StrataEngine {

namespace {

struct LogEntry {
    ConsolePanel::LogLevel level = ConsolePanel::LogLevel::Info;
    std::string text;
};

std::mutex g_logMutex;
std::vector<LogEntry> g_logs;

void PushLog(ConsolePanel::LogLevel level, const std::string& message) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_logs.push_back(LogEntry{ level, message });
    if (g_logs.size() > 1000) {
        g_logs.erase(g_logs.begin());
    }
}

bool ContainsCI(const std::string& text, const char* filter) {
    if (!filter || filter[0] == '\0') return true;
    std::string a = text;
    std::string b = filter;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return a.find(b) != std::string::npos;
}

} // namespace

void ConsolePanel::LogInfo(const std::string& message)    { PushLog(LogLevel::Info, message); }
void ConsolePanel::LogWarning(const std::string& message) { PushLog(LogLevel::Warning, message); }
void ConsolePanel::LogError(const std::string& message)   { PushLog(LogLevel::Error, message); }

void ConsolePanel::Clear() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_logs.clear();
}

bool ConsolePanel::ExportToFile(const std::string& path) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    std::ofstream out(path);
    if (!out.is_open()) return false;

    for (const auto& entry : g_logs) {
        const char* prefix = "[INFO] ";
        if (entry.level == LogLevel::Warning) prefix = "[WARN] ";
        else if (entry.level == LogLevel::Error) prefix = "[ERROR] ";
        out << prefix << entry.text << "\n";
    }
    return true;
}

std::vector<ConsolePanel::LogRecord> ConsolePanel::GetRecentLogs(size_t maxCount) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    std::vector<LogRecord> out;
    if (g_logs.empty() || maxCount == 0) return out;
    const size_t start = (g_logs.size() > maxCount) ? (g_logs.size() - maxCount) : 0;
    out.reserve(g_logs.size() - start);
    for (size_t i = start; i < g_logs.size(); ++i) {
        out.push_back(LogRecord{ g_logs[i].level, g_logs[i].text });
    }
    return out;
}

void ConsolePanel::Render() noexcept {
    if (ImGui::Begin("Console")) {
        if (ImGui::SmallButton("Clear")) Clear();
        ImGui::SameLine();
        if (ImGui::SmallButton("Export Log")) {
            if (ExportToFile("E:/StrataEngine/Content/strata_console.log")) {
                LogInfo("Log exportado a E:/StrataEngine/Content/strata_console.log");
            }
        }
        ImGui::SameLine();
        ImGui::Checkbox("Info", &showInfo_);
        ImGui::SameLine();
        ImGui::Checkbox("Warn", &showWarning_);
        ImGui::SameLine();
        ImGui::Checkbox("Error", &showError_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##ConsoleFilter", "Filtrar logs...", filterBuffer_, sizeof(filterBuffer_));
        ImGui::Separator();

        ImGui::BeginChild("ConsoleScrollRegion", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar);
        {
            std::lock_guard<std::mutex> lock(g_logMutex);
            for (const auto& entry : g_logs) {
                if (entry.level == LogLevel::Info    && !showInfo_)    continue;
                if (entry.level == LogLevel::Warning && !showWarning_) continue;
                if (entry.level == LogLevel::Error   && !showError_)   continue;
                if (!ContainsCI(entry.text, filterBuffer_))            continue;

                ImVec4 color(0.85f, 0.85f, 0.85f, 1.0f);
                const char* prefix = "[INFO] ";
                if (entry.level == LogLevel::Warning) {
                    color = ImVec4(0.95f, 0.80f, 0.25f, 1.0f);
                    prefix = "[WARN] ";
                } else if (entry.level == LogLevel::Error) {
                    color = ImVec4(0.95f, 0.35f, 0.35f, 1.0f);
                    prefix = "[ERROR] ";
                }
                ImGui::PushStyleColor(ImGuiCol_Text, color);
                ImGui::TextUnformatted((std::string(prefix) + entry.text).c_str());
                ImGui::PopStyleColor();
            }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                ImGui::SetScrollHereY(1.0f);
            }
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

} // namespace StrataEngine
