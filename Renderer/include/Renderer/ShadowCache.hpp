#pragma once

#include "Core/Types.hpp"
#include "Renderer/Renderer.hpp"
#include <vector>

namespace StrataEngine::Renderer {

class ShadowCache {
public:
    bool Initialize(u32 mapSize, u32 maxShadows) noexcept;
    void RenderShadowMaps(const std::vector<LightData>& lights) noexcept;
    u32 GetActiveShadowCount() const noexcept { return activeShadows_; }

private:
    u32 mapSize_ = 2048;
    u32 maxShadows_ = 16;
    u32 activeShadows_ = 0;
};

} // namespace StrataEngine::Renderer
