#pragma once

#include "Core/Types.hpp"
#include <string>

namespace StrataEngine::Renderer {

struct EnvironmentSettings {
    std::string hdrPath;
    bool        enabled     = true;
    bool        showSkybox  = true;
    f32  skyboxBlur  = 0.0f;
    f32         intensity   = 1.25f;
    f32         rotationDeg = 0.0f;

    bool HasHdr() const noexcept { return enabled && !hdrPath.empty(); }

    void SetHdr(const std::string& path) {
        hdrPath = path;
        enabled = !path.empty();
    }

    void ClearHdr() noexcept {
        hdrPath.clear();
    }
};

inline EnvironmentSettings& GetGlobalEnvironmentSettings() noexcept {
    static EnvironmentSettings s_env;
    return s_env;
}

} // namespace StrataEngine::Renderer
