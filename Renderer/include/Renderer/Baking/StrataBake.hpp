#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "RHI/Resources.hpp"
#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace StrataEngine::Renderer {

// GPU-aligned 80-byte Irradiance Probe (SH L1 + Sky Visibility + Chebyshev Depth + Bent Normal + Sun Transfer)
struct alignas(16) BakedProbeGpu {
    f32 shL0AndSkyVis[4]       = { 0.0f, 0.0f, 0.0f, 1.0f }; // rgb = L0 indirect bounce, w = sky visibility [0..1]
    f32 shL1XAndMeanDist[4]    = { 0.0f, 0.0f, 0.0f, 10.0f };// rgb = L1 X, w = mean hit distance
    f32 shL1YAndMeanDistSq[4]  = { 0.0f, 0.0f, 0.0f, 100.0f };// rgb = L1 Y, w = mean hit distance^2 (Chebyshev)
    f32 shL1ZAndAO[4]          = { 0.0f, 0.0f, 0.0f, 1.0f }; // rgb = L1 Z, w = baked raytraced AO [0..1]
    f32 bentNormalAndSun[4]    = { 0.0f, 1.0f, 0.0f, 0.5f }; // xyz = bent normal (specular occ), w = sun bounce transfer
};
static_assert(sizeof(BakedProbeGpu) == 80, "BakedProbeGpu must be 80 bytes (5x float4).");

// 160-byte CB bound at register(b1) for real-time Baked GI + Physical Atmosphere + Open-World Height Fog (0% RT)
struct alignas(16) BakedGiVolumeCB {
    f32 boundsMinAndEnabled[4]    = { -12.0f, -2.0f, -12.0f, 0.0f }; // xyz = min, w = enabled (1/0)
    f32 boundsMaxAndIntensity[4]  = {  12.0f, 10.0f,  12.0f, 1.0f }; // xyz = max, w = indirect intensity
    u32 gridDimsAndFlags[4]       = { 1u, 1u, 1u, 0u };              // xyz = dims, w = probeCount (>0 means valid)
    f32 skyZenithAndIntensity[4]  = { 0.18f, 0.42f, 0.85f, 0.65f };  // rgb = sky zenith, w = sky relight intensity
    f32 skyHorizonAndSpecOcc[4]   = { 0.65f, 0.78f, 0.92f, 0.85f };  // rgb = sky horizon, w = bent-normal spec occlusion
    f32 groundAndChebyshev[4]     = { 0.16f, 0.14f, 0.12f, 1.0f };   // rgb = ground albedo bounce, w = chebyshev weight
    f32 sunBounceColorAndAmt[4]   = { 1.0f, 0.92f, 0.78f, 0.45f };   // rgb = dynamic sun bounce tint, w = sun bounce strength
    f32 sunDirAndDisk[4]          = { 0.40f, 0.78f, 0.48f, 6.5f };   // xyz = direction TO sun, w = sun disk intensity
    f32 fogParams0[4]             = { 0.0085f, 0.09f, 8.0f, 1.0f };  // x=density, y=heightFalloff, z=startDist, w=fogEnabled
    f32 fogParams1[4]             = { 0.76f, 0.85f, 1.0f, 0.85f };   // x=mieG, y=inScatter, z=physicalSkyEnabled, w=starfield
};
static_assert(sizeof(BakedGiVolumeCB) <= 256, "BakedGiVolumeCB must fit inside 256 bytes.");

struct StrataBakeConfig {
    u32  gridX            = 10;
    u32  gridY            = 6;
    u32  gridZ            = 10;
    u32  samplesPerProbe  = 96;
    u32  maxBounces       = 3;
    f32  boundsPadding    = 2.0f;
    bool autoFitBounds    = true;
    Vec3 customBoundsMin  = Vec3(-12.0f, -1.0f, -12.0f);
    Vec3 customBoundsMax  = Vec3( 12.0f,  9.0f,  12.0f);
    Vec3 sunDirection     = Vec3(-0.45f, -0.78f, -0.42f);
    Vec3 sunColor         = Vec3(1.0f, 0.94f, 0.84f);
    f32  sunIntensity     = 3.2f;
    Vec3 skyColor         = Vec3(0.35f, 0.55f, 0.90f);
};

