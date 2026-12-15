#pragma once

#include "Core/Types.hpp"
#include "RHI/Device.hpp"
#include "RHI/Resources.hpp"
#include "Renderer/Renderer.hpp"
#include <vector>

namespace StrataEngine::Renderer {

class ClusteredLighting {
public:
    static constexpr u32 CLUSTERS_X = 16;
    static constexpr u32 CLUSTERS_Y = 16;
    static constexpr u32 CLUSTERS_Z = 32;
    static constexpr u32 MAX_LIGHTS_PER_CLUSTER = 8;

    struct ClusterGpuEntry {
        u32 count = 0;
        u32 lightIndices[MAX_LIGHTS_PER_CLUSTER] = {};
    };

    ClusteredLighting() = default;
    ~ClusteredLighting() { Shutdown(); }

    bool Initialize(u32 maxLights);
    void Shutdown() noexcept;

    void UpdateLights(const std::vector<LightData>& lights) noexcept;

private:
    void UpdateClustersCPU(const std::vector<LightData>& lights, u32 count) noexcept;
    bool LightAffectsCluster(const LightData& light, u32 x, u32 y, u32 z) const noexcept;

    u32 maxLights_ = 0;
    u32 clusterCount_ = 0;

    std::vector<ClusterGpuEntry> clusterData_;
    RHI::Handle lightBuffers_[RHI::GpuDevice::FRAME_COUNT] = {};
    RHI::Handle clusterBuffers_[RHI::GpuDevice::FRAME_COUNT] = {};
};

} // namespace StrataEngine::Renderer
