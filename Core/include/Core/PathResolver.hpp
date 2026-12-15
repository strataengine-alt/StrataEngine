#pragma once

#include <cstdlib>
#include <filesystem>
#include <string>

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#endif

namespace StrataEngine::Core {

class PathResolver {
public:
    static std::filesystem::path GetExecutableDir() {
        namespace fs = std::filesystem;
#if defined(_WIN32)
        wchar_t buf[MAX_PATH * 4]{};
        DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
        if (len > 0 && len < std::size(buf)) {
            return fs::path(buf).parent_path();
        }
#endif
        std::error_code ec;
        return fs::current_path(ec);
    }

    static const std::filesystem::path& GetEngineRoot() {
        static const std::filesystem::path root = ResolveProjectRoot();
        return root;
    }

    static void SetActiveProjectRoot(const std::filesystem::path& projectRoot) {
        std::error_code ec;
        if (projectRoot.empty()) {
            ActiveProjectRootStorage().clear();
        } else {
            ActiveProjectRootStorage() = std::filesystem::weakly_canonical(projectRoot, ec);
            if (ec) ActiveProjectRootStorage() = projectRoot;
        }
    }

    static void ClearActiveProjectRoot() { ActiveProjectRootStorage().clear(); }
    static bool HasActiveProject() noexcept { return !ActiveProjectRootStorage().empty(); }

    static const std::filesystem::path& GetProjectRoot() {
        if (!ActiveProjectRootStorage().empty()) return ActiveProjectRootStorage();
        return GetEngineRoot();
    }

    static std::filesystem::path GetContentDir() {
        if (!ActiveProjectRootStorage().empty()) {
            std::error_code ec;
            auto c = ActiveProjectRootStorage() / "Content";
            if (std::filesystem::exists(c, ec)) return c;
            return ActiveProjectRootStorage();
        }
        return GetEngineRoot() / "Content";
    }

    static std::filesystem::path GetScenesDir() {
        if (!ActiveProjectRootStorage().empty()) {
            return ActiveProjectRootStorage() / "Scenes";
        }
        return GetEngineRoot() / "Content" / "Scenes";
    }

    static std::filesystem::path GetModelsDir() {
        return GetContentDir() / "Models";
    }

    static std::filesystem::path GetShadersDir() {
        return GetEngineRoot() / "Shaders";
    }

    static std::filesystem::path GetRuntimeExecutable() {
        namespace fs = std::filesystem;
        const fs::path exeDir = GetExecutableDir();

        // 1. Sibling next to editor executable (packaged / same bin dir)
        if (fs::exists(exeDir / "StrataRuntime.exe")) {
            return exeDir / "StrataRuntime.exe";
        }

        // 2. Match current build config (Debug / Release / RelWithDebInfo) in build/Runtime/<Config>/
        const std::string cfg = exeDir.filename().string();
        if (!cfg.empty()) {
            const fs::path buildCfg = GetEngineRoot() / "build" / "Runtime" / cfg / "StrataRuntime.exe";
            if (fs::exists(buildCfg)) return buildCfg;
        }

        // 3. Fallback search order
        const fs::path candidates[] = {
            GetEngineRoot() / "build" / "Runtime" / "Debug" / "StrataRuntime.exe",
            GetEngineRoot() / "build" / "Runtime" / "Release" / "StrataRuntime.exe",
            GetEngineRoot() / "build" / "Runtime" / "RelWithDebInfo" / "StrataRuntime.exe"
        };
        for (const auto& c : candidates) {
            if (fs::exists(c)) return c;
        }
        return GetEngineRoot() / "build" / "Runtime" / "Debug" / "StrataRuntime.exe";
    }

    static std::string Resolve(const std::filesystem::path& relativePath) {
        if (relativePath.is_absolute()) {
            return relativePath.generic_string();
        }
        std::error_code ec;
        const auto pProj = GetProjectRoot() / relativePath;
        if (std::filesystem::exists(pProj, ec)) return pProj.generic_string();
        return (GetEngineRoot() / relativePath).generic_string();
    }

private:
    static std::filesystem::path& ActiveProjectRootStorage() {
        static std::filesystem::path activeRoot;
        return activeRoot;
    }
    static std::filesystem::path ResolveProjectRoot() {
        namespace fs = std::filesystem;
        std::error_code ec;

        // 1. Explicit environment override (STRATA_PROJECT_ROOT)
        if (const char* envRoot = std::getenv("STRATA_PROJECT_ROOT"); envRoot && envRoot[0] != '\0') {
            fs::path p(envRoot);
            if (fs::exists(p, ec)) return fs::weakly_canonical(p, ec);
        }

        // 2. Walk up from executable directory looking for Content/ or CMakeLists.txt
        auto walkUp = [&](fs::path start) -> fs::path {
            fs::path cur = fs::weakly_canonical(start, ec);
            for (int depth = 0; depth < 8 && !cur.empty(); ++depth) {
                if (fs::exists(cur / "Content", ec) || fs::exists(cur / "CMakeLists.txt", ec)) {
                    return cur;
                }
                fs::path parent = cur.parent_path();
                if (parent == cur) break;
                cur = parent;
            }
            return {};
        };

        if (fs::path found = walkUp(GetExecutableDir()); !found.empty()) {
            return found;
        }
        if (fs::path found = walkUp(fs::current_path(ec)); !found.empty()) {
            return found;
        }

#if defined(STRATA_SOURCE_ROOT)
        {
            fs::path p(STRATA_SOURCE_ROOT);
            if (fs::exists(p, ec)) return fs::weakly_canonical(p, ec);
        }
#endif
        return GetExecutableDir();
    }
};

} // namespace StrataEngine::Core
