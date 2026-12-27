#pragma once

#include "Assets/Pipeline/AssetPipelineIR.hpp"
#include "Core/PathResolver.hpp"

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace StrataEngine::Assets::Pipeline {

struct ResolvedTexture {
    bool                        is_embedded   = false;
    std::filesystem::path       disk_path;
    const std::vector<uint8_t>* embedded_data = nullptr;

    bool Valid() const noexcept { return is_embedded || !disk_path.empty(); }
};

// Priority-ordered texture path resolver:
// 1. Embedded binary blob (.glb / .fbx with embedded media)
// 2. Direct relative path from model directory, ProjectRoot, or EngineRoot
// 3. Stripped filename search in model_dir and common DCC subfolders (textures/, Textures/, maps/)
// 4. Empty -> caller assigns default 1x1 fallback texture
inline ResolvedTexture ResolveTexturePath(const TextureRefIR& ref, const std::filesystem::path& model_path) noexcept {
    namespace fs = std::filesystem;
    ResolvedTexture out{};

    if (!ref.embedded_bytes.empty()) {
        out.is_embedded   = true;
        out.embedded_data = &ref.embedded_bytes;
        return out;
    }
    if (ref.uri.empty()) return out;

    std::error_code ec;
    std::string clean_uri = ref.uri;
    std::replace(clean_uri.begin(), clean_uri.end(), '\\', '/');
    fs::path raw_p(clean_uri);
    fs::path model_dir = model_path.parent_path();

    auto tryPath = [&](const fs::path& candidate) -> bool {
        if (!candidate.empty() && fs::exists(candidate, ec) && fs::is_regular_file(candidate, ec)) {
            fs::path canon = fs::weakly_canonical(candidate, ec);
            out.disk_path = ec ? candidate : canon;
            return true;
        }
        return false;
    };

    if (tryPath(model_dir / raw_p)) return out;
    if (tryPath(raw_p)) return out;
    if (tryPath(Core::PathResolver::GetProjectRoot() / raw_p)) return out;
    if (tryPath(Core::PathResolver::GetEngineRoot() / raw_p)) return out;

    const fs::path filename = raw_p.filename();
    if (!filename.empty()) {
        const fs::path search_dirs[] = {
            model_dir,
            model_dir / "textures",
            model_dir / "Textures",
            model_dir / "maps",
            model_dir.parent_path() / "textures",
            model_dir.parent_path() / "Textures"
        };
        for (const auto& dir : search_dirs) {
            if (tryPath(dir / filename)) return out;
        }
    }

    return out;
}

} // namespace StrataEngine::Assets::Pipeline
