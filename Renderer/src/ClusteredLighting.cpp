#include "Renderer/ClusteredLighting.hpp"
#include <algorithm>
#include <cstring>

namespace StrataEngine::Renderer {

bool ClusteredLighting::Initialize(u32 maxLights) {
    maxLights_ = std::max(1u, maxLights);
    clusterCount_ = CLUSTERS_X * CLUSTERS_Y * CLUSTERS_Z;
    clusterData_.resize(clusterCount_);

    auto& device = RHI::GpuDevice::Get();
    for (u32 f = 0; f < RHI::GpuDevice::FRAME_COUNT; ++f) {
        RHI::BufferDesc lightDesc{};
        lightDesc.size = sizeof(LightData) * maxLights_;
        lightDesc.usage = RHI::BufferUsage::Storage;
        lightDesc.cpuAccess = RHI::CpuAccess::Write;
        lightBuffers_[f] = device.CreateBuffer(lightDesc);

        RHI::BufferDesc clusterDesc{};
        clusterDesc.size = sizeof(ClusterGpuEntry) * clusterCount_;
        clusterDesc.usage = RHI::BufferUsage::Storage;
        clusterDesc.cpuAccess = RHI::CpuAccess::Write;
        clusterBuffers_[f] = device.CreateBuffer(clusterDesc);

        if (!lightBuffers_[f].Valid() || !clusterBuffers_[f].Valid()) {
            Shutdown();
            return false;
        }
    }
    return true;
}

void ClusteredLighting::Shutdown() noexcept {
    auto& device = RHI::GpuDevice::Get();
    for (u32 f = 0; f < RHI::GpuDevice::FRAME_COUNT; ++f) {
        if (lightBuffers_[f].Valid()) {
            device.DestroyBuffer(lightBuffers_[f]);
            lightBuffers_[f] = RHI::Handle{};
        }
        if (clusterBuffers_[f].Valid()) {
            device.DestroyBuffer(clusterBuffers_[f]);
            clusterBuffers_[f] = RHI::Handle{};
        }
    }
    clusterData_.clear();
}

void ClusteredLighting::UpdateLights(const std::vector<LightData>& lights) noexcept {
    auto& device = RHI::GpuDevice::Get();
    u32 frame = device.GetCurrentFrameIndex();
    u32 count = static_cast<u32>(std::min<size_t>(lights.size(), maxLights_));

    if (count > 0) {
        if (void* mapped = device.MapBuffer(lightBuffers_[frame])) {
            std::memcpy(mapped, lights.data(), sizeof(LightData) * count);
            device.UnmapBuffer(lightBuffers_[frame]);
        }
    }

    UpdateClustersCPU(lights, count);

    if (void* mapped = device.MapBuffer(clusterBuffers_[frame])) {
        std::memcpy(mapped, clusterData_.data(), sizeof(ClusterGpuEntry) * clusterCount_);
        device.UnmapBuffer(clusterBuffers_[frame]);
    }
}

void ClusteredLighting::UpdateClustersCPU(const std::vector<LightData>& lights, u32 count) noexcept {
    for (u32 z = 0; z < CLUSTERS_Z; ++z) {
        for (u32 y = 0; y < CLUSTERS_Y; ++y) {
            for (u32 x = 0; x < CLUSTERS_X; ++x) {
                u32 idx = z * CLUSTERS_Y * CLUSTERS_X + y * CLUSTERS_X + x;
                auto& entry = clusterData_[idx];
                entry.count = 0;

                for (u32 i = 0; i < count && entry.count < MAX_LIGHTS_PER_CLUSTER; ++i) {
                    if (LightAffectsCluster(lights[i], x, y, z)) {
                        entry.lightIndices[entry.count++] = i;
                    }
                }
            }
        }
    }
}

bool ClusteredLighting::LightAffectsCluster(const LightData& light, u32 x, u32 y, u32 z) const noexcept {
    constexpr f32 clusterSize = 10.0f;
    constexpr f32 halfSize = clusterSize * 0.5f;

    Vec3 center((x + 0.5f) * clusterSize, (y + 0.5f) * clusterSize, (z + 0.5f) * clusterSize);
    Vec3 minB = center - Vec3(halfSize, halfSize, halfSize);
    Vec3 maxB = center + Vec3(halfSize, halfSize, halfSize);

    Vec3 closest(
        std::clamp(light.position.x, minB.x, maxB.x),
        std::clamp(light.position.y, minB.y, maxB.y),
        std::clamp(light.position.z, minB.z, maxB.z)
    );

    Vec3 diff = light.position - closest;
    return diff.LengthSq() <= (light.radius * light.radius);
}

} // namespace StrataEngine::Renderer
