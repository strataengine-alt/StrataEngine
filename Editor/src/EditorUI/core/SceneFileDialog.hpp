#pragma once

#include <Windows.h>
#include <commdlg.h>
#include <cstring>
#include <filesystem>
#include <string>

#pragma comment(lib, "Comdlg32.lib")

namespace StrataEngine::EditorDetail {

inline std::string EnsureScenesDirectory(const std::string& dirPath) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p(dirPath);
    fs::create_directories(p, ec);
    return p.make_preferred().string();
}

inline bool EndsWithIgnoreCase(const std::string& str, const std::string& suffix) {
    if (str.size() < suffix.size()) return false;
    const size_t offset = str.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        char a = str[offset + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

inline std::string OpenSceneDialog(void* ownerHwnd, const std::string& initialDir) {
    const std::string nativeDir = EnsureScenesDirectory(initialDir);
    char fileBuffer[MAX_PATH] = {};

    OPENFILENAMEA ofn{};
    ofn.lStructSize     = sizeof(OPENFILENAMEA);
    ofn.hwndOwner       = static_cast<HWND>(ownerHwnd);
    ofn.lpstrFilter     = "Strata Scene (*.strata.json)\0*.strata.json\0JSON Files (*.json)\0*.json\0All Files (*.*)\0*.*\0";
    ofn.nFilterIndex    = 1;
    ofn.lpstrFile       = fileBuffer;
    ofn.nMaxFile        = MAX_PATH;
    ofn.lpstrInitialDir = nativeDir.c_str();
    ofn.lpstrTitle      = "Abrir Escena - Strata Engine";
    ofn.Flags           = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameA(&ofn)) {
        return std::string(fileBuffer);
    }
    return {};
}

inline std::string SaveSceneDialog(void* ownerHwnd, const std::string& initialDir, const std::string& defaultFileName = "nueva_escena.strata.json") {
    const std::string nativeDir = EnsureScenesDirectory(initialDir);
    char fileBuffer[MAX_PATH] = {};
    if (!defaultFileName.empty()) {
        std::strncpy(fileBuffer, defaultFileName.c_str(), MAX_PATH - 1);
    }

    OPENFILENAMEA ofn{};
    ofn.lStructSize     = sizeof(OPENFILENAMEA);
    ofn.hwndOwner       = static_cast<HWND>(ownerHwnd);
    ofn.lpstrFilter     = "Strata Scene (*.strata.json)\0*.strata.json\0JSON Files (*.json)\0*.json\0All Files (*.*)\0*.*\0";
    ofn.nFilterIndex    = 1;
    ofn.lpstrFile       = fileBuffer;
    ofn.nMaxFile        = MAX_PATH;
    ofn.lpstrInitialDir = nativeDir.c_str();
    ofn.lpstrDefExt     = "json";
    ofn.lpstrTitle      = "Guardar Escena - Strata Engine";
    ofn.Flags           = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;

    if (GetSaveFileNameA(&ofn)) {
        std::string result(fileBuffer);
        if (!EndsWithIgnoreCase(result, ".strata.json") && !EndsWithIgnoreCase(result, ".json")) {
            result += ".strata.json";
        }
        return result;
    }
    return {};
}

} // namespace StrataEngine::EditorDetail
