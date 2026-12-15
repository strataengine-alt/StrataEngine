#pragma once

#include "Core/ECS.hpp"
#include "Core/StrataCompat.hpp"
#include "Core/Types.hpp"
#include "RHI/Device.hpp"
#include "RHI/Resources.hpp"
#include <memory>
#include <vector>

namespace StrataEngine::Renderer {

class ClusteredLighting;
class ShadowCache;
class RenderGraph;

struct RendererConfig {
    u32 shadowMapSize = 2048;
    u32 maxLights = 1024;
    u32 maxShadows = 16;
    bool enableTAA = true;
    bool enableSSAO = true;
};

struct alignas(16) LightData {
    Vec3 position = Vec3::Zero();
    f32 radius = 10.0f;
    Vec3 color = Vec3::One();
    f32 intensity = 1.0f;
    Vec3 direction = Vec3::Forward();
    u32 type = 0; // 0 = point, 1 = spot, 2 = directional
    f32 spotAngle = 45.0f;
    f32 spotInnerAngle = 30.0f;
    f32 _pad[2] = { 0.0f, 0.0f };
};

struct RenderStats {
    u32 drawCalls = 0;
    u32 triangles = 0;
    u32 vertices = 0;
    u32 lightsRendered = 0;
    u32 shadowsRendered = 0;
    f32 cpuTimeMs = 0.0f;
    f32 gpuTimeMs = 0.0f;
};

class Renderer {
public:
    Renderer();
    ~Renderer();

    bool Initialize(const RendererConfig& config);
    void Shutdown() noexcept;

    void BeginFrame() noexcept;
    void EndFrame() noexcept;

    void RenderScene(entt::registry* registry);

    void AddLight(const LightData& light);
    void ClearLights() noexcept;

    const RenderStats& GetStats() const noexcept { return stats_; }

private:
    RendererConfig config_;
    RenderStats stats_;

    std::unique_ptr<ClusteredLighting> clusteredLighting_;
    std::unique_ptr<ShadowCache> shadowCache_;
    std::unique_ptr<RenderGraph> renderGraph_;

    std::vector<LightData> lights_;
    bool initialized_ = false;
};

} // namespace StrataEngine::Renderer
