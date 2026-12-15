#include "Renderer/ShadowCache.hpp"
#include <algorithm>

namespace StrataEngine::Renderer {

bool ShadowCache::Initialize(u32 mapSize, u32 maxShadows) noexcept {
    mapSize_ = mapSize;
    maxShadows_ = maxShadows;
    activeShadows_ = 0;
    return true;
}

void ShadowCache::RenderShadowMaps(const std::vector<LightData>& lights) noexcept {
    activeShadows_ = static_cast<u32>(std::min<size_t>(lights.size(), maxShadows_));
}

} // namespace StrataEngine::Renderer