struct BakedGiRuntimeSettings {
    bool enabled                 = true;
    f32  indirectIntensity       = 1.15f;
    f32  skyRelightIntensity     = 0.70f;
    f32  sunBounceIntensity      = 0.55f;
    f32  specularOcclusion       = 0.85f;
    bool chebyshevAntiLeak       = true;
    bool enableTimeOfDayRelight  = true;
    f32  timeOfDayHours          = 11.5f; // 0..24h continuous physical relighting without RT
};

struct BakedGiVolume {
    Vec3 boundsMin = Vec3(-12.0f, -1.0f, -12.0f);
    Vec3 boundsMax = Vec3( 12.0f,  9.0f,  12.0f);
    u32  gridX     = 0;
    u32  gridY     = 0;
    u32  gridZ     = 0;
    std::vector<BakedProbeGpu> probes;

    bool Valid() const noexcept {
        return gridX > 0 && gridY > 0 && gridZ > 0 &&
               probes.size() == static_cast<size_t>(gridX) * gridY * gridZ;
    }
};

struct BakeStats {
    u32 totalTriangles = 0;
    u32 totalProbes    = 0;
    u64 totalRays      = 0;
    f32 durationMs     = 0.0f;
    bool hasBakedData  = false;
};

// Optional callback so Editor/Runtime can feed glTF StaticMeshCache triangles without coupling Renderer -> Assets
struct BakeMeshInput {
    std::vector<Vec3> positions;
    std::vector<u32>  indices;
};
using BakeMeshResolver = std::function<bool(const MeshComponent& mc, BakeMeshInput& outMesh)>;

class StrataBakeSystem {
public:
    static StrataBakeSystem& Get() noexcept;

    StrataBakeConfig&       GetConfig() noexcept   { return config_; }
    BakedGiRuntimeSettings& GetSettings() noexcept { return settings_; }
    const BakeStats&        GetStats() const noexcept { return stats_; }
    const BakedGiVolume&    GetVolume() const noexcept { return volume_; }

    bool IsBaking() const noexcept { return isBaking_.load(std::memory_order_acquire); }
    f32  GetProgress() const noexcept { return progress_.load(std::memory_order_acquire); }

    // Synchronous multi-threaded BVH Path-Traced GI Bake (uses Core::JobSystem::ParallelFor)
    bool BakeScene(entt::registry* registry, const BakeMeshResolver& meshResolver = {});

    // Uploads the baked probe volume to VRAM (D3D12_HEAP_TYPE_DEFAULT)
    bool UploadToGpu();
    void ReleaseGpuResources() noexcept;

    // Binary .sbake serialization (portable & packable inside Game.spak)
    bool SaveToFile(const std::string& path) const;
    bool LoadFromFile(const std::string& path);

    // Builds the per-frame BakedGiVolumeCB (incorporating real-time Time-of-Day Relighting)
    BakedGiVolumeCB BuildRuntimeCB() const noexcept;
    RHI::Handle     GetProbeBufferHandle() const noexcept { return probeBuffer_; }
    bool            HasGpuData() const noexcept { return probeBuffer_.Valid() && volume_.Valid(); }

    // Computes physical sky/sun colors for any hour of day (0..24) for 0%-RT open-world relighting
    static void EvaluateTimeOfDayColors(
        f32 hour,
        Vec3& outSkyZenith,
        Vec3& outSkyHorizon,
        Vec3& outGroundBounce,
        Vec3& outSunBounceTint,
        f32&  outSunElevationFactor) noexcept;

private:
    StrataBakeSystem() = default;
    ~StrataBakeSystem() = default;

    StrataBakeConfig       config_{};
    BakedGiRuntimeSettings settings_{};
    BakedGiVolume          volume_{};
    BakeStats              stats_{};
    RHI::Handle            probeBuffer_{};
    std::atomic<bool>      isBaking_{ false };
    std::atomic<f32>       progress_{ 0.0f };
};

} // namespace StrataEngine::Renderer
