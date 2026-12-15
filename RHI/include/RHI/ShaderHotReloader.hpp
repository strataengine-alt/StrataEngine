#pragma once

#include "Core/PathResolver.hpp"
#include "Core/Types.hpp"
#include <chrono>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::RHI {

// Lightweight, zero-thread polling file watcher for Shaders/*.hlsl hot-reloading
class ShaderHotReloader {
public:
    void Initialize(f32 pollIntervalSec = 0.35f) {
        pollIntervalSec_ = pollIntervalSec;
        lastPollTime_ = std::chrono::steady_clock::now();
        timestamps_.clear();
        ScanDirectory(false);
        initialized_ = true;
    }

    // Returns true if one or more .hlsl files under Shaders/ changed since the last check
    bool PollChangedFiles(std::vector<std::string>& outChangedFiles) {
        outChangedFiles.clear();
        if (!initialized_) Initialize();

        const auto now = std::chrono::steady_clock::now();
        const f32 elapsed = std::chrono::duration<f32>(now - lastPollTime_).count();
        if (elapsed < pollIntervalSec_) return false;
        lastPollTime_ = now;

        return ScanDirectory(true, &outChangedFiles);
    }

    u32 GetReloadCount() const noexcept { return reloadCount_; }
    size_t GetWatchedFileCount() const noexcept { return timestamps_.size(); }

private:
    bool ScanDirectory(bool reportChanges, std::vector<std::string>* outChanged = nullptr) {
        namespace fs = std::filesystem;
        const fs::path shadersDir = Core::PathResolver::GetShadersDir();
        std::error_code ec;
        if (!fs::exists(shadersDir, ec) || !fs::is_directory(shadersDir, ec)) return false;

        bool anyChanged = false;
        for (const auto& entry : fs::recursive_directory_iterator(shadersDir, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec)) continue;
            const auto ext = entry.path().extension().string();
            if (ext != ".hlsl" && ext != ".hlsli") continue;

            const std::string key = entry.path().filename().string();
            const auto wt = entry.last_write_time(ec);
            if (ec) continue;

            auto it = timestamps_.find(key);
            if (it == timestamps_.end()) {
                timestamps_[key] = wt;
                if (reportChanges) {
                    anyChanged = true;
                    if (outChanged) outChanged->push_back(key);
                }
            } else if (it->second != wt) {
                it->second = wt;
                if (reportChanges) {
                    anyChanged = true;
                    if (outChanged) outChanged->push_back(key);
                }
            }
        }
        if (anyChanged) reloadCount_++;
        return anyChanged;
    }

    std::unordered_map<std::string, std::filesystem::file_time_type> timestamps_;
    std::chrono::steady_clock::time_point lastPollTime_{};
    f32  pollIntervalSec_ = 0.35f;
    u32  reloadCount_     = 0;
    bool initialized_     = false;
};

} // namespace StrataEngine::RHI
