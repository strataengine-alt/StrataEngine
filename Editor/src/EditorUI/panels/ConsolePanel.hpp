#pragma once

#include <string>
#include <vector>

namespace StrataEngine {

class ConsolePanel {
public:
    enum class LogLevel { Info, Warning, Error };

    struct LogRecord {
        LogLevel    level = LogLevel::Info;
        std::string text;
    };

    static void LogInfo(const std::string& message);
    static void LogWarning(const std::string& message);
    static void LogError(const std::string& message);
    static void Clear();
    static bool ExportToFile(const std::string& path);
    static std::vector<LogRecord> GetRecentLogs(size_t maxCount = 50);

    void Render() noexcept;

private:
    bool showInfo_    = true;
    bool showWarning_ = true;
    bool showError_   = true;
    char filterBuffer_[128] = {};
};

} // namespace StrataEngine
