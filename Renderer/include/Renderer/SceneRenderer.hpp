#pragma once

#include "Core/ECS.hpp"
#include "Core/SpriteAsset.hpp"
#include "Core/Types.hpp"
#include "Occlusion/OcclusionSettings.hpp"
#include "RHI/Device.hpp"
#include "RHI/FrameGraph.hpp"
#include "RHI/Resources.hpp"
#include "RHI/ShaderCompiler.hpp"
#include "RHI/ShaderHotReloader.hpp"
#include "RHI/TextureLoader.hpp"
#include "Renderer/Baking/StrataBake.hpp"
#include "Renderer/CinematicCameraSettings.hpp"
#include "Renderer/EnvironmentSettings.hpp"
#include "Renderer/Occlusion/DecimaOcclusionPipeline.hpp"
#include "Renderer/Occlusion/FoxSoftwareOcclusion.hpp"
#include "Renderer/OpenWorld/AtmosphereSettings.hpp"
#include "Renderer/OpenWorld/WorldPartition.hpp"
#include "Renderer/PostProcessSettings.hpp"
#include "Renderer/ScenePostPass.hpp"
#include "Renderer/ScenePostShaders.hpp"
#include "Renderer/SceneRenderTypes.hpp"
#include "Renderer/SceneShaders.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <vector>

namespace StrataEngine::Renderer {

class SceneRenderer {
public:
    static constexpr u32 kShadowMapSize    = 2048;
    static constexpr u32 kShadowGridDim    = 4;
    static constexpr u32 kShadowTileSize   = kShadowMapSize / kShadowGridDim;
    static constexpr u32 kMaxShadowLights  = kShadowGridDim * kShadowGridDim;
    static constexpr u32 kMaxLights        = 128;
    static constexpr u32 kClusterX         = 16;
    static constexpr u32 kClusterY         = 9;
    static constexpr u32 kClusterZ         = 24;
    static constexpr u32 kTotalClusters    = kClusterX * kClusterY * kClusterZ;
    static constexpr u32 kMaxGlobalIndices = kTotalClusters * 32;
    static constexpr u32 kMaxDrawCalls     = 8192;
    static constexpr u32 kCbFrameCount     = 3;
    static constexpr u32 kCbStride         = 1536;

    bool strataGiEnabled   = true;
    int  strataGiMode      = 0; // 0 = Legacy (2.5D Radiance Cascades), 1 = CWBVH Software RT GI
    bool strataGi15HzBayer = false;
    bool strataGiDebugOnly = false;
    f32  strataGiIntensity = 0.85f;
    f32  strataGiRadius    = 3.5f;

    bool useDifferentialShadowCache = true;
    bool staticShadowCacheValid     = false;
    bool useClusteredLighting       = true;
    bool shadowsEnabled             = true;
    Vec3 lightDir                   = Vec3(0.55f, 0.80f, 0.35f);
    f32  lightDiffuse               = 0.85f;
    f32  lightAmbient               = 0.20f;
    f32  globalRainWetness          = 0.0f;

    ~SceneRenderer() { Shutdown(); }

    bool IsInitialized() const noexcept { return initialized_; }
    u32  GetWidth() const noexcept { return width_; }
    u32  GetHeight() const noexcept { return height_; }

    void InvalidateStaticShadowCache() noexcept { staticShadowCacheValid = false; }

    RHI::DescriptorHandle GetDisplaySrv(bool /*postActive*/) const noexcept {
        if (usedAaTarget_ && aaSrv_.Valid()) return aaSrv_;
        return finalSrv_.Valid() ? finalSrv_ : colorSrv_;
    }

    bool Initialize(u32 width, u32 height) {
        if (initialized_) return true;
        width_        = std::max(16u, width);
        height_       = std::max(16u, height);
        renderWidth_  = width_;
        renderHeight_ = height_;
        activeMsaaSamples_ = 1u;
        activeMsaaQuality_ = 0u;
        frameGraph_.ClearResources();
        hasFinalFrame_ = false;
        usedAaTarget_  = false;
        staticShadowCacheValid = false;
        clustersBuilt_ = false;
        decimaHasValidHiZ_ = false;
        cbFrameIndex_ = 0;
        giFrameCounter_ = 0;
        startTime_ = std::chrono::steady_clock::now();
        lastRenderTime_ = startTime_;

        if (!CreateResolutionDependentTargets(width_, height_, renderWidth_, renderHeight_, activeMsaaSamples_, activeMsaaQuality_, true)) return false;
        if (!CreateShadowTargets()) return false;
        if (!CreatePipelinesAndMeshes()) return false;
        decimaOcclusion_.Initialize(width_, height_);

        RHI::TextureLoader::Get().GetDefaultWhiteSrv();
        RHI::TextureLoader::Get().GetDefaultNormalSrv();

        RHI::TextureLoader::Get().PrewarmDefaults();
        initialized_ = true;
        return true;
    }

    bool Resize(u32 newWidth, u32 newHeight) {
        if (!initialized_) return false;
        newWidth  = std::max(64u, newWidth);
        newHeight = std::max(64u, newHeight);
        if (newWidth > 4096u || newHeight > 4096u) {
            const f32 kScale = std::min(4096.0f / static_cast<f32>(newWidth), 4096.0f / static_cast<f32>(newHeight));
            newWidth  = std::max(64u, static_cast<u32>(std::round(static_cast<f32>(newWidth)  * kScale)));
            newHeight = std::max(64u, static_cast<u32>(std::round(static_cast<f32>(newHeight) * kScale)));
        }
        if (newWidth == width_ && newHeight == height_) return true;

        width_  = newWidth;
        height_ = newHeight;
        return RebuildForCurrentAntiAliasing(true);
    }

    static bool& ForceShaderReloadFlag() noexcept {
        static bool s_forceReload = false;
        return s_forceReload;
    }
    static void RequestForceShaderReload() noexcept {
        ForceShaderReloadFlag() = true;
    }

    void Shutdown() noexcept {
        if (!initialized_) return;
        auto& gpu = RHI::GpuDevice::Get();
        gpu.WaitForGPU();

        decimaOcclusion_.Shutdown();
        ReleaseGpuPickingResources();
        frameGraph_.ClearResources();

        if (constantBuffer_.Valid()) {
            if (cbMappedPtr_) { gpu.UnmapBuffer(constantBuffer_); cbMappedPtr_ = nullptr; }
            gpu.DestroyBuffer(constantBuffer_);
            constantBuffer_ = {};
        }
        if (giCbBuffer_.Valid()) {
            if (giCbMappedPtr_) { gpu.UnmapBuffer(giCbBuffer_); giCbMappedPtr_ = nullptr; }
            gpu.DestroyBuffer(giCbBuffer_);
            giCbBuffer_ = {};
        }
        if (clusterCbBuffer_.Valid()) {
            if (clusterCbMappedPtr_) { gpu.UnmapBuffer(clusterCbBuffer_); clusterCbMappedPtr_ = nullptr; }
            gpu.DestroyBuffer(clusterCbBuffer_);
            clusterCbBuffer_ = {};
        }
        if (lightsBuffer_.Valid()) {
            if (lightsMappedPtr_) { gpu.UnmapBuffer(lightsBuffer_); lightsMappedPtr_ = nullptr; }
            gpu.DestroyBuffer(lightsBuffer_);
            lightsBuffer_ = {};
        }
        if (bakedGiCbBuffer_.Valid()) {
            if (bakedGiCbMappedPtr_) { gpu.UnmapBuffer(bakedGiCbBuffer_); bakedGiCbMappedPtr_ = nullptr; }
            gpu.DestroyBuffer(bakedGiCbBuffer_);
            bakedGiCbBuffer_ = {};
        }
        if (dummyProbeBuffer_.Valid()) {
            gpu.DestroyBuffer(dummyProbeBuffer_);
            dummyProbeBuffer_ = {};
        }
        if (clusterAabbBuffer_.Valid())     { gpu.DestroyBuffer(clusterAabbBuffer_);     clusterAabbBuffer_ = {}; }
        if (clusterGridBuffer_.Valid())     { gpu.DestroyBuffer(clusterGridBuffer_);     clusterGridBuffer_ = {}; }
        if (lightIndicesBuffer_.Valid())    { gpu.DestroyBuffer(lightIndicesBuffer_);    lightIndicesBuffer_ = {}; }
        if (globalCounterBuffer_.Valid())   { gpu.DestroyBuffer(globalCounterBuffer_);   globalCounterBuffer_ = {}; }
        if (counterZeroBuffer_.Valid())     { gpu.DestroyBuffer(counterZeroBuffer_);     counterZeroBuffer_ = {}; }
        if (buildClustersPipeline_.Valid()) { gpu.DestroyPipeline(buildClustersPipeline_); buildClustersPipeline_ = {}; }
        if (cullLightsPipeline_.Valid())    { gpu.DestroyPipeline(cullLightsPipeline_);    cullLightsPipeline_ = {}; }

        if (giCascadePipeline_.Valid())    { gpu.DestroyPipeline(giCascadePipeline_);   giCascadePipeline_ = {}; }
        if (giCompositePipeline_.Valid())  { gpu.DestroyPipeline(giCompositePipeline_); giCompositePipeline_ = {}; }
        if (aaPipeline_.Valid())           { gpu.DestroyPipeline(aaPipeline_);          aaPipeline_ = {}; }
        if (skyboxPipeline_.Valid())       { gpu.DestroyPipeline(skyboxPipeline_);      skyboxPipeline_ = {}; }

        DestroyMsaaPipelines();
        DestroyResolutionDependentTargets();
        for (int i = 0; i < 2; ++i) {
            if (giSrvs_[i].Valid())        { gpu.FreeCbvSrvUav(giSrvs_[i].cpuPtr);      giSrvs_[i] = {}; }
            if (giRtvs_[i].Valid())        { gpu.FreeRtv(giRtvs_[i].cpuPtr);            giRtvs_[i] = {}; }
        }
        if (finalSrv_.Valid())             { gpu.FreeCbvSrvUav(finalSrv_.cpuPtr);       finalSrv_ = {}; }
        if (finalRtv_.Valid())             { gpu.FreeRtv(finalRtv_.cpuPtr);             finalRtv_ = {}; }
        if (aaSrv_.Valid())                { gpu.FreeCbvSrvUav(aaSrv_.cpuPtr);          aaSrv_ = {}; }
        if (aaRtv_.Valid())                { gpu.FreeRtv(aaRtv_.cpuPtr);                aaRtv_ = {}; }
        if (depthSrv_.Valid())             { gpu.FreeCbvSrvUav(depthSrv_.cpuPtr);       depthSrv_ = {}; }
        if (depthDsv_.Valid())             { gpu.FreeDsv(depthDsv_.cpuPtr);             depthDsv_ = {}; }
        if (colorRtv_.Valid())             { gpu.FreeRtv(colorRtv_.cpuPtr);             colorRtv_ = {}; }
        if (msaaColorRtv_.Valid())         { gpu.FreeRtv(msaaColorRtv_.cpuPtr);         msaaColorRtv_ = {}; }
        if (msaaDepthDsv_.Valid())         { gpu.FreeDsv(msaaDepthDsv_.cpuPtr);         msaaDepthDsv_ = {}; }
        if (staticShadowDsv_.Valid())      { gpu.FreeDsv(staticShadowDsv_.cpuPtr);      staticShadowDsv_ = {}; }
        if (dynamicShadowDsv_.Valid())     { gpu.FreeDsv(dynamicShadowDsv_.cpuPtr);     dynamicShadowDsv_ = {}; }

        if (gizmoVB_.Valid())              { gpu.DestroyBuffer(gizmoVB_);              gizmoVB_ = {}; }
        if (gridVB_.Valid())               { gpu.DestroyBuffer(gridVB_);               gridVB_ = {}; }
        if (cubeVB_.Valid())               { gpu.DestroyBuffer(cubeVB_);               cubeVB_ = {}; }
        if (cubeIB_.Valid())               { gpu.DestroyBuffer(cubeIB_);               cubeIB_ = {}; }
        if (spriteQuadVB_.Valid())         { gpu.DestroyBuffer(spriteQuadVB_);         spriteQuadVB_ = {}; }
        if (spriteQuadIB_.Valid())         { gpu.DestroyBuffer(spriteQuadIB_);         spriteQuadIB_ = {}; }
        if (solidPipeline_.Valid())        { gpu.DestroyPipeline(solidPipeline_);        solidPipeline_ = {}; }
        if (translucentPipeline_.Valid())  { gpu.DestroyPipeline(translucentPipeline_);  translucentPipeline_ = {}; }
        if (additivePipeline_.Valid())     { gpu.DestroyPipeline(additivePipeline_);     additivePipeline_ = {}; }
        if (wireframePipeline_.Valid())    { gpu.DestroyPipeline(wireframePipeline_);    wireframePipeline_ = {}; }
        if (linePipeline_.Valid())         { gpu.DestroyPipeline(linePipeline_);       linePipeline_ = {}; }
        if (gizmoPipeline_.Valid())        { gpu.DestroyPipeline(gizmoPipeline_);      gizmoPipeline_ = {}; }
        if (shadowPipeline_.Valid())       { gpu.DestroyPipeline(shadowPipeline_);     shadowPipeline_ = {}; }
        if (staticShadowTarget_.Valid())   { gpu.DestroyTexture(staticShadowTarget_);  staticShadowTarget_ = {}; }
        if (dynamicShadowTarget_.Valid())  { gpu.DestroyTexture(dynamicShadowTarget_); dynamicShadowTarget_ = {}; }
        if (colorSrv_.Valid())             { gpu.FreeCbvSrvUav(colorSrv_.cpuPtr);      colorSrv_ = {}; }
        if (staticShadowSrv_.Valid())      { gpu.FreeCbvSrvUav(staticShadowSrv_.cpuPtr);  staticShadowSrv_ = {}; }
        if (dynamicShadowSrv_.Valid())     { gpu.FreeCbvSrvUav(dynamicShadowSrv_.cpuPtr); dynamicShadowSrv_ = {}; }

        initialized_ = false;
        hasFinalFrame_ = false;
        usedAaTarget_ = false;
        staticShadowCacheValid = false;
        clustersBuilt_ = false;
        decimaHasValidHiZ_ = false;
    }

    // viewMode: 0 = Lit, 1 = Normals, 2 = Wireframe
    void RenderScene(
        entt::registry* registry,
        const SceneCameraView& camera,
        const SceneRenderOptions& options,
        Mat4& outLastViewProj) noexcept
    {
        if (!initialized_ || !registry || !cbMappedPtr_ || !giCbMappedPtr_ || !lightsMappedPtr_ || !clusterCbMappedPtr_) return;

        const u32 viewMode      = options.viewMode;
        const f32 displayAspect = options.displayAspect;

        PollShaderHotReload();
        RebuildForCurrentAntiAliasing(false);

        auto& gpu = RHI::GpuDevice::Get();
        auto* cmd = gpu.GetCommandList();
        const auto* colorTex         = gpu.GetTexture(colorTarget_);
        const auto* finalTex         = gpu.GetTexture(finalTarget_);
        const auto* aaTex            = gpu.GetTexture(aaTarget_);
        const auto* giTex0           = gpu.GetTexture(giTargets_[0]);
        const auto* giTex1           = gpu.GetTexture(giTargets_[1]);
        const auto* depthTex         = gpu.GetTexture(depthTarget_);
        const auto* msaaColorTex     = (activeMsaaSamples_ > 1u) ? gpu.GetTexture(msaaColorTarget_) : nullptr;
        const auto* msaaDepthTex     = (activeMsaaSamples_ > 1u) ? gpu.GetTexture(msaaDepthTarget_) : nullptr;
        const auto* staticShadowTex  = gpu.GetTexture(staticShadowTarget_);
        const auto* dynamicShadowTex = gpu.GetTexture(dynamicShadowTarget_);

        const bool useMsaa = (activeMsaaSamples_ > 1u && msaaColorTex && msaaDepthTex &&
                              solidPipelineMsaa_.Valid() && wireframePipelineMsaa_.Valid() && linePipelineMsaa_.Valid());

        const auto* solidPipe        = gpu.GetPipeline(useMsaa
            ? (viewMode == 2u ? wireframePipelineMsaa_ : solidPipelineMsaa_)
            : (viewMode == 2u ? wireframePipeline_     : solidPipeline_));
        const auto* translucentPipe  = gpu.GetPipeline(useMsaa
            ? (viewMode == 2u ? wireframePipelineMsaa_ : (translucentPipelineMsaa_.Valid() ? translucentPipelineMsaa_ : solidPipelineMsaa_))
            : (viewMode == 2u ? wireframePipeline_     : (translucentPipeline_.Valid() ? translucentPipeline_ : solidPipeline_)));
        const auto* additivePipe     = gpu.GetPipeline(useMsaa
            ? (viewMode == 2u ? wireframePipelineMsaa_ : (additivePipelineMsaa_.Valid() ? additivePipelineMsaa_ : solidPipelineMsaa_))
            : (viewMode == 2u ? wireframePipeline_     : (additivePipeline_.Valid() ? additivePipeline_ : solidPipeline_)));
        const auto* linePipe         = gpu.GetPipeline(useMsaa ? linePipelineMsaa_ : linePipeline_);
        const auto* skyboxPipe       = gpu.GetPipeline(useMsaa ? skyboxPipelineMsaa_ : skyboxPipeline_);
        const auto* shadowPipe       = gpu.GetPipeline(shadowPipeline_);
        const auto* giCascadePipe    = gpu.GetPipeline(giCascadePipeline_);
        const auto* giCompPipe       = gpu.GetPipeline(giCompositePipeline_);
        const auto* aaPipe           = gpu.GetPipeline(aaPipeline_);
        const auto* buildClustersPso = gpu.GetPipeline(buildClustersPipeline_);
        const auto* cullLightsPso    = gpu.GetPipeline(cullLightsPipeline_);
        const auto* cbBuf            = gpu.GetBuffer(constantBuffer_);
        const auto* giCbBuf          = gpu.GetBuffer(giCbBuffer_);
        const auto* clusterCbBuf     = gpu.GetBuffer(clusterCbBuffer_);
        const auto* lightsBuf        = gpu.GetBuffer(lightsBuffer_);
        const auto* aabbBuf          = gpu.GetBuffer(clusterAabbBuffer_);
        const auto* gridBuf          = gpu.GetBuffer(clusterGridBuffer_);
        const auto* indicesBuf       = gpu.GetBuffer(lightIndicesBuffer_);
        const auto* counterBuf       = gpu.GetBuffer(globalCounterBuffer_);
        const auto* zeroBuf          = gpu.GetBuffer(counterZeroBuffer_);
        const auto* defaultVB        = gpu.GetBuffer(cubeVB_);
        const auto* defaultIB        = gpu.GetBuffer(cubeIB_);
        const auto* gvb              = gpu.GetBuffer(gridVB_);

        if (!cmd || !colorTex || !finalTex || !giTex0 || !giTex1 || !depthTex ||
            !staticShadowTex || !dynamicShadowTex || !solidPipe || !linePipe ||
            !shadowPipe || !giCascadePipe || !giCompPipe ||
            !buildClustersPso || !cullLightsPso || !cbBuf || !giCbBuf || !clusterCbBuf ||
            !lightsBuf || !aabbBuf || !gridBuf || !indicesBuf || !counterBuf || !zeroBuf ||
            !defaultVB || !defaultIB || !gvb) {
            return;
        }

        const auto nowTp = std::chrono::steady_clock::now();
        const f32 elapsedSec = std::chrono::duration<f32>(nowTp - startTime_).count();
        f32 frameDeltaSec = std::chrono::duration<f32>(nowTp - lastRenderTime_).count();
        lastRenderTime_ = nowTp;
        frameDeltaSec = std::clamp(frameDeltaSec, 0.0f, 0.1f);

        auto& atmoCfg = GetGlobalAtmosphereSettings();
        if (atmoCfg.autoCycleDayNight) {
            auto& bakeRt = StrataBakeSystem::Get().GetSettings();
            bakeRt.timeOfDayHours = std::fmod(bakeRt.timeOfDayHours + atmoCfg.dayCycleHoursPerSec * frameDeltaSec, 24.0f);
            if (bakeRt.timeOfDayHours < 0.0f) bakeRt.timeOfDayHours += 24.0f;
        }

        WorldPartitionSystem::Get().UpdateStreaming(registry, camera.position);

        const auto& pp      = GetGlobalPostProcessSettings();
        const auto& cineCam = GetGlobalCineCameraSettings();
        const auto& occCfg  = GetGlobalOcclusionSettings();
        auto& occStats      = GetGlobalOcclusionStats();
        occStats.Reset();

        SceneRenderStats localStats{};
        SceneRenderStats& stats = options.outStats ? *options.outStats : localStats;
        stats.totalEntities   = 0;
        stats.visibleEntities = 0;
        stats.culledEntities  = 0;
        stats.drawCalls       = 0;
        stats.triangles       = 0;

        const u32 currentFrameSlot = cbFrameIndex_;
        cbFrameIndex_ = (cbFrameIndex_ + 1) % kCbFrameCount;

        const u32 frameBaseSlot = currentFrameSlot * kMaxDrawCalls;
        const u32 frameMaxSlot  = frameBaseSlot + kMaxDrawCalls;
        u32 cbCursor = frameBaseSlot;

        const u64 cbBaseGpuAddr = cbBuf->resource->GetGPUVirtualAddress();
        auto bindConstants = [&](ID3D12GraphicsCommandList* cl, const ObjectConstants& c) -> bool {
            if (cbCursor >= frameMaxSlot) return false;
            u8* dst = cbMappedPtr_ + static_cast<size_t>(cbCursor) * kCbStride;
            std::memcpy(dst, &c, sizeof(ObjectConstants));
            if constexpr (sizeof(ObjectConstants) + 16u <= kCbStride) {
                const f32 graphExtra[4] = { elapsedSec, std::sin(elapsedSec), static_cast<f32>(renderWidth_), static_cast<f32>(renderHeight_) };
                std::memcpy(dst + sizeof(ObjectConstants), graphExtra, sizeof(graphExtra));
            }
            cl->SetGraphicsRootConstantBufferView(0, cbBaseGpuAddr + static_cast<u64>(cbCursor) * kCbStride);
            cbCursor++;
            return true;
        };

        ObjectConstants consts{};
        GpuLight frameLights[kMaxLights]{};
        u32 lightCount = 0;
        u32 shadowCount = 0;
        Mat4 shadowViewProjs[kMaxShadowLights];

        struct CollectedLight {
            entt::entity entity;
            Vec3 pos;
            Vec3 dir;
            LightComponent comp;
            int priority;
        };
        std::vector<CollectedLight> sortedLights;
        for (auto [lEnt, lTr, lComp] : registry->view<TransformComponent, LightComponent>().each()) {
            if (auto* tag = registry->try_get<TagComponent>(lEnt); tag && !tag->visible) continue;
            Mat4 lw = ComputeEntityWorldMatrix(*registry, lEnt);
            Vec3 lPos(lw.m[12], lw.m[13], lw.m[14]);
            int prio = 2;
            if (lComp.type == LightComponent::Type::Directional) prio = 0;
            else if (lComp.type == LightComponent::Type::Spot)   prio = 1;
            sortedLights.push_back({ lEnt, lPos, lTr.GetForward(), lComp, prio });
        }
        std::stable_sort(sortedLights.begin(), sortedLights.end(),
            [](const CollectedLight& a, const CollectedLight& b) {
                if (a.priority != b.priority) return a.priority < b.priority;
                if (a.comp.castShadow != b.comp.castShadow) return a.comp.castShadow > b.comp.castShadow;
                return a.comp.intensity > b.comp.intensity;
            });

        for (const auto& item : sortedLights) {
            if (lightCount >= kMaxLights) break;
            const auto& lComp = item.comp;
            const Vec3& lPos  = item.pos;
            const Vec3& lDir  = item.dir;

            GpuLight gl{};
            gl.colorAndIntensity[0] = lComp.color.x;
            gl.colorAndIntensity[1] = lComp.color.y;
            gl.colorAndIntensity[2] = lComp.color.z;
            gl.colorAndIntensity[3] = lComp.intensity;

            gl.spotDirAndRadius[0] = lDir.x;
            gl.spotDirAndRadius[1] = lDir.y;
            gl.spotDirAndRadius[2] = lDir.z;
            gl.spotDirAndRadius[3] = std::max(lComp.radius, 0.5f);

            f32 outerRad = DegToRad(Clamp(lComp.spotAngle, 5.0f, 170.0f) * 0.5f);
            f32 innerRad = DegToRad(Clamp(lComp.spotInnerAngle, 1.0f, lComp.spotAngle) * 0.5f);
            gl.spotAnglesAndShadowIdx[0] = std::cos(innerRad);
            gl.spotAnglesAndShadowIdx[1] = std::cos(outerRad);
            gl.spotAnglesAndShadowIdx[2] = -1.0f;
            gl.spotAnglesAndShadowIdx[3] = 0.0f;

            if (lComp.type == LightComponent::Type::Directional) {
                Vec3 dirToLight = (-lDir).Normalized();
                gl.posOrDirAndType[0] = dirToLight.x;
                gl.posOrDirAndType[1] = dirToLight.y;
                gl.posOrDirAndType[2] = dirToLight.z;
                gl.posOrDirAndType[3] = 2.0f;

                if (shadowsEnabled && lComp.castShadow && shadowCount < kMaxShadowLights) {
                    Vec3 lightUp = (std::abs(dirToLight.y) > 0.95f) ? Vec3(0.0f, 0.0f, 1.0f) : Vec3::Up();
                    Mat4 lv = Mat4::LookAt(dirToLight * 22.0f, Vec3::Zero(), lightUp);
                    Mat4 lp = MakeOrthoRH(-16.0f, 16.0f, -16.0f, 16.0f, 0.5f, 60.0f);
                    shadowViewProjs[shadowCount] = lp * lv;
                    std::memcpy(consts.lightViewProj[shadowCount], shadowViewProjs[shadowCount].m, sizeof(Mat4));
                    gl.spotAnglesAndShadowIdx[2] = static_cast<f32>(shadowCount);
                    shadowCount++;
                }
            } else if (lComp.type == LightComponent::Type::Spot) {
                gl.posOrDirAndType[0] = lPos.x;
                gl.posOrDirAndType[1] = lPos.y;
                gl.posOrDirAndType[2] = lPos.z;
                gl.posOrDirAndType[3] = 1.0f;

                if (shadowsEnabled && lComp.castShadow && shadowCount < kMaxShadowLights) {
                    Vec3 spotUp = (std::abs(lDir.y) > 0.95f) ? Vec3(0.0f, 0.0f, 1.0f) : Vec3::Up();
                    Mat4 lv = Mat4::LookAt(lPos, lPos + lDir, spotUp);
                    Mat4 lp = Mat4::Perspective(DegToRad(Clamp(lComp.spotAngle, 15.0f, 150.0f)), 1.0f, 0.2f, std::max(lComp.radius, 1.0f));
                    shadowViewProjs[shadowCount] = lp * lv;
                    std::memcpy(consts.lightViewProj[shadowCount], shadowViewProjs[shadowCount].m, sizeof(Mat4));
                    gl.spotAnglesAndShadowIdx[2] = static_cast<f32>(shadowCount);
                    shadowCount++;
                }
            } else {
                gl.posOrDirAndType[0] = lPos.x;
                gl.posOrDirAndType[1] = lPos.y;
                gl.posOrDirAndType[2] = lPos.z;
                gl.posOrDirAndType[3] = 0.0f;

                if (shadowsEnabled && lComp.castShadow && shadowCount < kMaxShadowLights) {
                    Vec3 target = (lPos.Length() > 0.5f) ? Vec3::Zero() : (lPos + Vec3(0.0f, -1.0f, 0.0f));
                    Vec3 dir = (target - lPos).Normalized();
                    Vec3 up = (std::abs(dir.y) > 0.95f) ? Vec3(0.0f, 0.0f, 1.0f) : Vec3::Up();
                    Mat4 lv = Mat4::LookAt(lPos, target, up);
                    Mat4 lp = Mat4::Perspective(DegToRad(110.0f), 1.0f, 0.2f, std::max(lComp.radius, 2.0f));
                    shadowViewProjs[shadowCount] = lp * lv;
                    std::memcpy(consts.lightViewProj[shadowCount], shadowViewProjs[shadowCount].m, sizeof(Mat4));
                    gl.spotAnglesAndShadowIdx[2] = static_cast<f32>(shadowCount);
                    shadowCount++;
                }
            }

            frameLights[lightCount++] = gl;
        }

        if (lightCount == 0) {
            Vec3 d = (lightDir.Length() > 0.001f) ? lightDir.Normalized() : Vec3(0.55f, 0.80f, 0.35f).Normalized();
            GpuLight gl{};
            gl.posOrDirAndType[0] = d.x; gl.posOrDirAndType[1] = d.y; gl.posOrDirAndType[2] = d.z; gl.posOrDirAndType[3] = 2.0f;
            gl.colorAndIntensity[0] = 1.0f; gl.colorAndIntensity[1] = 1.0f; gl.colorAndIntensity[2] = 1.0f; gl.colorAndIntensity[3] = lightDiffuse;
            gl.spotAnglesAndShadowIdx[2] = shadowsEnabled ? 0.0f : -1.0f;

            if (shadowsEnabled) {
                Vec3 lightUp = (std::abs(d.y) > 0.95f) ? Vec3(0.0f, 0.0f, 1.0f) : Vec3::Up();
                Mat4 lv = Mat4::LookAt(d * 22.0f, Vec3::Zero(), lightUp);
                Mat4 lp = MakeOrthoRH(-16.0f, 16.0f, -16.0f, 16.0f, 0.5f, 60.0f);
                shadowViewProjs[0] = lp * lv;
                std::memcpy(consts.lightViewProj[0], shadowViewProjs[0].m, sizeof(Mat4));
                shadowCount = 1;
            }
            frameLights[lightCount++] = gl;
        }

        const u64 lightsFrameByteOffset = static_cast<u64>(currentFrameSlot) * kMaxLights * sizeof(GpuLight);
        std::memcpy(lightsMappedPtr_ + lightsFrameByteOffset, frameLights, sizeof(GpuLight) * lightCount);
        const u64 lightsGpuAddr = lightsBuf->resource->GetGPUVirtualAddress() + lightsFrameByteOffset;

        const SceneCameraFrame camFrame    = camera.BuildFrameData(renderWidth_, renderHeight_, cineCam, displayAspect, true);
        const SceneCameraFrame camFrameStd = camera.BuildFrameData(renderWidth_, renderHeight_, cineCam, displayAspect, false);

        const f32 mbVelX = camera.mbVelX;
        const f32 mbVelY = camera.mbVelY;

        if (std::abs(camFrame.aspect     - lastClusterAspect_)     > 0.002f ||
            std::abs(camFrame.tanHalfFov - lastClusterTanHalfFov_) > 0.001f ||
            std::abs(camFrame.zNear      - lastClusterZNear_)      > 0.0005f ||
            std::abs(camFrame.zFar       - lastClusterZFar_)       > 0.1f) {
            clustersBuilt_ = false;
            lastClusterAspect_     = camFrame.aspect;
            lastClusterTanHalfFov_ = camFrame.tanHalfFov;
            lastClusterZNear_      = camFrame.zNear;
            lastClusterZFar_       = camFrame.zFar;
        }

        const bool useFoxCpuOcclusion =
            (occCfg.visibilityMode == Renderer::OcclusionMode::FoxSoftwareCPU ||
             occCfg.visibilityMode == Renderer::OcclusionMode::HybridAuto);
        if (useFoxCpuOcclusion) {
            foxOcclusion_.BeginFrame(*registry, camera.position, camFrameStd.viewProj, occCfg);
        }

        const bool useDecimaGpuOcclusion =
            !useMsaa &&
            decimaOcclusion_.IsInitialized() &&
            (occCfg.visibilityMode == Renderer::OcclusionMode::DecimaTwoPassHiZ ||
             occCfg.visibilityMode == Renderer::OcclusionMode::HybridAuto);
        decimaInstances_.clear();

        u32 staticEntityCount = 0;
        bool lightsChanged = (shadowCount != lastShadowLightCount_);
        for (u32 s = 0; s < shadowCount && !lightsChanged; ++s) {
            if (!MatricesNearlyEqual(shadowViewProjs[s], lastShadowViewProjs_[s])) lightsChanged = true;
        }
        for (auto [entity, tr] : registry->view<TransformComponent>().each()) {
            if (!IsDynamicShadowCaster(*registry, entity)) {
                staticEntityCount++;
                if (tr.shadowCacheDirty) {
                    staticShadowCacheValid = false;
                    tr.shadowCacheDirty = false;
                }
            }
        }
        if (lightsChanged || staticEntityCount != lastStaticEntityCount_ || !useDifferentialShadowCache) {
            staticShadowCacheValid = false;
        }

        auto renderShadowPass = [&](ID3D12GraphicsCommandList* cl, bool renderDynamicOnly) {
            cl->SetGraphicsRootSignature(shadowPipe->rootSignature);
            cl->SetPipelineState(shadowPipe->pso);
            cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            // Shadow.hlsl declares gAlbedoMap (t6, root slot 7); bind descriptor heap & valid default SRV
            // BEFORE any opaque 3D draw so D3D12SDKLayers never sees an unbound root descriptor table!
            auto& spTexLoader = RHI::TextureLoader::Get();
            const auto spWhiteSrv = spTexLoader.GetDefaultWhiteSrv();
            ID3D12DescriptorHeap* shadowHeaps[] = { gpu.GetCbvSrvUavHeap() };
            cl->SetDescriptorHeaps(1, shadowHeaps);
            cl->SetGraphicsRootDescriptorTable(7, D3D12_GPU_DESCRIPTOR_HANDLE{ spWhiteSrv.gpuPtr });

            for (u32 s = 0; s < shadowCount; ++s) {
                f32 tileX = static_cast<f32>((s % kShadowGridDim) * kShadowTileSize);
                f32 tileY = static_cast<f32>((s / kShadowGridDim) * kShadowTileSize);

                D3D12_VIEWPORT svp{ tileX, tileY, static_cast<f32>(kShadowTileSize), static_cast<f32>(kShadowTileSize), 0.0f, 1.0f };
                D3D12_RECT sscissor{
                    static_cast<LONG>(tileX), static_cast<LONG>(tileY),
                    static_cast<LONG>(tileX + kShadowTileSize), static_cast<LONG>(tileY + kShadowTileSize)
                };
                cl->RSSetViewports(1, &svp);
                cl->RSSetScissorRects(1, &sscissor);

                for (auto [entity, transform] : registry->view<TransformComponent>().each()) {
                    const auto* tag = registry->try_get<TagComponent>(entity);
                    if (tag && !tag->visible) continue;
                    if (registry->all_of<LightComponent>(entity) || registry->all_of<CameraComponent>(entity)) continue;
                    if (tag && (tag->tag == "Group" || tag->tag == "AutoRigBone") &&
                        !registry->all_of<MeshComponent>(entity) &&
                        !registry->all_of<ClothComponent>(entity)) {
                        continue;
                    }

                    const bool isDynamic = IsDynamicShadowCaster(*registry, entity);
                    if (useDifferentialShadowCache) {
                        if (renderDynamicOnly && !isDynamic) continue;
                        if (!renderDynamicOnly && isDynamic) continue;
                    } else {
                        if (renderDynamicOnly) continue;
                    }

                    // Pure Sprite2D entities cast alpha-tested silhouette shadows below (never a dummy cube!)
                    if (!registry->all_of<MeshComponent>(entity) && !registry->all_of<ClothComponent>(entity) &&
                        registry->all_of<Sprite2DComponent>(entity)) {
                        continue;
                    }

                    const RHI::Buffer* vb = defaultVB;
                    const RHI::Buffer* ib = defaultIB;
                    u32 idxCount = cubeIndexCount_;

                    if (registry->all_of<MeshComponent>(entity)) {
                        const auto& mc = registry->get<MeshComponent>(entity);
                        if (!mc.visible || !mc.castShadow) continue;
                        if (mc.mesh.Valid() && mc.indexBuffer.Valid() && mc.indexCount > 0) {
                            const auto* customVB = gpu.GetBuffer(mc.mesh);
                            const auto* customIB = gpu.GetBuffer(mc.indexBuffer);
                            if (customVB && customIB) { vb = customVB; ib = customIB; idxCount = mc.indexCount; }
                        }
                    }

                    D3D12_VERTEX_BUFFER_VIEW vbv{ vb->resource->GetGPUVirtualAddress(), static_cast<UINT>(vb->size), vb->stride };
                    D3D12_INDEX_BUFFER_VIEW  ibv{ ib->resource->GetGPUVirtualAddress(), static_cast<UINT>(ib->size), DXGI_FORMAT_R32_UINT };
                    cl->IASetVertexBuffers(0, 1, &vbv);
                    cl->IASetIndexBuffer(&ibv);

                    if (const auto* matSh = registry->try_get<MaterialComponent>(entity)) {
                        if (matSh->blendMode >= 2u) continue; // Translucent / Additive materials let sunlight pass through
                    }
                    consts.uvAndMatParams[3] = 0.0f; // opaque 3D mesh (no alpha clip)
                    Mat4 world = registry->all_of<ClothComponent>(entity) ? Mat4::Identity() : ComputeEntityWorldMatrix(*registry, entity);
                    Mat4 shadowMvp = shadowViewProjs[s] * world;
                    std::memcpy(consts.mvp, shadowMvp.m, sizeof(consts.mvp));
                    if (bindConstants(cl, consts)) {
                        cl->DrawIndexedInstanced(idxCount, 1, 0, 0, 0);
                        stats.drawCalls++;
                    }
                }

                // Alpha-tested 2D Sprite Silhouette Shadows (matches exact animated Flipbook frame!)
                const bool renderSpriteShadows = useDifferentialShadowCache ? renderDynamicOnly : !renderDynamicOnly;
                const auto* spVB = gpu.GetBuffer(spriteQuadVB_);
                const auto* spIB = gpu.GetBuffer(spriteQuadIB_);
                if (renderSpriteShadows && spVB && spIB) {
                    D3D12_VERTEX_BUFFER_VIEW spVbv{ spVB->resource->GetGPUVirtualAddress(), static_cast<UINT>(spVB->size), spVB->stride };
                    D3D12_INDEX_BUFFER_VIEW  spIbv{ spIB->resource->GetGPUVirtualAddress(), static_cast<UINT>(spIB->size), DXGI_FORMAT_R32_UINT };
                    cl->IASetVertexBuffers(0, 1, &spVbv);
                    cl->IASetIndexBuffer(&spIbv);

                    for (auto [entity, tr, sp] : registry->view<TransformComponent, Sprite2DComponent>().each()) {
                        if (!sp.visible || !sp.castShadow) continue;
                        if (auto* tag = registry->try_get<TagComponent>(entity); tag && !tag->visible) continue;

                        const Mat4 entWorld = ComputeEntityWorldMatrix(*registry, entity);
                        const Vec3 entPos(entWorld.m[12], entWorld.m[13], entWorld.m[14]);
                        RHI::DescriptorHandle spSrv = sp.texturePath.empty() ? spWhiteSrv : spTexLoader.GetOrLoadSrv(sp.texturePath, false);
                        Vec2 effSize = sp.size;
                        if (!sp.flipbookPath.empty()) {
                            if (const auto* fb = Sprites::FlipbookCache::Get().GetOrLoad(sp.flipbookPath)) {
                                u32 tw = 0u, th = 0u;
                                spTexLoader.GetTextureSize(sp.texturePath, tw, th);
                                effSize = fb->WorldSizeForClip(fb->FindClip(sp.activeClip), tw, th);
                            }
                        }
                        const f32  w = std::max(0.01f, effSize.x * std::abs(tr.scale.x));
                        const f32  h = std::max(0.01f, effSize.y * std::abs(tr.scale.y));
                        const f32 autoGroundY = (sp.pivot.y <= 0.001f) ? (spTexLoader.GetBottomPadForUV(sp.texturePath, sp.uvMin, sp.uvMax) * h) : 0.0f;
                        const Mat4 pivotShift = Mat4::Translation(Vec3((0.5f - sp.pivot.x) * w, -sp.pivot.y * h - autoGroundY + sp.groundOffsetY, 0.0f)) * Mat4::Scale(Vec3(w, h, 1.0f));

                        Mat4 world = Mat4::Identity();
                        if (sp.billboardMode == 1u) {
                            const f32 dx = camera.position.x - entPos.x;
                            const f32 dz = camera.position.z - entPos.z;
                            world = Mat4::Translation(entPos) * Mat4::RotationY(std::atan2(dx, dz)) * pivotShift;
                        } else if (sp.billboardMode == 2u) {
                            Mat4 bb = Mat4::Identity();
                            bb.m[0] = camFrame.right.x;    bb.m[1] = camFrame.right.y;    bb.m[2] = camFrame.right.z;
                            bb.m[4] = camFrame.up.x;       bb.m[5] = camFrame.up.y;       bb.m[6] = camFrame.up.z;
                            bb.m[8] = -camFrame.forward.x; bb.m[9] = -camFrame.forward.y; bb.m[10] = -camFrame.forward.z;
                            bb.m[12] = entPos.x;           bb.m[13] = entPos.y;           bb.m[14] = entPos.z;
                            world = bb * pivotShift;
                        } else {
                            world = Mat4::Translation(entPos) * Mat4::RotationEuler(tr.rotation) * pivotShift;
                        }

                        const Mat4 shadowMvp = shadowViewProjs[s] * world;
                        std::memcpy(consts.mvp, shadowMvp.m, sizeof(consts.mvp));

                        const f32 u0 = sp.flipX ? sp.uvMax.x : sp.uvMin.x;
                        const f32 u1 = sp.flipX ? sp.uvMin.x : sp.uvMax.x;
                        const f32 v0 = sp.flipY ? sp.uvMax.y : sp.uvMin.y;
                        const f32 v1 = sp.flipY ? sp.uvMin.y : sp.uvMax.y;
                        consts.uvTilingOffset[0] = (u1 - u0);
                        consts.uvTilingOffset[1] = (v1 - v0);
                        consts.uvTilingOffset[2] = u0;
                        consts.uvTilingOffset[3] = v0;
                        consts.uvAndMatParams[2] = sp.pixelPerfect ? -0.5f : 0.5f;
                        consts.uvAndMatParams[3] = -std::clamp(sp.alphaCutoff, 0.01f, 0.99f);

                        cl->SetGraphicsRootDescriptorTable(7, D3D12_GPU_DESCRIPTOR_HANDLE{ spSrv.gpuPtr });

                        if (bindConstants(cl, consts)) {
                            cl->DrawIndexedInstanced(spriteQuadIndexCount_, 1, 0, 0, 0);
                            stats.drawCalls++;
                        }
                    }
                }
            }
        };

        auto& texLoader = RHI::TextureLoader::Get();
        const auto defaultWhiteSrv  = texLoader.GetDefaultWhiteSrv();
        const auto defaultNormalSrv = texLoader.GetDefaultNormalSrv();
        const auto& envCfg = Renderer::GetGlobalEnvironmentSettings();
        const bool hasHdrEnv = envCfg.HasHdr();
        const auto envHdrSrv = hasHdrEnv ? texLoader.GetOrLoadHdrSrv(envCfg.hdrPath) : texLoader.GetDefaultBlackHdrSrv();

        const RHI::Pipeline* liveGraphPipe = (!useMsaa && viewMode == 0u && options.liveMaterialPso.Valid())
            ? gpu.GetPipeline(options.liveMaterialPso)
            : nullptr;

        frameGraph_.BeginFrame();

        // PASE 0: CLUSTERED LIGHT CULLING (Compute)
        if (useClusteredLighting) {
            frameGraph_.AddPass(
                "ClusteredLightCulling",
                [&](RHI::FrameGraphPassBuilder& b) {
                    b.CopyDest(counterBuf->resource);
                    b.WriteUAV(gridBuf->resource);
                    b.WriteUAV(indicesBuf->resource);
                },
                [&](ID3D12GraphicsCommandList* cl, RHI::ResourceStateTracker& tracker) {
                    ClusterComputeCB ccb{};
                    ccb.camPos[0] = camera.position.x; ccb.camPos[1] = camera.position.y; ccb.camPos[2] = camera.position.z; ccb.camPos[3] = camFrame.zNear;
                    ccb.camRight[0] = camFrame.right.x; ccb.camRight[1] = camFrame.right.y; ccb.camRight[2] = camFrame.right.z; ccb.camRight[3] = camFrame.zFar;
                    ccb.camUp[0] = camFrame.up.x; ccb.camUp[1] = camFrame.up.y; ccb.camUp[2] = camFrame.up.z; ccb.camUp[3] = camFrame.tanHalfFov;
                    ccb.camForward[0] = camFrame.forward.x; ccb.camForward[1] = camFrame.forward.y; ccb.camForward[2] = camFrame.forward.z; ccb.camForward[3] = camFrame.aspect;
                    ccb.clusterDims[0] = kClusterX; ccb.clusterDims[1] = kClusterY; ccb.clusterDims[2] = kClusterZ; ccb.clusterDims[3] = lightCount;
                    ccb.extraParams[0] = kMaxGlobalIndices; ccb.extraParams[1] = renderWidth_; ccb.extraParams[2] = renderHeight_; ccb.extraParams[3] = 0;

                    const u64 ccbOffset = static_cast<u64>(currentFrameSlot) * 256ull;
                    std::memcpy(clusterCbMappedPtr_ + ccbOffset, &ccb, sizeof(ClusterComputeCB));
                    const u64 ccbGpuAddr = clusterCbBuf->resource->GetGPUVirtualAddress() + ccbOffset;

                    if (!clustersBuilt_) {
                        tracker.Transition(aabbBuf->resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                        tracker.FlushBarriers(cl);
                        cl->SetComputeRootSignature(buildClustersPso->rootSignature);
                        cl->SetPipelineState(buildClustersPso->pso);
                        cl->SetComputeRootConstantBufferView(0, ccbGpuAddr);
                        cl->SetComputeRootUnorderedAccessView(3, aabbBuf->resource->GetGPUVirtualAddress());
                        cl->Dispatch(kClusterX / 4, (kClusterY + 3) / 4, kClusterZ / 4);
                        tracker.UavBarrier(aabbBuf->resource);
                        clustersBuilt_ = true;
                    }

                    cl->CopyBufferRegion(counterBuf->resource, 0, zeroBuf->resource, 0, 4);
                    tracker.Transition(aabbBuf->resource, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    tracker.Transition(counterBuf->resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    tracker.FlushBarriers(cl);

                    cl->SetComputeRootSignature(cullLightsPso->rootSignature);
                    cl->SetPipelineState(cullLightsPso->pso);
                    cl->SetComputeRootConstantBufferView(0, ccbGpuAddr);
                    cl->SetComputeRootShaderResourceView(1, aabbBuf->resource->GetGPUVirtualAddress());
                    cl->SetComputeRootShaderResourceView(2, lightsGpuAddr);
                    cl->SetComputeRootUnorderedAccessView(3, gridBuf->resource->GetGPUVirtualAddress());
                    cl->SetComputeRootUnorderedAccessView(4, indicesBuf->resource->GetGPUVirtualAddress());
                    cl->SetComputeRootUnorderedAccessView(5, counterBuf->resource->GetGPUVirtualAddress());
                    cl->Dispatch(kClusterX / 4, (kClusterY + 3) / 4, kClusterZ / 4);

                    tracker.UavBarrier(gridBuf->resource);
                    tracker.UavBarrier(indicesBuf->resource);
                    tracker.FlushBarriers(cl);
                }
            );
        }

        // PASE 1A: STATIC SHADOW ATLAS
        if (!staticShadowCacheValid) {
            frameGraph_.AddPass(
                "StaticShadowAtlas",
                [&](RHI::FrameGraphPassBuilder& b) {
                    b.WriteDSV(staticShadowTex->resource);
                },
                [&](ID3D12GraphicsCommandList* cl, RHI::ResourceStateTracker&) {
                    D3D12_CPU_DESCRIPTOR_HANDLE staticDsv{ static_cast<SIZE_T>(staticShadowDsv_.cpuPtr) };
                    cl->OMSetRenderTargets(0, nullptr, FALSE, &staticDsv);
                    cl->ClearDepthStencilView(staticDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

                    if (shadowsEnabled && shadowCount > 0) renderShadowPass(cl, false);

                    staticShadowCacheValid = useDifferentialShadowCache;
                    lastStaticEntityCount_ = staticEntityCount;
                    lastShadowLightCount_  = shadowCount;
                    for (u32 s = 0; s < shadowCount; ++s) lastShadowViewProjs_[s] = shadowViewProjs[s];
                }
            );
        }

        // PASE 1B: DYNAMIC SHADOW ATLAS
        frameGraph_.AddPass(
            "DynamicShadowAtlas",
            [&](RHI::FrameGraphPassBuilder& b) {
                b.WriteDSV(dynamicShadowTex->resource);
            },
            [&](ID3D12GraphicsCommandList* cl, RHI::ResourceStateTracker&) {
                D3D12_CPU_DESCRIPTOR_HANDLE dynamicDsv{ static_cast<SIZE_T>(dynamicShadowDsv_.cpuPtr) };
                cl->OMSetRenderTargets(0, nullptr, FALSE, &dynamicDsv);
                cl->ClearDepthStencilView(dynamicDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

                if (shadowsEnabled && shadowCount > 0 && useDifferentialShadowCache) renderShadowPass(cl, true);
            }
        );

        // PASE 2: RENDER PRINCIPAL HDR (R11G11B10F) + SKYBOX HDR + SSAA / MSAA / CSAA_EQAA
        frameGraph_.AddPass(
            "MainSceneHDR",
            [&](RHI::FrameGraphPassBuilder& b) {
                b.ReadSRV(staticShadowTex->resource);
                b.ReadSRV(dynamicShadowTex->resource);
                if (useClusteredLighting) {
                    b.ReadSRV(gridBuf->resource);
                    b.ReadSRV(indicesBuf->resource);
                }
                if (useMsaa) {
                    b.WriteRTV(msaaColorTex->resource);
                    b.WriteDSV(msaaDepthTex->resource);
                } else {
                    b.WriteRTV(colorTex->resource);
                    b.WriteDSV(depthTex->resource);
                }
            },
            [&](ID3D12GraphicsCommandList* cl, RHI::ResourceStateTracker& tracker) {
                D3D12_CPU_DESCRIPTOR_HANDLE rtv{ static_cast<SIZE_T>(useMsaa ? msaaColorRtv_.cpuPtr : colorRtv_.cpuPtr) };
                D3D12_CPU_DESCRIPTOR_HANDLE dsv{ static_cast<SIZE_T>(useMsaa ? msaaDepthDsv_.cpuPtr : depthDsv_.cpuPtr) };

                const f32 clearColor[] = { 0.12f, 0.14f, 0.19f, 1.0f };
                cl->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
                cl->ClearRenderTargetView(rtv, clearColor, 0, nullptr);
                cl->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr);

                D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<f32>(renderWidth_), static_cast<f32>(renderHeight_), 0.0f, 1.0f };
                D3D12_RECT scissor{ 0, 0, static_cast<LONG>(renderWidth_), static_cast<LONG>(renderHeight_) };
                cl->RSSetViewports(1, &vp);
                cl->RSSetScissorRects(1, &scissor);

                ID3D12DescriptorHeap* heaps[] = { gpu.GetCbvSrvUavHeap() };
                cl->SetDescriptorHeaps(1, heaps);

                // Skybox HDRI de fondo (sin escribir en depth buffer; queda detrÃ¡s del Grid y la escena)
                const auto& bakeSys = StrataBakeSystem::Get();
                const BakedGiVolumeCB bakeCb = bakeSys.BuildRuntimeCB();
                const u64 bakeCbOffset = static_cast<u64>(currentFrameSlot) * 256ull;
                if (bakedGiCbMappedPtr_) {
                    std::memcpy(bakedGiCbMappedPtr_ + bakeCbOffset, &bakeCb, sizeof(BakedGiVolumeCB));
                }
                const auto* bakeCbBuf = gpu.GetBuffer(bakedGiCbBuffer_);
                const u64 bakeCbGpuAddr = bakeCbBuf ? (bakeCbBuf->resource->GetGPUVirtualAddress() + bakeCbOffset) : 0ull;
                const auto* probeBuf = bakeSys.HasGpuData() ? gpu.GetBuffer(bakeSys.GetProbeBufferHandle()) : gpu.GetBuffer(dummyProbeBuffer_);
                const u64 probeSrvGpuAddr = probeBuf ? probeBuf->resource->GetGPUVirtualAddress() : 0ull;

                const bool drawPhysicalSky = !hasHdrEnv && atmoCfg.physicalSkyEnabled;
                if (((hasHdrEnv && envCfg.showSkybox) || drawPhysicalSky) && skyboxPipe) {
                    ObjectConstants skyConsts{};
                    skyConsts.cameraPosAndMode[0]  = camFrame.right.x;
                    skyConsts.cameraPosAndMode[1]  = camFrame.right.y;
                    skyConsts.cameraPosAndMode[2]  = camFrame.right.z;
                    skyConsts.cameraPosAndMode[3]  = camFrame.aspect;
                    skyConsts.camForwardAndNear[0] = camFrame.forward.x;
                    skyConsts.camForwardAndNear[1] = camFrame.forward.y;
                    skyConsts.camForwardAndNear[2] = camFrame.forward.z;
                    skyConsts.camForwardAndNear[3] = camFrame.tanHalfFov;
                    skyConsts.globalParams[0]      = camFrame.up.x;
                    skyConsts.globalParams[1]      = camFrame.up.y;
                    skyConsts.globalParams[2]      = camFrame.up.z;
                    skyConsts.globalParams[3]      = 0.0f;
                    skyConsts.envParams[0]         = envCfg.intensity;
                    skyConsts.envParams[1]         = DegToRad(envCfg.rotationDeg);
                    skyConsts.envParams[2]         = 1.0f;
                    skyConsts.envParams[3]         = hasHdrEnv ? 1.0f : 0.0f;

                    cl->SetGraphicsRootSignature(skyboxPipe->rootSignature);
                    cl->SetPipelineState(skyboxPipe->pso);
                    cl->SetGraphicsRootDescriptorTable(6, D3D12_GPU_DESCRIPTOR_HANDLE{ envHdrSrv.gpuPtr });
                    if (bakeCbGpuAddr != 0ull) cl->SetGraphicsRootConstantBufferView(10, bakeCbGpuAddr);
                    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    if (bindConstants(cl, skyConsts)) {
                        cl->DrawInstanced(3, 1, 0, 0);
                        stats.drawCalls++;
                    }
                }

                const Mat4& viewProj = camFrame.viewProj;
                outLastViewProj = viewProj;
                lastRenderedViewProj_    = viewProj;
                hasLastRenderedViewProj_ = true;
                Mat4 identity = Mat4::Identity();
                Frustum frustum = Frustum::FromViewProj(camFrameStd.viewProj);

                const f32 clusterScaleZ = static_cast<f32>(kClusterZ) / std::log2(camFrame.zFar / camFrame.zNear);
                const f32 clusterBiasZ  = -(static_cast<f32>(kClusterZ) * std::log2(camFrame.zNear) / std::log2(camFrame.zFar / camFrame.zNear));

                consts.cameraPosAndMode[0] = camera.position.x;
                consts.cameraPosAndMode[1] = camera.position.y;
                consts.cameraPosAndMode[2] = camera.position.z;
                consts.cameraPosAndMode[3] = (viewMode == 1u) ? 1.0f : 0.0f;

                consts.camForwardAndNear[0] = camFrame.forward.x;
                consts.camForwardAndNear[1] = camFrame.forward.y;
                consts.camForwardAndNear[2] = camFrame.forward.z;
                consts.camForwardAndNear[3] = camFrame.zNear;

                consts.globalParams[0] = lightAmbient;
                consts.globalParams[1] = 0.15f;
                consts.globalParams[2] = 0.5f;
                consts.globalParams[3] = static_cast<f32>(lightCount);

                consts.clusterParams[0] = 1.0f / static_cast<f32>(renderWidth_);
                consts.clusterParams[1] = 1.0f / static_cast<f32>(renderHeight_);
                consts.clusterParams[2] = useClusteredLighting ? clusterScaleZ : -1.0f;
                consts.clusterParams[3] = clusterBiasZ;

                auto bindSharedResources = [&]() {
                    cl->SetGraphicsRootDescriptorTable(1, D3D12_GPU_DESCRIPTOR_HANDLE{ staticShadowSrv_.gpuPtr });
                    cl->SetGraphicsRootDescriptorTable(2, D3D12_GPU_DESCRIPTOR_HANDLE{ dynamicShadowSrv_.gpuPtr });
                    cl->SetGraphicsRootShaderResourceView(3, lightsGpuAddr);
                    cl->SetGraphicsRootShaderResourceView(4, gridBuf->resource->GetGPUVirtualAddress());
                    cl->SetGraphicsRootShaderResourceView(5, indicesBuf->resource->GetGPUVirtualAddress());
                    cl->SetGraphicsRootDescriptorTable(6, D3D12_GPU_DESCRIPTOR_HANDLE{ envHdrSrv.gpuPtr });
                    cl->SetGraphicsRootDescriptorTable(7, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultWhiteSrv.gpuPtr });
                    cl->SetGraphicsRootDescriptorTable(8, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultNormalSrv.gpuPtr });
                    cl->SetGraphicsRootDescriptorTable(9, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultWhiteSrv.gpuPtr });
                    if (bakeCbGpuAddr != 0ull)   cl->SetGraphicsRootConstantBufferView(10, bakeCbGpuAddr);
                    if (probeSrvGpuAddr != 0ull) cl->SetGraphicsRootShaderResourceView(11, probeSrvGpuAddr);
                    cl->SetGraphicsRootDescriptorTable(12, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultWhiteSrv.gpuPtr });
                    cl->SetGraphicsRootDescriptorTable(13, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultWhiteSrv.gpuPtr });
                };

                // Grid 3D (Editor only)
                if (options.drawEditorGrid) {
                    cl->SetGraphicsRootSignature(linePipe->rootSignature);
                    cl->SetPipelineState(linePipe->pso);
                    bindSharedResources();
                    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
                    D3D12_VERTEX_BUFFER_VIEW gridVbv{ gvb->resource->GetGPUVirtualAddress(), static_cast<UINT>(gvb->size), gvb->stride };
                    cl->IASetVertexBuffers(0, 1, &gridVbv);
                    std::memcpy(consts.mvp, viewProj.m, sizeof(consts.mvp));
                    std::memcpy(consts.world, identity.m, sizeof(consts.world));
                    if (bindConstants(cl, consts)) {
                        cl->DrawInstanced(gridVertexCount_, 1, 0, 0);
                        stats.drawCalls++;
                    }
                }

                // Entidades visibles (Pass 1: Opaque / Masked, Pass 2: Translucent / Additive sorted back-to-front)
                const RHI::Pipeline* currentPipe = solidPipe;
                cl->SetGraphicsRootSignature(currentPipe->rootSignature);
                cl->SetPipelineState(currentPipe->pso);
                bindSharedResources();
                cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

                struct TranslucentEntry {
                    entt::entity entity;
                    f32          distSq;
                    u32          blendMode;
                };
                std::vector<TranslucentEntry> translucentQueue;
                translucentQueue.reserve(32);

                auto drawEntity3D = [&](entt::entity entity, const TransformComponent& transform, const RHI::Pipeline* passPipe) {
                    const bool isCloth   = registry->all_of<ClothComponent>(entity);
                    const bool isTerrain = IsTerrainEntity(*registry, entity);
                    const auto* meshComp = registry->try_get<MeshComponent>(entity);
                    Mat4 world = isCloth ? Mat4::Identity() : ComputeEntityWorldMatrix(*registry, entity);

                    if (!isCloth && !isTerrain && passPipe == solidPipe) {
                        Vec3 bMin, bMax;
                        if (meshComp && meshComp->hasBounds) {
                            bMin = Vec3( 1e30f,  1e30f,  1e30f);
                            bMax = Vec3(-1e30f, -1e30f, -1e30f);
                            const Vec3 corners[2] = { meshComp->boundsMin, meshComp->boundsMax };
                            for (int ix = 0; ix < 2; ++ix) {
                                for (int iy = 0; iy < 2; ++iy) {
                                    for (int iz = 0; iz < 2; ++iz) {
                                        const f32 lx = corners[ix].x, ly = corners[iy].y, lz = corners[iz].z;
                                        const Vec3 wp(
                                            world.m[0] * lx + world.m[4] * ly + world.m[8]  * lz + world.m[12],
                                            world.m[1] * lx + world.m[5] * ly + world.m[9]  * lz + world.m[13],
                                            world.m[2] * lx + world.m[6] * ly + world.m[10] * lz + world.m[14]
                                        );
                                        bMin.x = std::min(bMin.x, wp.x); bMin.y = std::min(bMin.y, wp.y); bMin.z = std::min(bMin.z, wp.z);
                                        bMax.x = std::max(bMax.x, wp.x); bMax.y = std::max(bMax.y, wp.y); bMax.z = std::max(bMax.z, wp.z);
                                    }
                                }
                            }
                        } else {
                            const Vec3 c(world.m[12], world.m[13], world.m[14]);
                            const Vec3 he(
                                std::max(std::abs(transform.scale.x) * 0.5f, 0.25f),
                                std::max(std::abs(transform.scale.y) * 0.5f, 0.25f),
                                std::max(std::abs(transform.scale.z) * 0.5f, 0.25f)
                            );
                            bMin = c - he;
                            bMax = c + he;
                        }

                        const Vec3 center = (bMin + bMax) * 0.5f;
                        const Vec3 halfExtents(
                            std::max((bMax.x - bMin.x) * 0.5f, 0.15f),
                            std::max((bMax.y - bMin.y) * 0.5f, 0.15f),
                            std::max((bMax.z - bMin.z) * 0.5f, 0.15f)
                        );
                        const f32 boundRadius = std::max(halfExtents.Length(), 0.5f);

                        if (useDecimaGpuOcclusion) {
                            decimaInstances_.push_back({ { center.x, center.y, center.z }, boundRadius });
                        }

                        if (stats.frustumCullingEnabled) {
                            if (!frustum.IntersectsSphere(center, boundRadius)) {
                                stats.culledEntities++;
                                occStats.frustumCulled++;
                                return;
                            }
                        }

                        if (useFoxCpuOcclusion) {
                            occStats.totalTested++;
                            if (!foxOcclusion_.IsVisibleAABB(bMin, bMax)) {
                                stats.culledEntities++;
                                occStats.foxOcclusionCulled++;
                                return;
                            }
                        }
                    }

                    const RHI::Buffer* vb = defaultVB;
                    const RHI::Buffer* ib = defaultIB;
                    u32 idxCount = cubeIndexCount_;
                    bool isCustomMesh = false;

                    if (meshComp) {
                        if (!meshComp->visible) return;
                        if (meshComp->mesh.Valid() && meshComp->indexBuffer.Valid() && meshComp->indexCount > 0) {
                            const auto* customVB = gpu.GetBuffer(meshComp->mesh);
                            const auto* customIB = gpu.GetBuffer(meshComp->indexBuffer);
                            if (customVB && customIB) { vb = customVB; ib = customIB; idxCount = meshComp->indexCount; isCustomMesh = true; }
                        }
                    }

                    D3D12_VERTEX_BUFFER_VIEW vbv{ vb->resource->GetGPUVirtualAddress(), static_cast<UINT>(vb->size), vb->stride };
                    D3D12_INDEX_BUFFER_VIEW  ibv{ ib->resource->GetGPUVirtualAddress(), static_cast<UINT>(ib->size), DXGI_FORMAT_R32_UINT };
                    cl->IASetVertexBuffers(0, 1, &vbv);
                    cl->IASetIndexBuffer(&ibv);

                    Mat4 mvp = viewProj * world;
                    std::memcpy(consts.mvp, mvp.m, sizeof(consts.mvp));
                    std::memcpy(consts.world, world.m, sizeof(consts.world));

                    consts.baseColorAndMetallic[3] = 0.1f;
                    consts.globalParams[2] = 0.5f;
                    consts.emissiveAndIntensity[0] = 0.0f;
                    consts.emissiveAndIntensity[1] = 0.0f;
                    consts.emissiveAndIntensity[2] = 0.0f;
                    consts.emissiveAndIntensity[3] = 0.0f;
                    consts.lobeParams0[0] = 0.0f;
                    consts.lobeParams0[1] = 0.25f;
                    consts.lobeParams0[2] = 0.0f;
                    consts.lobeParams0[3] = 0.0f;
                    consts.lobeParams1[0] = 0.95f; consts.lobeParams1[1] = 0.90f; consts.lobeParams1[2] = 0.85f;
                    consts.lobeParams1[3] = 0.0f;
                    consts.weatherParams[0] = globalRainWetness;
                    consts.weatherParams[1] = 0.5f;
                    consts.weatherParams[2] = 0.04f;
                    consts.weatherParams[3] = static_cast<f32>(pp.shadowPcfSamples);
                    consts.envParams[0] = envCfg.intensity;
                    consts.envParams[1] = DegToRad(envCfg.rotationDeg);
                    consts.envParams[2] = std::clamp(envCfg.skyboxBlur, 0.0f, 1.0f);
                    consts.envParams[3] = hasHdrEnv ? 1.0f : 0.0f;
                    consts.uvTilingOffset[0] = 1.0f;
                    consts.uvTilingOffset[1] = 1.0f;
                    consts.uvTilingOffset[2] = 0.0f;
                    consts.uvTilingOffset[3] = 0.0f;
                    consts.uvAndMatParams[0] = 0.0f;
                    consts.uvAndMatParams[1] = 1.0f;
                    consts.uvAndMatParams[2] = 0.5f;
                    consts.uvAndMatParams[3] = 0.0f;
                    consts.colorGrade0[0] = 0.0f;
                    consts.colorGrade0[1] = 1.0f;
                    consts.colorGrade0[2] = 0.0f;
                    consts.colorGrade0[3] = 1.0f;
                    consts.colorGrade1[0] = 1.0f;
                    consts.colorGrade1[1] = 0.0f;
                    consts.colorGrade1[2] = 0.0f;
                    consts.colorGrade1[3] = 0.0f;
                    consts.translucencyParams[0] = 1.0f;
                    consts.translucencyParams[1] = 1.52f;
                    consts.translucencyParams[2] = 0.3333f;
                    consts.translucencyParams[3] = 0.0f;

                    RHI::DescriptorHandle albedoSrv = defaultWhiteSrv;
                    RHI::DescriptorHandle normalSrv = defaultNormalSrv;
                    RHI::DescriptorHandle mrSrv     = defaultWhiteSrv;

                    bool isSelected = (options.selectedEntity != entt::null && entity == options.selectedEntity);
                    const RHI::Pipeline* desiredPipe = (isSelected && liveGraphPipe && passPipe == solidPipe) ? liveGraphPipe : passPipe;
                    if (desiredPipe != currentPipe) {
                        currentPipe = desiredPipe;
                        cl->SetGraphicsRootSignature(currentPipe->rootSignature);
                        cl->SetPipelineState(currentPipe->pso);
                        bindSharedResources();
                    }

                    if (const auto* mat = registry->try_get<MaterialComponent>(entity)) {
                        consts.baseColorAndMetallic[0] = mat->albedo.x;
                        consts.baseColorAndMetallic[1] = mat->albedo.y;
                        consts.baseColorAndMetallic[2] = mat->albedo.z;
                        consts.baseColorAndMetallic[3] = mat->metallic;
                        consts.globalParams[2] = mat->roughness;
                        consts.emissiveAndIntensity[0] = mat->emissive.x;
                        consts.emissiveAndIntensity[1] = mat->emissive.y;
                        consts.emissiveAndIntensity[2] = mat->emissive.z;
                        consts.emissiveAndIntensity[3] = mat->emissiveIntensity;

                        consts.lobeParams0[0] = static_cast<f32>((static_cast<u32>(mat->lobeModel) & 15u) | ((mat->uvProjection & 7u) << 4u));
                        consts.lobeParams0[1] = mat->secondaryRoughness;
                        consts.lobeParams0[2] = mat->clearcoatWeight;
                        consts.lobeParams0[3] = mat->anisotropy;
                        consts.lobeParams1[0] = mat->sheenColor.x;
                        consts.lobeParams1[1] = mat->sheenColor.y;
                        consts.lobeParams1[2] = mat->sheenColor.z;
                        consts.lobeParams1[3] = mat->anisotropyAngle;
                        consts.weatherParams[1] = mat->porosity;
                        consts.weatherParams[2] = mat->clearcoatF0;
                        consts.uvTilingOffset[0] = mat->uvTiling.x;
                        consts.uvTilingOffset[1] = mat->uvTiling.y;
                        consts.uvTilingOffset[2] = mat->uvOffset.x;
                        consts.uvTilingOffset[3] = mat->uvOffset.y;
                        consts.uvAndMatParams[0] = DegToRad(mat->uvRotationDeg);
                        consts.uvAndMatParams[1] = std::clamp(mat->ambientOcclusion, 0.0f, 1.0f);
                        consts.uvAndMatParams[2] = std::clamp(mat->specular, 0.0f, 1.0f);
                        consts.uvAndMatParams[3] = (mat->shadingModel == 5u) ? 5.0f : ((mat->shadingModel == 1u) ? 1.0f : 0.0f);
                        consts.colorGrade0[0] = mat->colorHueShift;
                        consts.colorGrade0[1] = std::clamp(mat->colorSaturation, 0.0f, 3.0f);
                        consts.colorGrade0[2] = std::clamp(mat->colorBrightness, -1.0f, 1.0f);
                        consts.colorGrade0[3] = std::clamp(mat->colorContrast, 0.0f, 4.0f);
                        consts.colorGrade1[0] = std::clamp(mat->colorGamma, 0.1f, 4.0f);
                        consts.colorGrade1[1] = std::clamp(mat->colorTemperature, -1.0f, 1.0f);
                        consts.colorGrade1[2] = std::clamp(mat->colorTint, -1.0f, 1.0f);
                        consts.colorGrade1[3] = std::clamp(mat->colorInvert, 0.0f, 1.0f);
                        consts.translucencyParams[0] = std::clamp(mat->opacity, 0.0f, 1.0f);
                        consts.translucencyParams[1] = std::clamp(mat->ior, 1.0f, 2.5f);
                        consts.translucencyParams[2] = std::clamp(mat->opacityMaskClip, 0.0f, 1.0f);
                        consts.translucencyParams[3] = static_cast<f32>(std::min(mat->blendMode, 3u));

                        if (!mat->albedoMapPath.empty())            albedoSrv = texLoader.GetOrLoadSrv(mat->albedoMapPath, false);
                        if (!mat->normalMapPath.empty())            normalSrv = texLoader.GetOrLoadSrv(mat->normalMapPath, true);
                        if (!mat->metallicRoughnessMapPath.empty()) mrSrv     = texLoader.GetOrLoadSrv(mat->metallicRoughnessMapPath, false);
                    } else if (isCustomMesh) {
                        consts.baseColorAndMetallic[0] = 0.82f; consts.baseColorAndMetallic[1] = 0.84f; consts.baseColorAndMetallic[2] = 0.88f;
                    } else if (registry->all_of<LightComponent>(entity)) {
                        const auto& lc = registry->get<LightComponent>(entity);
                        consts.baseColorAndMetallic[0] = lc.color.x; consts.baseColorAndMetallic[1] = lc.color.y; consts.baseColorAndMetallic[2] = lc.color.z;
                        consts.emissiveAndIntensity[0] = lc.color.x; consts.emissiveAndIntensity[1] = lc.color.y; consts.emissiveAndIntensity[2] = lc.color.z;
                        consts.emissiveAndIntensity[3] = 1.6f;
                    } else if (registry->all_of<RigidBodyComponent>(entity) && registry->get<RigidBodyComponent>(entity).isStatic) {
                        consts.baseColorAndMetallic[0] = 0.35f; consts.baseColorAndMetallic[1] = 0.38f; consts.baseColorAndMetallic[2] = 0.44f;
                    } else {
                        consts.baseColorAndMetallic[0] = 0.32f; consts.baseColorAndMetallic[1] = 0.62f; consts.baseColorAndMetallic[2] = 0.92f;
                    }

                    if (isSelected && !liveGraphPipe && passPipe == solidPipe) {
                        consts.emissiveAndIntensity[0] = std::max(consts.emissiveAndIntensity[0], 0.95f);
                        consts.emissiveAndIntensity[1] = std::max(consts.emissiveAndIntensity[1], 0.65f);
                        consts.emissiveAndIntensity[2] = std::max(consts.emissiveAndIntensity[2], 0.15f);
                        consts.emissiveAndIntensity[3] = std::max(consts.emissiveAndIntensity[3], 0.25f);
                    }

                    cl->SetGraphicsRootDescriptorTable(7, D3D12_GPU_DESCRIPTOR_HANDLE{ albedoSrv.gpuPtr });
                    cl->SetGraphicsRootDescriptorTable(8, D3D12_GPU_DESCRIPTOR_HANDLE{ normalSrv.gpuPtr });
                    cl->SetGraphicsRootDescriptorTable(9, D3D12_GPU_DESCRIPTOR_HANDLE{ mrSrv.gpuPtr });

                    if (bindConstants(cl, consts)) {
                        cl->DrawIndexedInstanced(idxCount, 1, 0, 0, 0);
                        stats.visibleEntities++;
                        stats.drawCalls++;
                        stats.triangles += idxCount / 3;
                    }
                };

                for (auto [entity, transform] : registry->view<TransformComponent>().each()) {
                    stats.totalEntities++;
                    const auto* tag = registry->try_get<TagComponent>(entity);
                    if (tag && !tag->visible) continue;

                    const bool isCloth   = registry->all_of<ClothComponent>(entity);
                    const auto* meshComp = registry->try_get<MeshComponent>(entity);

                    // Pure organizational Group containers, Sprite2D-only, Light, or Camera entities have no 3D mesh; do not draw a dummy cube
                    if (!meshComp && !isCloth &&
                        (registry->all_of<Sprite2DComponent>(entity) ||
                         registry->all_of<LightComponent>(entity) ||
                         registry->all_of<CameraComponent>(entity))) {
                        continue;
                    }
                    if (tag && (tag->tag == "Group" || tag->tag == "AutoRigBone") && !meshComp && !isCloth) {
                        continue;
                    }

                    if (const auto* mat = registry->try_get<MaterialComponent>(entity)) {
                        if (mat->blendMode == 2u || mat->blendMode == 3u) {
                            const Mat4 wm = isCloth ? Mat4::Identity() : ComputeEntityWorldMatrix(*registry, entity);
                            Vec3 center(wm.m[12], wm.m[13], wm.m[14]);
                            if (meshComp && meshComp->hasBounds) {
                                const Vec3 lc = (meshComp->boundsMin + meshComp->boundsMax) * 0.5f;
                                center = Vec3(
                                    wm.m[0] * lc.x + wm.m[4] * lc.y + wm.m[8]  * lc.z + wm.m[12],
                                    wm.m[1] * lc.x + wm.m[5] * lc.y + wm.m[9]  * lc.z + wm.m[13],
                                    wm.m[2] * lc.x + wm.m[6] * lc.y + wm.m[10] * lc.z + wm.m[14]
                                );
                            }
                            const Vec3 d = center - camera.position;
                            translucentQueue.push_back({ entity, d.x * d.x + d.y * d.y + d.z * d.z, mat->blendMode });
                            continue;
                        }
                    }

                    drawEntity3D(entity, transform, solidPipe);
                }

                // Pass 2: Translucent / Glass & Additive meshes sorted back-to-front (after all opaque geometry)
                if (!translucentQueue.empty()) {
                    // Tier 1 AAA Translucency: Copy opaque SceneColor + SceneDepth (Reversed-Z) for real Snell Refraction,
                    // Rough Frosted Glass blur, Beer-Lambert depth absorption & Ocean Shoreline Foam!
                    bool hasSceneCopy = false;
                    if (!useMsaa && sceneColorCopy_.Valid() && sceneDepthCopy_.Valid()) {
                        const auto* scCopyTex = gpu.GetTexture(sceneColorCopy_);
                        const auto* sdCopyTex = gpu.GetTexture(sceneDepthCopy_);
                        if (scCopyTex && sdCopyTex && colorTex && depthTex) {
                            const D3D12_RESOURCE_STATES prevCopyState = sceneCopyInitialized_
                                ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
                                : D3D12_RESOURCE_STATE_COMMON;
                            D3D12_RESOURCE_BARRIER preCopy[4]{};
                            preCopy[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            preCopy[0].Transition = { colorTex->resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE };
                            preCopy[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            preCopy[1].Transition = { scCopyTex->resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                prevCopyState, D3D12_RESOURCE_STATE_COPY_DEST };
                            preCopy[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            preCopy[2].Transition = { depthTex->resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_COPY_SOURCE };
                            preCopy[3].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            preCopy[3].Transition = { sdCopyTex->resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                prevCopyState, D3D12_RESOURCE_STATE_COPY_DEST };
                            cl->ResourceBarrier(4, preCopy);

                            cl->CopyResource(scCopyTex->resource, colorTex->resource);
                            cl->CopyResource(sdCopyTex->resource, depthTex->resource);

                            D3D12_RESOURCE_BARRIER postCopy[4]{};
                            postCopy[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            postCopy[0].Transition = { colorTex->resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET };
                            postCopy[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            postCopy[1].Transition = { scCopyTex->resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                            postCopy[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            postCopy[2].Transition = { depthTex->resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE };
                            postCopy[3].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            postCopy[3].Transition = { sdCopyTex->resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                            cl->ResourceBarrier(4, postCopy);
                            sceneCopyInitialized_ = true;
                            hasSceneCopy = true;
                        }
                    }

                    std::sort(translucentQueue.begin(), translucentQueue.end(),
                        [](const TranslucentEntry& a, const TranslucentEntry& b) { return a.distSq > b.distSq; });
                    for (const auto& te : translucentQueue) {
                        const RHI::Pipeline* p = (te.blendMode == 3u) ? additivePipe : translucentPipe;
                        if (hasSceneCopy) {
                            if (currentPipe != p) {
                                currentPipe = p;
                                cl->SetGraphicsRootSignature(currentPipe->rootSignature);
                                cl->SetPipelineState(currentPipe->pso);
                                bindSharedResources();
                            }
                            cl->SetGraphicsRootDescriptorTable(12, D3D12_GPU_DESCRIPTOR_HANDLE{ sceneColorCopySrv_.gpuPtr });
                            cl->SetGraphicsRootDescriptorTable(13, D3D12_GPU_DESCRIPTOR_HANDLE{ sceneDepthCopySrv_.gpuPtr });
                        }
                        drawEntity3D(te.entity, registry->get<TransformComponent>(te.entity), p);
                    }
                    if (hasSceneCopy) {
                        cl->SetGraphicsRootDescriptorTable(12, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultWhiteSrv.gpuPtr });
                        cl->SetGraphicsRootDescriptorTable(13, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultWhiteSrv.gpuPtr });
                    }
                }

                // Sprites 2D Animados (HD-2D: PBR + StrataBake + Sombras + Alpha Cutout)
                const auto* spVB = gpu.GetBuffer(spriteQuadVB_);
                const auto* spIB = gpu.GetBuffer(spriteQuadIB_);
                if (spVB && spIB) {
                    if (currentPipe != solidPipe) {
                        currentPipe = solidPipe;
                        cl->SetGraphicsRootSignature(currentPipe->rootSignature);
                        cl->SetPipelineState(currentPipe->pso);
                        bindSharedResources();
                    }
                    D3D12_VERTEX_BUFFER_VIEW spVbv{ spVB->resource->GetGPUVirtualAddress(), static_cast<UINT>(spVB->size), spVB->stride };
                    D3D12_INDEX_BUFFER_VIEW  spIbv{ spIB->resource->GetGPUVirtualAddress(), static_cast<UINT>(spIB->size), DXGI_FORMAT_R32_UINT };
                    cl->IASetVertexBuffers(0, 1, &spVbv);
                    cl->IASetIndexBuffer(&spIbv);
                    cl->SetGraphicsRootDescriptorTable(6, D3D12_GPU_DESCRIPTOR_HANDLE{ envHdrSrv.gpuPtr });
                    cl->SetGraphicsRootDescriptorTable(8, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultNormalSrv.gpuPtr });
                    cl->SetGraphicsRootDescriptorTable(9, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultWhiteSrv.gpuPtr });

                    for (auto [entity, tr, sp] : registry->view<TransformComponent, Sprite2DComponent>().each()) {
                        if (!sp.visible) continue;
                        if (auto* tag = registry->try_get<TagComponent>(entity); tag && !tag->visible) continue;

                        const Mat4 entWorld = ComputeEntityWorldMatrix(*registry, entity);
                        const Vec3 entPos(entWorld.m[12], entWorld.m[13], entWorld.m[14]);
                        Vec2 effSize = sp.size;
                        if (!sp.flipbookPath.empty()) {
                            if (const auto* fb = Sprites::FlipbookCache::Get().GetOrLoad(sp.flipbookPath)) {
                                u32 tw = 0u, th = 0u;
                                texLoader.GetTextureSize(sp.texturePath, tw, th);
                                effSize = fb->WorldSizeForClip(fb->FindClip(sp.activeClip), tw, th);
                            }
                        }
                        const f32  w = std::max(0.01f, effSize.x * std::abs(tr.scale.x));
                        const f32  h = std::max(0.01f, effSize.y * std::abs(tr.scale.y));
                        const f32  autoGroundY = (sp.pivot.y <= 0.001f) ? (texLoader.GetBottomPadForUV(sp.texturePath, sp.uvMin, sp.uvMax) * h) : 0.0f;
                        const Mat4 pivotShift = Mat4::Translation(Vec3((0.5f - sp.pivot.x) * w, -sp.pivot.y * h - autoGroundY + sp.groundOffsetY, 0.0f)) * Mat4::Scale(Vec3(w, h, 1.0f));

                        Mat4 world = Mat4::Identity();
                        if (sp.billboardMode == 1u) {
                            // Cylindrical Y-axis billboard (HD-2D upright character facing camera)
                            const f32 dx = camera.position.x - entPos.x;
                            const f32 dz = camera.position.z - entPos.z;
                            const f32 yaw = std::atan2(dx, dz);
                            world = Mat4::Translation(entPos) * Mat4::RotationY(yaw) * pivotShift;
                        } else if (sp.billboardMode == 2u) {
                            // Full camera-facing billboard
                            Mat4 bb = Mat4::Identity();
                            bb.m[0] = camFrame.right.x;    bb.m[1] = camFrame.right.y;    bb.m[2] = camFrame.right.z;
                            bb.m[4] = camFrame.up.x;       bb.m[5] = camFrame.up.y;       bb.m[6] = camFrame.up.z;
                            bb.m[8] = -camFrame.forward.x; bb.m[9] = -camFrame.forward.y; bb.m[10] = -camFrame.forward.z;
                            bb.m[12] = entPos.x;           bb.m[13] = entPos.y;           bb.m[14] = entPos.z;
                            world = bb * pivotShift;
                        } else {
                            // World 3D Plane respecting full Transform rotation
                            world = Mat4::Translation(entPos) * Mat4::RotationEuler(tr.rotation) * pivotShift;
                        }

                        const Mat4 mvp = viewProj * world;
                        std::memcpy(consts.mvp, mvp.m, sizeof(consts.mvp));
                        std::memcpy(consts.world, world.m, sizeof(consts.world));

                        consts.baseColorAndMetallic[0] = sp.tint.x;
                        consts.baseColorAndMetallic[1] = sp.tint.y;
                        consts.baseColorAndMetallic[2] = sp.tint.z;
                        consts.baseColorAndMetallic[3] = 0.0f;
                        consts.globalParams[2]         = 0.85f;
                        consts.emissiveAndIntensity[0] = 0.0f;
                        consts.emissiveAndIntensity[1] = 0.0f;
                        consts.emissiveAndIntensity[2] = 0.0f;
                        consts.emissiveAndIntensity[3] = 0.0f;
                        consts.lobeParams0[0]          = 0.0f;
                        consts.weatherParams[0]        = 0.0f;
                        consts.weatherParams[3]        = static_cast<f32>(pp.shadowPcfSamples);

                        const f32 u0 = sp.flipX ? sp.uvMax.x : sp.uvMin.x;
                        const f32 u1 = sp.flipX ? sp.uvMin.x : sp.uvMax.x;
                        const f32 v0 = sp.flipY ? sp.uvMax.y : sp.uvMin.y;
                        const f32 v1 = sp.flipY ? sp.uvMin.y : sp.uvMax.y;
                        consts.uvTilingOffset[0] = (u1 - u0);
                        consts.uvTilingOffset[1] = (v1 - v0);
                        consts.uvTilingOffset[2] = u0;
                        consts.uvTilingOffset[3] = v0;

                        const f32 cutoff = std::clamp(sp.alphaCutoff, 0.01f, 0.99f);
                        consts.uvAndMatParams[0] = 0.0f;
                        consts.uvAndMatParams[1] = 1.0f;
                        consts.uvAndMatParams[2] = sp.pixelPerfect ? -0.25f : 0.25f;
                        consts.uvAndMatParams[3] = sp.litPbr ? -cutoff : (2.0f + cutoff);
                        consts.colorGrade0[0] = 0.0f; consts.colorGrade0[1] = 1.0f; consts.colorGrade0[2] = 0.0f; consts.colorGrade0[3] = 1.0f;
                        consts.colorGrade1[0] = 1.0f; consts.colorGrade1[1] = 0.0f; consts.colorGrade1[2] = 0.0f; consts.colorGrade1[3] = 0.0f;
                        consts.translucencyParams[0] = 1.0f; consts.translucencyParams[1] = 1.52f; consts.translucencyParams[2] = 0.3333f; consts.translucencyParams[3] = 0.0f;

                        RHI::DescriptorHandle spSrv = sp.texturePath.empty()
                            ? defaultWhiteSrv
                            : texLoader.GetOrLoadSrv(sp.texturePath, false);
                        cl->SetGraphicsRootDescriptorTable(7, D3D12_GPU_DESCRIPTOR_HANDLE{ spSrv.gpuPtr });

                        if (bindConstants(cl, consts)) {
                            cl->DrawIndexedInstanced(spriteQuadIndexCount_, 1, 0, 0, 0);
                            stats.visibleEntities++;
                            stats.drawCalls++;
                            stats.triangles += spriteQuadIndexCount_ / 3;
                        }
                    }
                }

                // Particulas 3D
                if (currentPipe != solidPipe) {
                    currentPipe = solidPipe;
                    cl->SetGraphicsRootSignature(currentPipe->rootSignature);
                    cl->SetPipelineState(currentPipe->pso);
                    bindSharedResources();
                }
                cl->SetGraphicsRootDescriptorTable(6, D3D12_GPU_DESCRIPTOR_HANDLE{ envHdrSrv.gpuPtr });
                cl->SetGraphicsRootDescriptorTable(7, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultWhiteSrv.gpuPtr });
                cl->SetGraphicsRootDescriptorTable(8, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultNormalSrv.gpuPtr });
                cl->SetGraphicsRootDescriptorTable(9, D3D12_GPU_DESCRIPTOR_HANDLE{ defaultWhiteSrv.gpuPtr });

                D3D12_VERTEX_BUFFER_VIEW partVbv{ defaultVB->resource->GetGPUVirtualAddress(), static_cast<UINT>(defaultVB->size), defaultVB->stride };
                D3D12_INDEX_BUFFER_VIEW  partIbv{ defaultIB->resource->GetGPUVirtualAddress(), static_cast<UINT>(defaultIB->size), DXGI_FORMAT_R32_UINT };
                cl->IASetVertexBuffers(0, 1, &partVbv);
                cl->IASetIndexBuffer(&partIbv);

                for (auto [entity, pe] : registry->view<ParticleEmitterComponent>().each()) {
                    if (!pe.enabled || pe.particles.empty()) continue;
                    if (auto* tag = registry->try_get<TagComponent>(entity); tag && !tag->visible) continue;

                    Mat4 emitterWorld = ComputeEntityWorldMatrix(*registry, entity);
                    Vec3 emitterOrigin(emitterWorld.m[12], emitterWorld.m[13], emitterWorld.m[14]);

                    for (const auto& p : pe.particles) {
                        f32 lifeRatio = 1.0f - Clamp(p.age / std::max(p.lifetime, 0.01f), 0.0f, 1.0f);
                        f32 s = pe.particleSize * (0.3f + 0.7f * lifeRatio);
                        Vec3 worldPos = pe.localSpace ? (emitterOrigin + p.position) : p.position;

                        Mat4 world = Mat4::Translation(worldPos) * Mat4::Scale(Vec3(s, s, s));
                        Mat4 mvp = viewProj * world;

                        std::memcpy(consts.mvp, mvp.m, sizeof(consts.mvp));
                        std::memcpy(consts.world, world.m, sizeof(consts.world));
                        consts.baseColorAndMetallic[0] = pe.color.x;
                        consts.baseColorAndMetallic[1] = pe.color.y;
                        consts.baseColorAndMetallic[2] = pe.color.z;
                        consts.baseColorAndMetallic[3] = 0.0f;
                        consts.lobeParams0[0] = 0.0f;
                        consts.weatherParams[0] = 0.0f;
                        consts.weatherParams[3] = static_cast<f32>(pp.shadowPcfSamples);
                        consts.envParams[0] = envCfg.intensity;
                        consts.envParams[1] = DegToRad(envCfg.rotationDeg);
                        consts.envParams[2] = std::clamp(envCfg.skyboxBlur, 0.0f, 1.0f);
                        consts.envParams[3] = hasHdrEnv ? 1.0f : 0.0f;
                        consts.emissiveAndIntensity[0] = pe.color.x;
                        consts.emissiveAndIntensity[1] = pe.color.y;
                        consts.emissiveAndIntensity[2] = pe.color.z;
                        consts.emissiveAndIntensity[3] = 1.35f * lifeRatio;
                        consts.uvTilingOffset[0] = 1.0f;
                        consts.uvTilingOffset[1] = 1.0f;
                        consts.uvTilingOffset[2] = 0.0f;
                        consts.uvTilingOffset[3] = 0.0f;
                        consts.uvAndMatParams[0] = 0.0f;
                        consts.uvAndMatParams[1] = 1.0f;
                        consts.uvAndMatParams[2] = 0.5f;
                        consts.uvAndMatParams[3] = 0.0f;
                        consts.colorGrade0[0] = 0.0f;
                        consts.colorGrade0[1] = 1.0f;
                        consts.colorGrade0[2] = 0.0f;
                        consts.colorGrade0[3] = 1.0f;
                        consts.colorGrade1[0] = 1.0f;
                        consts.colorGrade1[1] = 0.0f;
                        consts.colorGrade1[2] = 0.0f;
                        consts.colorGrade1[3] = 0.0f;
                        consts.translucencyParams[0] = 1.0f;
                        consts.translucencyParams[1] = 1.52f;
                        consts.translucencyParams[2] = 0.3333f;
                        consts.translucencyParams[3] = 0.0f;

                        if (bindConstants(cl, consts)) {
                            cl->DrawIndexedInstanced(cubeIndexCount_, 1, 0, 0, 0);
                            stats.drawCalls++;
                            stats.triangles += cubeIndexCount_ / 3;
                        }
                    }
                }

                // Hardware MSAA / CSAA_EQAA Resolve -> single-sample HDR colorTarget_
                if (useMsaa) {
                    tracker.Transition(msaaColorTex->resource, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
                    tracker.Transition(colorTex->resource,     D3D12_RESOURCE_STATE_RESOLVE_DEST);
                    tracker.FlushBarriers(cl);

                    cl->ResolveSubresource(colorTex->resource, 0, msaaColorTex->resource, 0, DXGI_FORMAT_R11G11B10_FLOAT);
                }
            }
        );

        // PASE 3: DECIMA GPU TWO-PASS Hi-Z OCCLUSION (Reversed-Z = true)
        if (useDecimaGpuOcclusion) {
            frameGraph_.AddPass(
                "DecimaHiZOcclusion",
                [&](RHI::FrameGraphPassBuilder& b) {
                    b.ReadAllSRV(depthTex->resource);
                },
                [&](ID3D12GraphicsCommandList* cl, RHI::ResourceStateTracker&) {
                    if (!occCfg.freezeOcclusion || !decimaHasValidHiZ_) {
                        decimaOcclusion_.BuildHiZPyramid(cl, depthSrv_, renderWidth_, renderHeight_, true);
                        decimaFrozenViewProj_ = camFrame.viewProj;
                        decimaHasValidHiZ_    = true;
                    }
                    if (!decimaInstances_.empty()) {
                        if (occCfg.decimaUseStaticTiles) {
                            Renderer::BuildDecimaStaticTiles(decimaInstances_, decimaTiles_);
                        }
                        const Mat4& evalVP = occCfg.freezeOcclusion ? decimaFrozenViewProj_ : camFrame.viewProj;
                        decimaOcclusion_.DispatchCullPass(cl, evalVP, decimaInstances_, 0u, true);
                        if (occCfg.decimaEnablePass2) {
                            decimaOcclusion_.DispatchCullPass(cl, evalVP, decimaInstances_, 1u, true);
                        }
                    }
                }
            );
        }

        // PASE 4: STRATA-GI (HDR) + POST-PROCESADO + TONEMAPPING + POST-AA (FXAA / MLAA / SMAA)
        frameGraph_.AddPass(
            "PostProcessAndTonemap",
            [&](RHI::FrameGraphPassBuilder& b) {
                b.ReadSRV(colorTex->resource);
                b.ReadSRV(depthTex->resource);
            },
            [&](ID3D12GraphicsCommandList* cl, RHI::ResourceStateTracker& tracker) {
                PostPassContext postCtx{};
                postCtx.cmd               = cl;
                postCtx.tracker           = &tracker;
                postCtx.width             = width_;
                postCtx.height            = height_;
                postCtx.currentFrameSlot  = currentFrameSlot;
                postCtx.strataGiEnabled   = strataGiEnabled && !useMsaa;
                postCtx.strataGiMode      = strataGiMode;
                postCtx.strataGi15HzBayer = strataGi15HzBayer;
                postCtx.strataGiDebugOnly = strataGiDebugOnly;
                postCtx.strataGiIntensity = strataGiIntensity;
                postCtx.strataGiRadius    = strataGiRadius;
                postCtx.giFrameCounter    = &giFrameCounter_;
                postCtx.giHistoryDirty    = &giHistoryDirty_;
                postCtx.giTex[0]          = giTex0;
                postCtx.giTex[1]          = giTex1;
                postCtx.finalTex          = finalTex;
                postCtx.aaTex             = aaTex;
                postCtx.giCascadePipe     = giCascadePipe;
                postCtx.giCompPipe        = giCompPipe;
                postCtx.aaPipe            = aaPipe;
                postCtx.giCbBuf           = giCbBuf;
                postCtx.giCbMappedPtr     = giCbMappedPtr_;
                postCtx.colorSrv          = colorSrv_;
                postCtx.depthSrv          = depthSrv_;
                postCtx.giRtvs[0]         = giRtvs_[0];
                postCtx.giRtvs[1]         = giRtvs_[1];
                postCtx.giSrvs[0]         = giSrvs_[0];
                postCtx.giSrvs[1]         = giSrvs_[1];
                postCtx.finalRtv          = finalRtv_;
                postCtx.finalSrv          = finalSrv_;
                postCtx.aaRtv             = aaRtv_;
                postCtx.zNear             = camFrame.zNear;
                postCtx.zFar              = camFrame.zFar;
                postCtx.tanHalfFov        = camFrame.tanHalfFov;
                postCtx.aspect            = camFrame.aspect;
                postCtx.renderW           = renderWidth_;
                postCtx.renderH           = renderHeight_;
                postCtx.mbVelX            = mbVelX;
                postCtx.mbVelY            = mbVelY;
                postCtx.pp                = &pp;
                postCtx.cineCam           = &cineCam;
                postCtx.stats             = &stats;
                postCtx.outUsedAaTarget   = &usedAaTarget_;

                ExecutePostProcessPass(postCtx);
                hasFinalFrame_ = true;
            }
        );

        frameGraph_.Execute(cmd);
    }

    // Copies the final tonemapped/AA output directly onto a SwapChain backbuffer (for StrataRuntime standalone)
    void CopyFinalToBackBuffer(ID3D12GraphicsCommandList* cmd, ID3D12Resource* backBuffer) noexcept {
        if (!initialized_ || !hasFinalFrame_ || !cmd || !backBuffer) return;
        auto& gpu = RHI::GpuDevice::Get();
        const RHI::Texture* srcTex = usedAaTarget_ ? gpu.GetTexture(aaTarget_) : gpu.GetTexture(finalTarget_);
        if (!srcTex || !srcTex->resource) return;

        D3D12_RESOURCE_BARRIER pre[2]{};
        pre[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        pre[0].Transition.pResource   = srcTex->resource;
        pre[0].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        pre[0].Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
        pre[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

        pre[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        pre[1].Transition.pResource   = backBuffer;
        pre[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        pre[1].Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_DEST;
        pre[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmd->ResourceBarrier(2, pre);

        cmd->CopyResource(backBuffer, srcTex->resource);

        D3D12_RESOURCE_BARRIER post[2]{};
        post[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        post[0].Transition.pResource   = srcTex->resource;
        post[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        post[0].Transition.StateAfter  = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        post[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

        post[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        post[1].Transition.pResource   = backBuffer;
        post[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        post[1].Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
        post[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmd->ResourceBarrier(2, post);
    }

private:
    bool RebuildForCurrentAntiAliasing(bool forceRebuild) {
        const auto& pp = Renderer::GetGlobalPostProcessSettings();

        u32 desiredRenderW = width_;
        u32 desiredRenderH = height_;
        if (pp.aaMode == Renderer::AntiAliasingMode::SSAA) {
            const f32 sc = std::clamp(pp.ssaaScale, 1.25f, 2.0f);
            desiredRenderW = std::max(64u, static_cast<u32>(std::round(static_cast<f32>(width_)  * sc)));
            desiredRenderH = std::max(64u, static_cast<u32>(std::round(static_cast<f32>(height_) * sc)));
            if (desiredRenderW > 4096u || desiredRenderH > 4096u) {
                const f32 kScale = std::min(4096.0f / static_cast<f32>(desiredRenderW), 4096.0f / static_cast<f32>(desiredRenderH));
                desiredRenderW = std::max(64u, static_cast<u32>(std::round(static_cast<f32>(desiredRenderW) * kScale)));
                desiredRenderH = std::max(64u, static_cast<u32>(std::round(static_cast<f32>(desiredRenderH) * kScale)));
            }
        }

        u32 desiredMsaaSamples = 1u;
        u32 desiredMsaaQuality = 0u;
        if (pp.aaMode == Renderer::AntiAliasingMode::MSAA) {
            desiredMsaaSamples = (pp.msaaSamples >= 8u) ? 8u : ((pp.msaaSamples >= 4u) ? 4u : 2u);
            desiredMsaaQuality = 0u;
        } else if (pp.aaMode == Renderer::AntiAliasingMode::CSAA_EQAA) {
            desiredMsaaSamples = (pp.msaaSamples >= 8u) ? 8u : ((pp.msaaSamples >= 4u) ? 4u : 2u);
            desiredMsaaQuality = 0xFFFFFFFFu;
        }

        const bool msaaChanged = (desiredMsaaSamples != activeMsaaSamples_ || desiredMsaaQuality != activeMsaaQuality_);
        const bool resChanged  = (desiredRenderW != renderWidth_ || desiredRenderH != renderHeight_);
        if (!forceRebuild && !msaaChanged && !resChanged) return true;

        auto& gpu = RHI::GpuDevice::Get();
        gpu.WaitForGPU();

        DestroyResolutionDependentTargets();

        renderWidth_       = desiredRenderW;
        renderHeight_      = desiredRenderH;
        activeMsaaSamples_ = desiredMsaaSamples;
        activeMsaaQuality_ = desiredMsaaQuality;
        clustersBuilt_     = false;
        decimaHasValidHiZ_ = false;
        usedAaTarget_      = false;

        if (!CreateResolutionDependentTargets(width_, height_, renderWidth_, renderHeight_, activeMsaaSamples_, activeMsaaQuality_, false)) {
            return false;
        }
        if (msaaChanged) {
            DestroyMsaaPipelines();
            if (activeMsaaSamples_ > 1u) {
                CreateMsaaPipelines(activeMsaaSamples_, activeMsaaQuality_);
            }
        }
        decimaOcclusion_.Resize(renderWidth_, renderHeight_);
        return true;
    }

    void DestroyMsaaPipelines() noexcept {
        auto& gpu = RHI::GpuDevice::Get();
        if (solidPipelineMsaa_.Valid())       { gpu.DestroyPipeline(solidPipelineMsaa_);       solidPipelineMsaa_ = {}; }
        if (translucentPipelineMsaa_.Valid()) { gpu.DestroyPipeline(translucentPipelineMsaa_); translucentPipelineMsaa_ = {}; }
        if (additivePipelineMsaa_.Valid())    { gpu.DestroyPipeline(additivePipelineMsaa_);    additivePipelineMsaa_ = {}; }
        if (wireframePipelineMsaa_.Valid())   { gpu.DestroyPipeline(wireframePipelineMsaa_);   wireframePipelineMsaa_ = {}; }
        if (linePipelineMsaa_.Valid())      { gpu.DestroyPipeline(linePipelineMsaa_);      linePipelineMsaa_ = {}; }
        if (skyboxPipelineMsaa_.Valid())    { gpu.DestroyPipeline(skyboxPipelineMsaa_);    skyboxPipelineMsaa_ = {}; }
    }

    void PollShaderHotReload() noexcept {
        const bool forced = ForceShaderReloadFlag();
        ForceShaderReloadFlag() = false;
        std::vector<std::string> changed;
        if (!forced && (!shaderHotReloader_.PollChangedFiles(changed) || changed.empty())) return;

        auto& compiler = RHI::ShaderCompiler::Get();
        auto& gpu      = RHI::GpuDevice::Get();
        auto compile = [&](const char* fallbackSrc, const char* filename, const char* entry, RHI::ShaderStage stage) {
            RHI::ShaderCompileDesc d{};
            d.sourceName = filename;
            d.entryPoint = entry;
            d.stage      = stage;
            return compiler.CompileFromFileOrFallback(filename, fallbackSrc, d);
        };

        // Recompile only affected pipeline groups cleanly with deferred deletion of previous PSOs
        auto replacePipe = [&](RHI::Handle& slot, RHI::Handle fresh) {
            if (fresh.Valid()) {
                if (slot.Valid()) gpu.DestroyPipeline(slot);
                slot = fresh;
            }
        };

        const auto litVs    = compile(ViewportShaders::kLitShaderHLSL,         "LitPBR.hlsl",            "VSMain", RHI::ShaderStage::Vertex);
        const auto litPs    = compile(ViewportShaders::kLitShaderHLSL,         "LitPBR.hlsl",            "PSMain", RHI::ShaderStage::Pixel);
        const auto skyVs    = compile(ViewportShaders::kSkyboxShaderHLSL,      "Skybox.hlsl",            "VSMain", RHI::ShaderStage::Vertex);
        const auto skyPs    = compile(ViewportShaders::kSkyboxShaderHLSL,      "Skybox.hlsl",            "PSMain", RHI::ShaderStage::Pixel);
        const auto giCascVs = compile(ViewportShaders::kStrataGiCascadeHLSL,   "StrataGiCascade.hlsl",   "VSMain", RHI::ShaderStage::Vertex);
        const auto giCascPs = compile(ViewportShaders::kStrataGiCascadeHLSL,   "StrataGiCascade.hlsl",   "PSMain", RHI::ShaderStage::Pixel);
        const auto giCompVs = compile(ViewportShaders::kStrataGiCompositeHLSL, "StrataGiComposite.hlsl", "VSMain", RHI::ShaderStage::Vertex);
        const auto giCompPs = compile(ViewportShaders::kStrataGiCompositeHLSL, "StrataGiComposite.hlsl", "PSMain", RHI::ShaderStage::Pixel);
        const auto aaVs     = compile(ViewportShaders::kPostProcessAAHLSL,     "PostAA.hlsl",            "VSMain", RHI::ShaderStage::Vertex);
        const auto aaPs     = compile(ViewportShaders::kPostProcessAAHLSL,     "PostAA.hlsl",            "PSMain", RHI::ShaderStage::Pixel);

        if (litVs.Valid() && litPs.Valid()) {
            RHI::PipelineDesc solidDesc{};
            solidDesc.vertexShaderBytecode = litVs.Data(); solidDesc.vertexShaderSize = litVs.Size();
            solidDesc.pixelShaderBytecode  = litPs.Data(); solidDesc.pixelShaderSize  = litPs.Size();
            solidDesc.renderTargetFormat   = RHI::TextureFormat::R11G11B10F;
            solidDesc.depthFormat          = RHI::TextureFormat::D32F;
            solidDesc.depthEnable          = true;
            solidDesc.reversedZ            = true;
            replacePipe(solidPipeline_, gpu.CreatePipeline(solidDesc));
            RHI::PipelineDesc transDesc = solidDesc;
            transDesc.blendMode  = RHI::BlendMode::PremultipliedAlpha;
            transDesc.depthWrite = false;
            transDesc.twoSided   = true;
            replacePipe(translucentPipeline_, gpu.CreatePipeline(transDesc));
            RHI::PipelineDesc addDesc = transDesc;
            addDesc.blendMode = RHI::BlendMode::Additive;
            replacePipe(additivePipeline_, gpu.CreatePipeline(addDesc));
            RHI::PipelineDesc wireDesc = solidDesc; wireDesc.wireframe = true;
            replacePipe(wireframePipeline_, gpu.CreatePipeline(wireDesc));
        }
        if (skyVs.Valid() && skyPs.Valid()) {
            RHI::PipelineDesc skyDesc{};
            skyDesc.vertexShaderBytecode = skyVs.Data(); skyDesc.vertexShaderSize = skyVs.Size();
            skyDesc.pixelShaderBytecode  = skyPs.Data(); skyDesc.pixelShaderSize  = skyPs.Size();
            skyDesc.renderTargetFormat   = RHI::TextureFormat::R11G11B10F;
            skyDesc.depthEnable          = false;
            skyDesc.noInputLayout        = true;
            replacePipe(skyboxPipeline_, gpu.CreatePipeline(skyDesc));
        }
        if (giCascVs.Valid() && giCascPs.Valid()) {
            RHI::PipelineDesc d{};
            d.vertexShaderBytecode = giCascVs.Data(); d.vertexShaderSize = giCascVs.Size();
            d.pixelShaderBytecode  = giCascPs.Data(); d.pixelShaderSize  = giCascPs.Size();
            d.renderTargetFormat   = RHI::TextureFormat::RGBA16F;
            d.depthEnable          = false; d.noInputLayout = true;
            replacePipe(giCascadePipeline_, gpu.CreatePipeline(d));
        }
        if (giCompVs.Valid() && giCompPs.Valid()) {
            RHI::PipelineDesc d{};
            d.vertexShaderBytecode = giCompVs.Data(); d.vertexShaderSize = giCompVs.Size();
            d.pixelShaderBytecode  = giCompPs.Data(); d.pixelShaderSize  = giCompPs.Size();
            d.renderTargetFormat   = RHI::TextureFormat::RGBA8;
            d.depthEnable          = false; d.noInputLayout = true;
            replacePipe(giCompositePipeline_, gpu.CreatePipeline(d));
        }
        if (aaVs.Valid() && aaPs.Valid()) {
            RHI::PipelineDesc d{};
            d.vertexShaderBytecode = aaVs.Data(); d.vertexShaderSize = aaVs.Size();
            d.pixelShaderBytecode  = aaPs.Data(); d.pixelShaderSize  = aaPs.Size();
            d.renderTargetFormat   = RHI::TextureFormat::RGBA8;
            d.depthEnable          = false; d.noInputLayout = true;
            replacePipe(aaPipeline_, gpu.CreatePipeline(d));
        }
        if (activeMsaaSamples_ > 1u) {
            DestroyMsaaPipelines();
            CreateMsaaPipelines(activeMsaaSamples_, activeMsaaQuality_);
        }
    }

    bool CreateMsaaPipelines(u32 sampleCount, u32 sampleQuality) {
        if (sampleCount <= 1u) return true;
        auto& compiler = RHI::ShaderCompiler::Get();
        auto compile = [&](const char* fallbackSrc, const char* filename, const char* entry, RHI::ShaderStage stage) {
            RHI::ShaderCompileDesc d{};
            d.sourceName = filename;
            d.entryPoint = entry;
            d.stage      = stage;
            return compiler.CompileFromFileOrFallback(filename, fallbackSrc, d);
        };

        const auto litVs  = compile(ViewportShaders::kLitShaderHLSL,    "LitPBR.hlsl", "VSMain", RHI::ShaderStage::Vertex);
        const auto litPs  = compile(ViewportShaders::kLitShaderHLSL,    "LitPBR.hlsl", "PSMain", RHI::ShaderStage::Pixel);
        const auto gridVs = compile(ViewportShaders::kGridShaderHLSL,   "Grid.hlsl",   "VSMain", RHI::ShaderStage::Vertex);
        const auto gridPs = compile(ViewportShaders::kGridShaderHLSL,   "Grid.hlsl",   "PSMain", RHI::ShaderStage::Pixel);
        const auto skyVs  = compile(ViewportShaders::kSkyboxShaderHLSL, "Skybox.hlsl", "VSMain", RHI::ShaderStage::Vertex);
        const auto skyPs  = compile(ViewportShaders::kSkyboxShaderHLSL, "Skybox.hlsl", "PSMain", RHI::ShaderStage::Pixel);
        if (!litVs.Valid() || !litPs.Valid() || !gridVs.Valid() || !gridPs.Valid() || !skyVs.Valid() || !skyPs.Valid()) return false;

        auto& gpu = RHI::GpuDevice::Get();
        RHI::PipelineDesc solidDesc{};
        solidDesc.vertexShaderBytecode = litVs.Data();
        solidDesc.vertexShaderSize     = litVs.Size();
        solidDesc.pixelShaderBytecode  = litPs.Data();
        solidDesc.pixelShaderSize      = litPs.Size();
        solidDesc.renderTargetFormat   = RHI::TextureFormat::R11G11B10F;
        solidDesc.depthFormat          = RHI::TextureFormat::D32F;
        solidDesc.depthEnable          = true;
        solidDesc.reversedZ            = true;
        solidDesc.sampleCount          = sampleCount;
        solidDesc.sampleQuality        = sampleQuality;
        solidPipelineMsaa_ = gpu.CreatePipeline(solidDesc);

        RHI::PipelineDesc transDesc = solidDesc;
        transDesc.blendMode  = RHI::BlendMode::PremultipliedAlpha;
        transDesc.depthWrite = false;
        transDesc.twoSided   = true;
        translucentPipelineMsaa_ = gpu.CreatePipeline(transDesc);

        RHI::PipelineDesc addDesc = transDesc;
        addDesc.blendMode = RHI::BlendMode::Additive;
        additivePipelineMsaa_ = gpu.CreatePipeline(addDesc);

        RHI::PipelineDesc wireDesc = solidDesc;
        wireDesc.wireframe = true;
        wireframePipelineMsaa_ = gpu.CreatePipeline(wireDesc);

        RHI::PipelineDesc lineDesc{};
        lineDesc.vertexShaderBytecode = gridVs.Data();
        lineDesc.vertexShaderSize     = gridVs.Size();
        lineDesc.pixelShaderBytecode  = gridPs.Data();
        lineDesc.pixelShaderSize      = gridPs.Size();
        lineDesc.renderTargetFormat   = RHI::TextureFormat::R11G11B10F;
        lineDesc.depthFormat          = RHI::TextureFormat::D32F;
        lineDesc.depthEnable          = true;
        lineDesc.reversedZ            = true;
        lineDesc.lineList             = true;
        lineDesc.sampleCount          = sampleCount;
        lineDesc.sampleQuality        = sampleQuality;
        linePipelineMsaa_ = gpu.CreatePipeline(lineDesc);

        RHI::PipelineDesc skyDesc{};
        skyDesc.vertexShaderBytecode = skyVs.Data();
        skyDesc.vertexShaderSize     = skyVs.Size();
        skyDesc.pixelShaderBytecode  = skyPs.Data();
        skyDesc.pixelShaderSize      = skyPs.Size();
        skyDesc.renderTargetFormat   = RHI::TextureFormat::R11G11B10F;
        skyDesc.depthEnable          = false;
        skyDesc.noInputLayout        = true;
        skyDesc.sampleCount          = sampleCount;
        skyDesc.sampleQuality        = sampleQuality;
        skyboxPipelineMsaa_ = gpu.CreatePipeline(skyDesc);

        return solidPipelineMsaa_.Valid() && wireframePipelineMsaa_.Valid() && linePipelineMsaa_.Valid() && skyboxPipelineMsaa_.Valid();
    }

    void DestroyResolutionDependentTargets() noexcept {
        auto& gpu = RHI::GpuDevice::Get();
        if (msaaColorTarget_.Valid()) {
            if (const auto* t = gpu.GetTexture(msaaColorTarget_)) frameGraph_.UnregisterResource(t->resource);
            gpu.DestroyTexture(msaaColorTarget_);
            msaaColorTarget_ = {};
        }
        if (msaaDepthTarget_.Valid()) {
            if (const auto* t = gpu.GetTexture(msaaDepthTarget_)) frameGraph_.UnregisterResource(t->resource);
            gpu.DestroyTexture(msaaDepthTarget_);
            msaaDepthTarget_ = {};
        }
        for (int i = 0; i < 2; ++i) {
            if (giTargets_[i].Valid()) {
                if (const auto* t = gpu.GetTexture(giTargets_[i])) frameGraph_.UnregisterResource(t->resource);
                gpu.DestroyTexture(giTargets_[i]);
                giTargets_[i] = {};
            }
        }
        giHistoryDirty_ = true;
        if (aaTarget_.Valid()) {
            if (const auto* t = gpu.GetTexture(aaTarget_)) frameGraph_.UnregisterResource(t->resource);
            gpu.DestroyTexture(aaTarget_);
            aaTarget_ = {};
        }
        if (finalTarget_.Valid()) {
            if (const auto* t = gpu.GetTexture(finalTarget_)) frameGraph_.UnregisterResource(t->resource);
            gpu.DestroyTexture(finalTarget_);
            finalTarget_ = {};
        }
        if (colorTarget_.Valid()) {
            if (const auto* t = gpu.GetTexture(colorTarget_)) frameGraph_.UnregisterResource(t->resource);
            gpu.DestroyTexture(colorTarget_);
            colorTarget_ = {};
        }
        if (depthTarget_.Valid()) {
            if (const auto* t = gpu.GetTexture(depthTarget_)) frameGraph_.UnregisterResource(t->resource);
            gpu.DestroyTexture(depthTarget_);
            depthTarget_ = {};
        }
        if (sceneColorCopy_.Valid()) {
            gpu.DestroyTexture(sceneColorCopy_);
            sceneColorCopy_ = {};
        }
        if (sceneDepthCopy_.Valid()) {
            gpu.DestroyTexture(sceneDepthCopy_);
            sceneDepthCopy_ = {};
        }
        sceneCopyInitialized_ = false;
    }

    bool CreateResolutionDependentTargets(u32 displayW, u32 displayH, u32 renderW, u32 renderH, u32 msaaSamples, u32 msaaQuality, bool allocateDescriptors) {
        auto& gpu = RHI::GpuDevice::Get();
        auto* d3d = gpu.GetDevice();
        if (!d3d) return false;

        RHI::TextureDesc hdrDesc{};
        hdrDesc.width = renderW;
        hdrDesc.height = renderH;
        hdrDesc.format = RHI::TextureFormat::R11G11B10F;
        hdrDesc.usage = RHI::TextureUsage::RenderTarget;
        colorTarget_    = gpu.CreateTexture(hdrDesc);
        RHI::TextureDesc scCopyDesc = hdrDesc;
        scCopyDesc.usage = RHI::TextureUsage::ShaderResource;
        sceneColorCopy_ = gpu.CreateTexture(scCopyDesc);

        RHI::TextureDesc ldrDesc{};
        ldrDesc.width = displayW;
        ldrDesc.height = displayH;
        ldrDesc.format = RHI::TextureFormat::RGBA8;
        ldrDesc.usage = RHI::TextureUsage::RenderTarget;
        finalTarget_ = gpu.CreateTexture(ldrDesc);
        aaTarget_    = gpu.CreateTexture(ldrDesc);

        RHI::TextureDesc giDesc{};
        giDesc.width = std::max(1u, displayW / 2);
        giDesc.height = std::max(1u, displayH / 2);
        giDesc.format = RHI::TextureFormat::R11G11B10F;
        giDesc.usage = RHI::TextureUsage::RenderTarget;
        giTargets_[0] = gpu.CreateTexture(giDesc);
        giTargets_[1] = gpu.CreateTexture(giDesc);

        RHI::TextureDesc depthDesc{};
        depthDesc.width = renderW;
        depthDesc.height = renderH;
        depthDesc.format = RHI::TextureFormat::R32Typeless;
        depthDesc.usage = RHI::TextureUsage::DepthStencil;
        depthDesc.depthClearValue = 0.0f;
        depthTarget_ = gpu.CreateTexture(depthDesc);
        RHI::TextureDesc sdCopyDesc = depthDesc;
        sdCopyDesc.usage = RHI::TextureUsage::ShaderResource;
        sceneDepthCopy_ = gpu.CreateTexture(sdCopyDesc);

        if (msaaSamples > 1u) {
            RHI::TextureDesc msaaColDesc = hdrDesc;
            msaaColDesc.sampleCount   = msaaSamples;
            msaaColDesc.sampleQuality = msaaQuality;
            msaaColorTarget_ = gpu.CreateTexture(msaaColDesc);

            RHI::TextureDesc msaaDepDesc{};
            msaaDepDesc.width           = renderW;
            msaaDepDesc.height          = renderH;
            msaaDepDesc.format          = RHI::TextureFormat::D32F;
            msaaDepDesc.usage           = RHI::TextureUsage::DepthStencil;
            msaaDepDesc.depthClearValue = 0.0f;
            msaaDepDesc.sampleCount     = msaaSamples;
            msaaDepDesc.sampleQuality   = msaaQuality;
            msaaDepthTarget_ = gpu.CreateTexture(msaaDepDesc);
        }

        if (!colorTarget_.Valid() || !finalTarget_.Valid() || !aaTarget_.Valid() ||
            !giTargets_[0].Valid() || !giTargets_[1].Valid() || !depthTarget_.Valid()) {
            return false;
        }

        if (allocateDescriptors) {
            colorRtv_     = gpu.AllocateRtv();
            colorSrv_     = gpu.AllocateCbvSrvUav();
            finalRtv_     = gpu.AllocateRtv();
            finalSrv_     = gpu.AllocateCbvSrvUav();
            aaRtv_        = gpu.AllocateRtv();
            aaSrv_        = gpu.AllocateCbvSrvUav();
            giRtvs_[0]    = gpu.AllocateRtv();
            giRtvs_[1]    = gpu.AllocateRtv();
            giSrvs_[0]    = gpu.AllocateCbvSrvUav();
            giSrvs_[1]    = gpu.AllocateCbvSrvUav();
            depthDsv_     = gpu.AllocateDsv();
            depthSrv_     = gpu.AllocateCbvSrvUav();
            msaaColorRtv_ = gpu.AllocateRtv();
            msaaDepthDsv_ = gpu.AllocateDsv();
            sceneColorCopySrv_ = gpu.AllocateCbvSrvUav();
            sceneDepthCopySrv_ = gpu.AllocateCbvSrvUav();
        }

        if (!colorRtv_.Valid() || !colorSrv_.Valid() || !finalRtv_.Valid() || !finalSrv_.Valid() ||
            !aaRtv_.Valid() || !aaSrv_.Valid() ||
            !giRtvs_[0].Valid() || !giRtvs_[1].Valid() || !giSrvs_[0].Valid() || !giSrvs_[1].Valid() ||
            !depthDsv_.Valid() || !depthSrv_.Valid() || !msaaColorRtv_.Valid() || !msaaDepthDsv_.Valid()) {
            return false;
        }

        const auto* colorTex = gpu.GetTexture(colorTarget_);
        const auto* finalTex = gpu.GetTexture(finalTarget_);
        const auto* aaTex    = gpu.GetTexture(aaTarget_);
        const auto* giTex0   = gpu.GetTexture(giTargets_[0]);
        const auto* giTex1   = gpu.GetTexture(giTargets_[1]);
        const auto* depthTex = gpu.GetTexture(depthTarget_);

        frameGraph_.RegisterResource(colorTex->resource, D3D12_RESOURCE_STATE_RENDER_TARGET);
        frameGraph_.RegisterResource(finalTex->resource, D3D12_RESOURCE_STATE_RENDER_TARGET);
        frameGraph_.RegisterResource(aaTex->resource,    D3D12_RESOURCE_STATE_RENDER_TARGET);
        frameGraph_.RegisterResource(giTex0->resource,   D3D12_RESOURCE_STATE_RENDER_TARGET);
        frameGraph_.RegisterResource(giTex1->resource,   D3D12_RESOURCE_STATE_RENDER_TARGET);
        frameGraph_.RegisterResource(depthTex->resource, D3D12_RESOURCE_STATE_DEPTH_WRITE);

        d3d->CreateRenderTargetView(colorTex->resource, nullptr, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(colorRtv_.cpuPtr) });
        d3d->CreateRenderTargetView(finalTex->resource, nullptr, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(finalRtv_.cpuPtr) });
        d3d->CreateRenderTargetView(aaTex->resource,    nullptr, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(aaRtv_.cpuPtr) });
        d3d->CreateRenderTargetView(giTex0->resource,   nullptr, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(giRtvs_[0].cpuPtr) });
        d3d->CreateRenderTargetView(giTex1->resource,   nullptr, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(giRtvs_[1].cpuPtr) });

        if (msaaColorTarget_.Valid() && msaaDepthTarget_.Valid()) {
            const auto* msaaColTex = gpu.GetTexture(msaaColorTarget_);
            const auto* msaaDepTex = gpu.GetTexture(msaaDepthTarget_);
            frameGraph_.RegisterResource(msaaColTex->resource, D3D12_RESOURCE_STATE_RENDER_TARGET);
            frameGraph_.RegisterResource(msaaDepTex->resource, D3D12_RESOURCE_STATE_DEPTH_WRITE);

            D3D12_RENDER_TARGET_VIEW_DESC msaaRtvDesc{};
            msaaRtvDesc.Format        = DXGI_FORMAT_R11G11B10_FLOAT;
            msaaRtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMS;
            d3d->CreateRenderTargetView(msaaColTex->resource, &msaaRtvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(msaaColorRtv_.cpuPtr) });

            D3D12_DEPTH_STENCIL_VIEW_DESC msaaDsvDesc{};
            msaaDsvDesc.Format        = DXGI_FORMAT_D32_FLOAT;
            msaaDsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMS;
            d3d->CreateDepthStencilView(msaaDepTex->resource, &msaaDsvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(msaaDepthDsv_.cpuPtr) });
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC hdrSrvDesc{};
        hdrSrvDesc.Format = DXGI_FORMAT_R11G11B10_FLOAT;
        hdrSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        hdrSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        hdrSrvDesc.Texture2D.MipLevels = 1;
        d3d->CreateShaderResourceView(colorTex->resource, &hdrSrvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(colorSrv_.cpuPtr) });
        d3d->CreateShaderResourceView(giTex0->resource,   &hdrSrvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(giSrvs_[0].cpuPtr) });
        d3d->CreateShaderResourceView(giTex1->resource,   &hdrSrvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(giSrvs_[1].cpuPtr) });

        D3D12_SHADER_RESOURCE_VIEW_DESC ldrSrvDesc = hdrSrvDesc;
        ldrSrvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d3d->CreateShaderResourceView(finalTex->resource, &ldrSrvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(finalSrv_.cpuPtr) });
        d3d->CreateShaderResourceView(aaTex->resource,    &ldrSrvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(aaSrv_.cpuPtr) });

        D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
        dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        d3d->CreateDepthStencilView(depthTex->resource, &dsvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(depthDsv_.cpuPtr) });

        D3D12_SHADER_RESOURCE_VIEW_DESC depthSrvDesc = hdrSrvDesc;
        depthSrvDesc.Format = DXGI_FORMAT_R32_FLOAT;
        d3d->CreateShaderResourceView(depthTex->resource, &depthSrvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(depthSrv_.cpuPtr) });

        if (const auto* scCopyTex = gpu.GetTexture(sceneColorCopy_); scCopyTex && sceneColorCopySrv_.Valid()) {
            d3d->CreateShaderResourceView(scCopyTex->resource, &hdrSrvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(sceneColorCopySrv_.cpuPtr) });
        }
        if (const auto* sdCopyTex = gpu.GetTexture(sceneDepthCopy_); sdCopyTex && sceneDepthCopySrv_.Valid()) {
            d3d->CreateShaderResourceView(sdCopyTex->resource, &depthSrvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(sceneDepthCopySrv_.cpuPtr) });
        }

        return true;
    }

    bool CreateShadowTargets() {
        auto& gpu = RHI::GpuDevice::Get();
        auto* d3d = gpu.GetDevice();
        if (!d3d) return false;

        RHI::TextureDesc shadowDesc{};
        shadowDesc.width = kShadowMapSize;
        shadowDesc.height = kShadowMapSize;
        shadowDesc.format = RHI::TextureFormat::R32Typeless;
        shadowDesc.usage = RHI::TextureUsage::DepthStencil;
        shadowDesc.depthClearValue = 1.0f;
        staticShadowTarget_  = gpu.CreateTexture(shadowDesc);
        dynamicShadowTarget_ = gpu.CreateTexture(shadowDesc);

        if (!staticShadowTarget_.Valid() || !dynamicShadowTarget_.Valid()) {
            return false;
        }

        staticShadowDsv_  = gpu.AllocateDsv();
        staticShadowSrv_  = gpu.AllocateCbvSrvUav();
        dynamicShadowDsv_ = gpu.AllocateDsv();
        dynamicShadowSrv_ = gpu.AllocateCbvSrvUav();

        if (!staticShadowDsv_.Valid() || !staticShadowSrv_.Valid() ||
            !dynamicShadowDsv_.Valid() || !dynamicShadowSrv_.Valid()) {
            return false;
        }

        const auto* staticShadowTex  = gpu.GetTexture(staticShadowTarget_);
        const auto* dynamicShadowTex = gpu.GetTexture(dynamicShadowTarget_);

        frameGraph_.RegisterResource(staticShadowTex->resource,  D3D12_RESOURCE_STATE_DEPTH_WRITE);
        frameGraph_.RegisterResource(dynamicShadowTex->resource, D3D12_RESOURCE_STATE_DEPTH_WRITE);

        D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
        dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        d3d->CreateDepthStencilView(staticShadowTex->resource,  &dsvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(staticShadowDsv_.cpuPtr) });
        d3d->CreateDepthStencilView(dynamicShadowTex->resource, &dsvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(dynamicShadowDsv_.cpuPtr) });

        D3D12_SHADER_RESOURCE_VIEW_DESC depthSrvDesc{};
        depthSrvDesc.Format = DXGI_FORMAT_R32_FLOAT;
        depthSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        depthSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        depthSrvDesc.Texture2D.MipLevels = 1;
        d3d->CreateShaderResourceView(staticShadowTex->resource,  &depthSrvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(staticShadowSrv_.cpuPtr) });
        d3d->CreateShaderResourceView(dynamicShadowTex->resource, &depthSrvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(dynamicShadowSrv_.cpuPtr) });

        return true;
    }

    bool CreatePipelinesAndMeshes() {
        shaderHotReloader_.Initialize(0.35f);
        auto& compiler = RHI::ShaderCompiler::Get();
        auto compile = [&](const char* fallbackSrc, const char* filename, const char* entry, RHI::ShaderStage stage) {
            RHI::ShaderCompileDesc d{};
            d.sourceName = filename;
            d.entryPoint = entry;
            d.stage      = stage;
            return compiler.CompileFromFileOrFallback(filename, fallbackSrc, d);
        };

        const auto litVs      = compile(ViewportShaders::kLitShaderHLSL,         "LitPBR.hlsl",            "VSMain", RHI::ShaderStage::Vertex);
        const auto litPs      = compile(ViewportShaders::kLitShaderHLSL,         "LitPBR.hlsl",            "PSMain", RHI::ShaderStage::Pixel);
        const auto gridVs     = compile(ViewportShaders::kGridShaderHLSL,        "Grid.hlsl",              "VSMain", RHI::ShaderStage::Vertex);
        const auto gridPs     = compile(ViewportShaders::kGridShaderHLSL,        "Grid.hlsl",              "PSMain", RHI::ShaderStage::Pixel);
        const auto skyVs      = compile(ViewportShaders::kSkyboxShaderHLSL,      "Skybox.hlsl",            "VSMain", RHI::ShaderStage::Vertex);
        const auto skyPs      = compile(ViewportShaders::kSkyboxShaderHLSL,      "Skybox.hlsl",            "PSMain", RHI::ShaderStage::Pixel);
        const auto shadowVs   = compile(ViewportShaders::kShadowShaderHLSL,      "Shadow.hlsl",            "VSMain", RHI::ShaderStage::Vertex);
        const auto shadowPs   = compile(ViewportShaders::kShadowShaderHLSL,      "Shadow.hlsl",            "PSMain", RHI::ShaderStage::Pixel);
        const auto buildCs    = compile(ViewportShaders::kBuildClustersCS,       "BuildClusters.hlsl",     "CSMain", RHI::ShaderStage::Compute);
        const auto cullCs     = compile(ViewportShaders::kCullLightsCS,          "CullLights.hlsl",        "CSMain", RHI::ShaderStage::Compute);
        const auto giCascVs   = compile(ViewportShaders::kStrataGiCascadeHLSL,   "StrataGiCascade.hlsl",   "VSMain", RHI::ShaderStage::Vertex);
        const auto giCascPs   = compile(ViewportShaders::kStrataGiCascadeHLSL,   "StrataGiCascade.hlsl",   "PSMain", RHI::ShaderStage::Pixel);
        const auto giCompVs   = compile(ViewportShaders::kStrataGiCompositeHLSL, "StrataGiComposite.hlsl", "VSMain", RHI::ShaderStage::Vertex);
        const auto giCompPs   = compile(ViewportShaders::kStrataGiCompositeHLSL, "StrataGiComposite.hlsl", "PSMain", RHI::ShaderStage::Pixel);
        const auto aaVs       = compile(ViewportShaders::kPostProcessAAHLSL,     "PostAA.hlsl",            "VSMain", RHI::ShaderStage::Vertex);
        const auto aaPs       = compile(ViewportShaders::kPostProcessAAHLSL,     "PostAA.hlsl",            "PSMain", RHI::ShaderStage::Pixel);

        if (!litVs.Valid() || !litPs.Valid() || !gridVs.Valid() || !gridPs.Valid() ||
            !skyVs.Valid() || !skyPs.Valid() || !shadowVs.Valid() || !shadowPs.Valid() || !buildCs.Valid() || !cullCs.Valid() ||
            !giCascVs.Valid() || !giCascPs.Valid() || !giCompVs.Valid() || !giCompPs.Valid() ||
            !aaVs.Valid() || !aaPs.Valid()) {
            return false;
        }

        auto& gpu = RHI::GpuDevice::Get();

        RHI::PipelineDesc solidDesc{};
        solidDesc.vertexShaderBytecode = litVs.Data();
        solidDesc.vertexShaderSize     = litVs.Size();
        solidDesc.pixelShaderBytecode  = litPs.Data();
        solidDesc.pixelShaderSize      = litPs.Size();
        solidDesc.renderTargetFormat   = RHI::TextureFormat::R11G11B10F;
        solidDesc.depthFormat          = RHI::TextureFormat::D32F;
        solidDesc.depthEnable          = true;
        solidDesc.reversedZ            = true;
        solidPipeline_ = gpu.CreatePipeline(solidDesc);

        RHI::PipelineDesc transDesc = solidDesc;
        transDesc.blendMode  = RHI::BlendMode::PremultipliedAlpha;
        transDesc.depthWrite = false;
        transDesc.twoSided   = true;
        translucentPipeline_ = gpu.CreatePipeline(transDesc);

        RHI::PipelineDesc addDesc = transDesc;
        addDesc.blendMode = RHI::BlendMode::Additive;
        additivePipeline_ = gpu.CreatePipeline(addDesc);

        RHI::PipelineDesc wireDesc = solidDesc;
        wireDesc.wireframe = true;
        wireframePipeline_ = gpu.CreatePipeline(wireDesc);

        RHI::PipelineDesc lineDesc{};
        lineDesc.vertexShaderBytecode = gridVs.Data();
        lineDesc.vertexShaderSize     = gridVs.Size();
        lineDesc.pixelShaderBytecode  = gridPs.Data();
        lineDesc.pixelShaderSize      = gridPs.Size();
        lineDesc.renderTargetFormat   = RHI::TextureFormat::R11G11B10F;
        lineDesc.depthFormat          = RHI::TextureFormat::D32F;
        lineDesc.depthEnable          = true;
        lineDesc.reversedZ            = true;
        lineDesc.lineList             = true;
        linePipeline_ = gpu.CreatePipeline(lineDesc);

        RHI::PipelineDesc skyDesc{};
        skyDesc.vertexShaderBytecode = skyVs.Data();
        skyDesc.vertexShaderSize     = skyVs.Size();
        skyDesc.pixelShaderBytecode  = skyPs.Data();
        skyDesc.pixelShaderSize      = skyPs.Size();
        skyDesc.renderTargetFormat   = RHI::TextureFormat::R11G11B10F;
        skyDesc.depthEnable          = false;
        skyDesc.noInputLayout        = true;
        skyboxPipeline_ = gpu.CreatePipeline(skyDesc);

        RHI::PipelineDesc gizmoDesc = lineDesc;
        gizmoDesc.depthEnable = false;
        gizmoDesc.reversedZ   = false;
        gizmoPipeline_ = gpu.CreatePipeline(gizmoDesc);

        RHI::PipelineDesc shadowDesc{};
        shadowDesc.vertexShaderBytecode = shadowVs.Data();
        shadowDesc.vertexShaderSize     = shadowVs.Size();
        shadowDesc.pixelShaderBytecode  = shadowPs.Data();
        shadowDesc.pixelShaderSize      = shadowPs.Size();
        shadowDesc.depthFormat          = RHI::TextureFormat::D32F;
        shadowDesc.depthEnable          = true;
        shadowDesc.reversedZ            = false;
        shadowDesc.depthOnly            = true;
        shadowPipeline_ = gpu.CreatePipeline(shadowDesc);

        RHI::PipelineDesc giCascadeDesc{};
        giCascadeDesc.vertexShaderBytecode = giCascVs.Data();
        giCascadeDesc.vertexShaderSize     = giCascVs.Size();
        giCascadeDesc.pixelShaderBytecode  = giCascPs.Data();
        giCascadeDesc.pixelShaderSize      = giCascPs.Size();
        giCascadeDesc.renderTargetFormat   = RHI::TextureFormat::R11G11B10F;
        giCascadeDesc.depthEnable          = false;
        giCascadeDesc.noInputLayout        = true;
        giCascadePipeline_ = gpu.CreatePipeline(giCascadeDesc);

        RHI::PipelineDesc giCompDesc{};
        giCompDesc.vertexShaderBytecode = giCompVs.Data();
        giCompDesc.vertexShaderSize     = giCompVs.Size();
        giCompDesc.pixelShaderBytecode  = giCompPs.Data();
        giCompDesc.pixelShaderSize      = giCompPs.Size();
        giCompDesc.renderTargetFormat   = RHI::TextureFormat::RGBA8;
        giCompDesc.depthEnable          = false;
        giCompDesc.noInputLayout        = true;
        giCompositePipeline_ = gpu.CreatePipeline(giCompDesc);

        RHI::PipelineDesc aaDesc{};
        aaDesc.vertexShaderBytecode = aaVs.Data();
        aaDesc.vertexShaderSize     = aaVs.Size();
        aaDesc.pixelShaderBytecode  = aaPs.Data();
        aaDesc.pixelShaderSize      = aaPs.Size();
        aaDesc.renderTargetFormat   = RHI::TextureFormat::RGBA8;
        aaDesc.depthEnable          = false;
        aaDesc.noInputLayout        = true;
        aaPipeline_ = gpu.CreatePipeline(aaDesc);

        RHI::ComputePipelineDesc buildDesc{ buildCs.Data(), buildCs.Size() };
        buildClustersPipeline_ = gpu.CreateComputePipeline(buildDesc);

        RHI::ComputePipelineDesc cullDesc{ cullCs.Data(), cullCs.Size() };
        cullLightsPipeline_ = gpu.CreateComputePipeline(cullDesc);

        if (!solidPipeline_.Valid() || !wireframePipeline_.Valid() || !linePipeline_.Valid() ||
            !skyboxPipeline_.Valid() || !gizmoPipeline_.Valid() || !shadowPipeline_.Valid() ||
            !giCascadePipeline_.Valid() || !giCompositePipeline_.Valid() || !aaPipeline_.Valid() ||
            !buildClustersPipeline_.Valid() || !cullLightsPipeline_.Valid()) {
            return false;
        }

        RHI::BufferDesc cbDesc{};
        cbDesc.size = static_cast<u64>(kMaxDrawCalls) * kCbFrameCount * kCbStride;
        cbDesc.stride = kCbStride;
        cbDesc.usage = RHI::BufferUsage::Constant;
        cbDesc.cpuAccess = RHI::CpuAccess::Write;
        constantBuffer_ = gpu.CreateBuffer(cbDesc);
        if (!constantBuffer_.Valid()) return false;
        cbMappedPtr_ = static_cast<u8*>(gpu.MapBuffer(constantBuffer_));
        if (!cbMappedPtr_) return false;

        RHI::BufferDesc giCbDesc{ 256ull * kCbFrameCount, 256, RHI::BufferUsage::Constant, RHI::CpuAccess::Write };
        giCbBuffer_ = gpu.CreateBuffer(giCbDesc);
        giCbMappedPtr_ = static_cast<u8*>(gpu.MapBuffer(giCbBuffer_));

        RHI::BufferDesc clusterCbDesc{ 256ull * kCbFrameCount, 256, RHI::BufferUsage::Constant, RHI::CpuAccess::Write };
        clusterCbBuffer_ = gpu.CreateBuffer(clusterCbDesc);
        clusterCbMappedPtr_ = static_cast<u8*>(gpu.MapBuffer(clusterCbBuffer_));

        RHI::BufferDesc lightsBufDesc{ sizeof(GpuLight) * kMaxLights * kCbFrameCount, sizeof(GpuLight), RHI::BufferUsage::Storage, RHI::CpuAccess::Write };
        lightsBuffer_ = gpu.CreateBuffer(lightsBufDesc);
        lightsMappedPtr_ = static_cast<u8*>(gpu.MapBuffer(lightsBuffer_));

        RHI::BufferDesc bakedGiCbDesc{ 256ull * kCbFrameCount, 256, RHI::BufferUsage::Constant, RHI::CpuAccess::Write };
        bakedGiCbBuffer_ = gpu.CreateBuffer(bakedGiCbDesc);
        bakedGiCbMappedPtr_ = static_cast<u8*>(gpu.MapBuffer(bakedGiCbBuffer_));

        const BakedProbeGpu defaultProbe{};
        RHI::BufferDesc dummyProbeDesc{ sizeof(BakedProbeGpu), sizeof(BakedProbeGpu), RHI::BufferUsage::Storage, RHI::CpuAccess::None };
        dummyProbeBuffer_ = gpu.CreateBufferWithData(dummyProbeDesc, &defaultProbe, sizeof(BakedProbeGpu));

        RHI::BufferDesc aabbDesc{ sizeof(ClusterAABB) * kTotalClusters, sizeof(ClusterAABB), RHI::BufferUsage::Storage, RHI::CpuAccess::None };
        clusterAabbBuffer_ = gpu.CreateBuffer(aabbDesc);
        if (const auto* ab = gpu.GetBuffer(clusterAabbBuffer_)) {
            frameGraph_.RegisterResource(ab->resource, D3D12_RESOURCE_STATE_COMMON);
        }

        RHI::BufferDesc gridBufDesc{ sizeof(ClusterGridEntry) * kTotalClusters, sizeof(ClusterGridEntry), RHI::BufferUsage::Storage, RHI::CpuAccess::None };
        clusterGridBuffer_ = gpu.CreateBuffer(gridBufDesc);
        if (const auto* gb = gpu.GetBuffer(clusterGridBuffer_)) {
            frameGraph_.RegisterResource(gb->resource, D3D12_RESOURCE_STATE_COMMON);
        }

        RHI::BufferDesc indicesDesc{ sizeof(u32) * kMaxGlobalIndices, sizeof(u32), RHI::BufferUsage::Storage, RHI::CpuAccess::None };
        lightIndicesBuffer_ = gpu.CreateBuffer(indicesDesc);
        if (const auto* ib = gpu.GetBuffer(lightIndicesBuffer_)) {
            frameGraph_.RegisterResource(ib->resource, D3D12_RESOURCE_STATE_COMMON);
        }

        RHI::BufferDesc counterDesc{ 16, 4, RHI::BufferUsage::Storage, RHI::CpuAccess::None };
        globalCounterBuffer_ = gpu.CreateBuffer(counterDesc);
        if (const auto* cb = gpu.GetBuffer(globalCounterBuffer_)) {
            frameGraph_.RegisterResource(cb->resource, D3D12_RESOURCE_STATE_COMMON);
        }

        RHI::BufferDesc zeroDesc{ 16, 4, RHI::BufferUsage::Constant, RHI::CpuAccess::Write };
        counterZeroBuffer_ = gpu.CreateBuffer(zeroDesc);
        if (void* ptr = gpu.MapBuffer(counterZeroBuffer_)) {
            std::memset(ptr, 0, 16);
            gpu.UnmapBuffer(counterZeroBuffer_);
        }

        if (!giCbMappedPtr_ || !clusterCbMappedPtr_ || !lightsMappedPtr_ || !clusterAabbBuffer_.Valid() ||
            !clusterGridBuffer_.Valid() || !lightIndicesBuffer_.Valid() ||
            !globalCounterBuffer_.Valid() || !counterZeroBuffer_.Valid()) {
            return false;
        }

        const TexturedVertex vertices[] = {
            { { -0.5f, -0.5f,  0.5f }, {  0.0f,  0.0f,  1.0f }, { 0.0f, 1.0f } },
            { {  0.5f, -0.5f,  0.5f }, {  0.0f,  0.0f,  1.0f }, { 1.0f, 1.0f } },
            { {  0.5f,  0.5f,  0.5f }, {  0.0f,  0.0f,  1.0f }, { 1.0f, 0.0f } },
            { { -0.5f,  0.5f,  0.5f }, {  0.0f,  0.0f,  1.0f }, { 0.0f, 0.0f } },
            { {  0.5f, -0.5f, -0.5f }, {  0.0f,  0.0f, -1.0f }, { 0.0f, 1.0f } },
            { { -0.5f, -0.5f, -0.5f }, {  0.0f,  0.0f, -1.0f }, { 1.0f, 1.0f } },
            { { -0.5f,  0.5f, -0.5f }, {  0.0f,  0.0f, -1.0f }, { 1.0f, 0.0f } },
            { {  0.5f,  0.5f, -0.5f }, {  0.0f,  0.0f, -1.0f }, { 0.0f, 0.0f } },
            { { -0.5f, -0.5f, -0.5f }, { -1.0f,  0.0f,  0.0f }, { 0.0f, 1.0f } },
            { { -0.5f, -0.5f,  0.5f }, { -1.0f,  0.0f,  0.0f }, { 1.0f, 1.0f } },
            { { -0.5f,  0.5f,  0.5f }, { -1.0f,  0.0f,  0.0f }, { 1.0f, 0.0f } },
            { { -0.5f,  0.5f, -0.5f }, { -1.0f,  0.0f,  0.0f }, { 0.0f, 0.0f } },
            { {  0.5f, -0.5f,  0.5f }, {  1.0f,  0.0f,  0.0f }, { 0.0f, 1.0f } },
            { {  0.5f, -0.5f, -0.5f }, {  1.0f,  0.0f,  0.0f }, { 1.0f, 1.0f } },
            { {  0.5f,  0.5f, -0.5f }, {  1.0f,  0.0f,  0.0f }, { 1.0f, 0.0f } },
            { {  0.5f,  0.5f,  0.5f }, {  1.0f,  0.0f,  0.0f }, { 0.0f, 0.0f } },
            { { -0.5f,  0.5f,  0.5f }, {  0.0f,  1.0f,  0.0f }, { 0.0f, 1.0f } },
            { {  0.5f,  0.5f,  0.5f }, {  0.0f,  1.0f,  0.0f }, { 1.0f, 1.0f } },
            { {  0.5f,  0.5f, -0.5f }, {  0.0f,  1.0f,  0.0f }, { 1.0f, 0.0f } },
            { { -0.5f,  0.5f, -0.5f }, {  0.0f,  1.0f,  0.0f }, { 0.0f, 0.0f } },
            { { -0.5f, -0.5f, -0.5f }, {  0.0f, -1.0f,  0.0f }, { 0.0f, 1.0f } },
            { {  0.5f, -0.5f, -0.5f }, {  0.0f, -1.0f,  0.0f }, { 1.0f, 1.0f } },
            { {  0.5f, -0.5f,  0.5f }, {  0.0f, -1.0f,  0.0f }, { 1.0f, 0.0f } },
            { { -0.5f, -0.5f,  0.5f }, {  0.0f, -1.0f,  0.0f }, { 0.0f, 0.0f } },
        };

        const u32 indices[] = {
             0,  1,  2,   0,  2,  3,
             4,  5,  6,   4,  6,  7,
             8,  9, 10,   8, 10, 11,
            12, 13, 14,  12, 14, 15,
            16, 17, 18,  16, 18, 19,
            20, 21, 22,  20, 22, 23
        };
        cubeIndexCount_ = static_cast<u32>(sizeof(indices) / sizeof(u32));

        RHI::BufferDesc vbDesc{ sizeof(vertices), sizeof(TexturedVertex), RHI::BufferUsage::Vertex, RHI::CpuAccess::None };
        cubeVB_ = gpu.CreateBufferWithData(vbDesc, vertices, sizeof(vertices));

        RHI::BufferDesc ibDesc{ sizeof(indices), sizeof(u32), RHI::BufferUsage::Index, RHI::CpuAccess::None };
        cubeIB_ = gpu.CreateBufferWithData(ibDesc, indices, sizeof(indices));

        // Two-sided unit quad for HD-2D Sprites (x in [-0.5, 0.5], y in [0, 1], bottom-center origin)
        const TexturedVertex spriteVerts[] = {
            // Front (+Z)
            { { -0.5f, 0.0f, 0.0f }, {  0.0f, 0.0f,  1.0f }, { 0.0f, 1.0f } },
            { {  0.5f, 0.0f, 0.0f }, {  0.0f, 0.0f,  1.0f }, { 1.0f, 1.0f } },
            { {  0.5f, 1.0f, 0.0f }, {  0.0f, 0.0f,  1.0f }, { 1.0f, 0.0f } },
            { { -0.5f, 1.0f, 0.0f }, {  0.0f, 0.0f,  1.0f }, { 0.0f, 0.0f } },
            // Back (-Z)
            { {  0.5f, 0.0f, 0.0f }, {  0.0f, 0.0f, -1.0f }, { 1.0f, 1.0f } },
            { { -0.5f, 0.0f, 0.0f }, {  0.0f, 0.0f, -1.0f }, { 0.0f, 1.0f } },
            { { -0.5f, 1.0f, 0.0f }, {  0.0f, 0.0f, -1.0f }, { 0.0f, 0.0f } },
            { {  0.5f, 1.0f, 0.0f }, {  0.0f, 0.0f, -1.0f }, { 1.0f, 0.0f } },
        };
        const u32 spriteIndices[] = { 0, 1, 2,  0, 2, 3,  4, 5, 6,  4, 6, 7 };
        spriteQuadIndexCount_ = static_cast<u32>(sizeof(spriteIndices) / sizeof(u32));
        RHI::BufferDesc spVbDesc{ sizeof(spriteVerts), sizeof(TexturedVertex), RHI::BufferUsage::Vertex, RHI::CpuAccess::None };
        spriteQuadVB_ = gpu.CreateBufferWithData(spVbDesc, spriteVerts, sizeof(spriteVerts));
        RHI::BufferDesc spIbDesc{ sizeof(spriteIndices), sizeof(u32), RHI::BufferUsage::Index, RHI::CpuAccess::None };
        spriteQuadIB_ = gpu.CreateBufferWithData(spIbDesc, spriteIndices, sizeof(spriteIndices));

        std::vector<TexturedVertex> gridVerts;
        constexpr int halfExtent = 10;
        for (int i = -halfExtent; i <= halfExtent; ++i) {
            f32 f = static_cast<f32>(i);
            f32 c = (i == 0) ? 0.55f : 0.28f;
            gridVerts.push_back({ { f, 0.0f, static_cast<f32>(-halfExtent) }, { c, c, c }, { 0.0f, 0.0f } });
            gridVerts.push_back({ { f, 0.0f, static_cast<f32>( halfExtent) }, { c, c, c }, { 0.0f, 0.0f } });
            gridVerts.push_back({ { static_cast<f32>(-halfExtent), 0.0f, f }, { c, c, c }, { 0.0f, 0.0f } });
            gridVerts.push_back({ { static_cast<f32>( halfExtent), 0.0f, f }, { c, c, c }, { 0.0f, 0.0f } });
        }
        gridVertexCount_ = static_cast<u32>(gridVerts.size());

        RHI::BufferDesc gridDesc{
            static_cast<u64>(gridVerts.size() * sizeof(TexturedVertex)),
            sizeof(TexturedVertex),
            RHI::BufferUsage::Vertex,
            RHI::CpuAccess::None
        };
        gridVB_ = gpu.CreateBufferWithData(gridDesc, gridVerts.data(), gridDesc.size);

        const TexturedVertex gizmoVerts[] = {
            { { 0.0f, 0.0f, 0.0f }, { 0.95f, 0.20f, 0.20f }, { 0.0f, 0.0f } },
            { { 1.5f, 0.0f, 0.0f }, { 0.95f, 0.20f, 0.20f }, { 0.0f, 0.0f } },
        };
        gizmoVertexCount_ = 2;
        RHI::BufferDesc gizmoBufDesc{ sizeof(gizmoVerts), sizeof(TexturedVertex), RHI::BufferUsage::Vertex, RHI::CpuAccess::None };
        gizmoVB_ = gpu.CreateBufferWithData(gizmoBufDesc, gizmoVerts, sizeof(gizmoVerts));

        return cubeVB_.Valid() && cubeIB_.Valid() && gridVB_.Valid() && gizmoVB_.Valid();
    }

    std::chrono::steady_clock::time_point      startTime_{};
    std::chrono::steady_clock::time_point      lastRenderTime_{};
    RHI::FrameGraph                            frameGraph_;
    RHI::ShaderHotReloader                     shaderHotReloader_;
    Renderer::FoxSoftwareOcclusion             foxOcclusion_;
    Renderer::DecimaOcclusionPipeline          decimaOcclusion_;
    std::vector<Renderer::DecimaQueryInstance> decimaInstances_;
    std::vector<Renderer::DecimaStaticTile>    decimaTiles_;
    Mat4                                       decimaFrozenViewProj_ = Mat4::Identity();
    bool                                       decimaHasValidHiZ_    = false;

    u32  width_             = 1280;
    u32  height_            = 720;
    u32  renderWidth_       = 1280;
    u32  renderHeight_      = 720;
    u32  activeMsaaSamples_ = 1u;
    u32  activeMsaaQuality_ = 0u;
    f32  lastClusterAspect_     = 0.0f;
    f32  lastClusterTanHalfFov_ = 0.0f;
    f32  lastClusterZNear_      = 0.0f;
    f32  lastClusterZFar_       = 0.0f;
    bool initialized_           = false;
    bool hasFinalFrame_         = false;
    bool usedAaTarget_          = false;
    bool giHistoryDirty_        = true;

    RHI::Handle colorTarget_;
    RHI::Handle depthTarget_;
    RHI::Handle sceneColorCopy_;
    RHI::Handle sceneDepthCopy_;
    RHI::DescriptorHandle sceneColorCopySrv_;
    RHI::DescriptorHandle sceneDepthCopySrv_;
    bool sceneCopyInitialized_ = false;
    RHI::DescriptorHandle colorRtv_;
    RHI::DescriptorHandle colorSrv_;
    RHI::DescriptorHandle depthDsv_;
    RHI::DescriptorHandle depthSrv_;

    RHI::Handle msaaColorTarget_;
    RHI::Handle msaaDepthTarget_;
    RHI::DescriptorHandle msaaColorRtv_;
    RHI::DescriptorHandle msaaDepthDsv_;

    RHI::Handle giTargets_[2];
    RHI::DescriptorHandle giRtvs_[2];
    RHI::DescriptorHandle giSrvs_[2];
    RHI::Handle finalTarget_;
    RHI::DescriptorHandle finalRtv_;
    RHI::DescriptorHandle finalSrv_;
    RHI::Handle aaTarget_;
    RHI::DescriptorHandle aaRtv_;
    RHI::DescriptorHandle aaSrv_;
    RHI::Handle giCascadePipeline_;
    RHI::Handle giCompositePipeline_;
    RHI::Handle aaPipeline_;
    RHI::Handle giCbBuffer_;
    u8*         giCbMappedPtr_ = nullptr;
    u32         giFrameCounter_ = 0;

    RHI::Handle staticShadowTarget_;
    RHI::DescriptorHandle staticShadowDsv_;
    RHI::DescriptorHandle staticShadowSrv_;
    RHI::Handle dynamicShadowTarget_;
    RHI::DescriptorHandle dynamicShadowDsv_;
    RHI::DescriptorHandle dynamicShadowSrv_;

    u32  lastStaticEntityCount_ = 0;
    u32  lastShadowLightCount_ = 0;
    Mat4 lastShadowViewProjs_[kMaxShadowLights]{};

    RHI::Handle buildClustersPipeline_;
    RHI::Handle cullLightsPipeline_;
    RHI::Handle clusterAabbBuffer_;
    RHI::Handle clusterGridBuffer_;
    RHI::Handle lightIndicesBuffer_;
    RHI::Handle globalCounterBuffer_;
    RHI::Handle counterZeroBuffer_;
    RHI::Handle clusterCbBuffer_;
    u8*         clusterCbMappedPtr_ = nullptr;
    RHI::Handle lightsBuffer_;
    u8*         lightsMappedPtr_ = nullptr;
    RHI::Handle bakedGiCbBuffer_;
    u8*         bakedGiCbMappedPtr_ = nullptr;
    RHI::Handle dummyProbeBuffer_;
    bool        clustersBuilt_ = false;

    RHI::Handle solidPipeline_;
    RHI::Handle translucentPipeline_;
    RHI::Handle additivePipeline_;
    RHI::Handle wireframePipeline_;
    RHI::Handle linePipeline_;
    RHI::Handle skyboxPipeline_;
    RHI::Handle solidPipelineMsaa_;
    RHI::Handle translucentPipelineMsaa_;
    RHI::Handle additivePipelineMsaa_;
    RHI::Handle wireframePipelineMsaa_;
    RHI::Handle linePipelineMsaa_;
    RHI::Handle skyboxPipelineMsaa_;
    RHI::Handle gizmoPipeline_;
    RHI::Handle shadowPipeline_;

    RHI::Handle constantBuffer_;
    u8*         cbMappedPtr_ = nullptr;
    u32         cbFrameIndex_ = 0;

    RHI::Handle cubeVB_;
    RHI::Handle cubeIB_;
    u32         cubeIndexCount_ = 0;
    RHI::Handle spriteQuadVB_;
    RHI::Handle spriteQuadIB_;
    u32         spriteQuadIndexCount_ = 0;
    RHI::Handle gridVB_;
    u32         gridVertexCount_ = 0;

public:
    const Mat4& GetLastRenderedViewProj() const noexcept { return lastRenderedViewProj_; }
    bool HasLastRenderedViewProj() const noexcept { return hasLastRenderedViewProj_; }

    // GPU Pixel-Exact Entity-ID Picking (DX12 R32_UINT + Reversed-Z D32_FLOAT, 1x1 readback).
    // Uses the exact same Reversed-Z gMVP, renderWidth_ x renderHeight_, and GPU vertex buffers as Render().
    entt::entity PickEntityGpu(
        entt::registry* registry,
        const Mat4& viewProj,
        f32 uvX,
        f32 uvY,
        const std::function<bool(entt::entity)>& filterFn = {}) noexcept
    {
        if (!initialized_ || !registry || renderWidth_ == 0 || renderHeight_ == 0) return entt::null;
        if (uvX < 0.0f || uvX > 1.0f || uvY < 0.0f || uvY > 1.0f) return entt::null;

        const Mat4 activeViewProj = hasLastRenderedViewProj_ ? lastRenderedViewProj_ : viewProj;

        auto& gpu = RHI::GpuDevice::Get();
        auto* d3d = gpu.GetDevice();
        auto* queue = gpu.GetCommandQueue();
        if (!d3d || !queue) return entt::null;

        if (!EnsureGpuPickingResources(d3d, renderWidth_, renderHeight_)) return entt::null;

        const u32 px = std::min(renderWidth_ - 1u, static_cast<u32>(uvX * static_cast<f32>(renderWidth_)));
        const u32 py = std::min(renderHeight_ - 1u, static_cast<u32>(uvY * static_cast<f32>(renderHeight_)));

        gpu.WaitForGPU();
        pickCmdAlloc_->Reset();
        pickCmdList_->Reset(pickCmdAlloc_, pickPso_);

        auto barrier = [](ID3D12Resource* res, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
            D3D12_RESOURCE_BARRIER b{};
            b.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource   = res;
            b.Transition.StateBefore = before;
            b.Transition.StateAfter  = after;
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            return b;
        };

        auto toRt = barrier(pickRt_, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        pickCmdList_->ResourceBarrier(1, &toRt);

        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = pickRtvHeap_->GetCPUDescriptorHandleForHeapStart();
        const D3D12_CPU_DESCRIPTOR_HANDLE dsv = pickDsvHeap_->GetCPUDescriptorHandleForHeapStart();

        const float clearZero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        pickCmdList_->ClearRenderTargetView(rtv, clearZero, 0, nullptr);
        pickCmdList_->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr); // Reversed-Z

        pickCmdList_->OMSetRenderTargets(1, &rtv, FALSE, &dsv);

        const D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<f32>(renderWidth_), static_cast<f32>(renderHeight_), 0.0f, 1.0f };
        const D3D12_RECT sc{
            static_cast<LONG>(px > 0 ? px - 1 : 0),
            static_cast<LONG>(py > 0 ? py - 1 : 0),
            static_cast<LONG>(std::min(renderWidth_, px + 2)),
            static_cast<LONG>(std::min(renderHeight_, py + 2))
        };
        pickCmdList_->RSSetViewports(1, &vp);
        pickCmdList_->RSSetScissorRects(1, &sc);
        pickCmdList_->SetGraphicsRootSignature(pickRootSig_);
        pickCmdList_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        const RHI::Buffer* defaultVB = gpu.GetBuffer(cubeVB_);
        const RHI::Buffer* defaultIB = gpu.GetBuffer(cubeIB_);

        for (auto [entity, tr] : registry->view<TransformComponent>().each()) {
            if (filterFn && !filterFn(entity)) continue;
            if (!registry->all_of<MeshComponent>(entity)) continue;
            const auto& mc = registry->get<MeshComponent>(entity);
            if (!mc.visible) continue;

            const RHI::Buffer* vb = defaultVB;
            const RHI::Buffer* ib = defaultIB;
            u32 idxCount = cubeIndexCount_;
            if (mc.mesh.Valid() && mc.indexBuffer.Valid() && mc.indexCount > 0) {
                const auto* customVB = gpu.GetBuffer(mc.mesh);
                const auto* customIB = gpu.GetBuffer(mc.indexBuffer);
                if (customVB && customIB) {
                    vb = customVB;
                    ib = customIB;
                    idxCount = mc.indexCount;
                }
            }
            if (!vb || !ib || !vb->resource || !ib->resource || idxCount == 0) continue;

            const Mat4 world = registry->all_of<ClothComponent>(entity) ? Mat4::Identity() : ComputeEntityWorldMatrix(*registry, entity);
            const Mat4 mvp   = activeViewProj * world;

            struct PickRootConsts {
                f32 mvp[16];
                u32 entityIdPlusOne;
            } rc{};
            std::memcpy(rc.mvp, mvp.m, sizeof(rc.mvp));
            rc.entityIdPlusOne = static_cast<u32>(entt::to_integral(entity)) + 1u;

            pickCmdList_->SetGraphicsRoot32BitConstants(0, 17, &rc, 0);

            D3D12_VERTEX_BUFFER_VIEW vbv{ vb->resource->GetGPUVirtualAddress(), static_cast<UINT>(vb->size), vb->stride };
            D3D12_INDEX_BUFFER_VIEW  ibv{ ib->resource->GetGPUVirtualAddress(), static_cast<UINT>(ib->size), DXGI_FORMAT_R32_UINT };
            pickCmdList_->IASetVertexBuffers(0, 1, &vbv);
            pickCmdList_->IASetIndexBuffer(&ibv);
            pickCmdList_->DrawIndexedInstanced(idxCount, 1, 0, 0, 0);
        }

        auto toCopy = barrier(pickRt_, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        pickCmdList_->ResourceBarrier(1, &toCopy);

        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource        = pickRt_;
        srcLoc.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        srcLoc.SubresourceIndex = 0;

        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource                          = pickReadbackBuf_;
        dstLoc.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dstLoc.PlacedFootprint.Offset             = 0;
        dstLoc.PlacedFootprint.Footprint.Format   = DXGI_FORMAT_R32_UINT;
        dstLoc.PlacedFootprint.Footprint.Width    = 1;
        dstLoc.PlacedFootprint.Footprint.Height   = 1;
        dstLoc.PlacedFootprint.Footprint.Depth    = 1;
        dstLoc.PlacedFootprint.Footprint.RowPitch = 256;

        D3D12_BOX srcBox{ px, py, 0, px + 1, py + 1, 1 };
        pickCmdList_->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, &srcBox);

        pickCmdList_->Close();
        ID3D12CommandList* lists[] = { pickCmdList_ };
        queue->ExecuteCommandLists(1, lists);
        gpu.WaitForGPU();

        u32 pickedIdPlusOne = 0;
        void* mapped = nullptr;
        D3D12_RANGE readRange{ 0, sizeof(u32) };
        if (SUCCEEDED(pickReadbackBuf_->Map(0, &readRange, &mapped)) && mapped) {
            pickedIdPlusOne = *reinterpret_cast<const u32*>(mapped);
            D3D12_RANGE emptyRange{ 0, 0 };
            pickReadbackBuf_->Unmap(0, &emptyRange);
        }

        if (pickedIdPlusOne == 0u) return entt::null;
        const entt::entity hit = static_cast<entt::entity>(pickedIdPlusOne - 1u);
        return registry->valid(hit) ? hit : entt::null;
    }

private:
    bool EnsureGpuPickingResources(ID3D12Device* d3d, u32 w, u32 h) noexcept {
        if (!pickRootSig_) {
            D3D12_ROOT_PARAMETER rp{};
            rp.ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            rp.Constants.ShaderRegister = 0;
            rp.Constants.RegisterSpace  = 0;
            rp.Constants.Num32BitValues = 17; // float4x4 (16) + uint entityIdPlusOne (1)
            rp.ShaderVisibility         = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsd{};
            rsd.NumParameters = 1;
            rsd.pParameters   = &rp;
            rsd.Flags         = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            ID3DBlob* sigBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob))) {
                if (errBlob) errBlob->Release();
                return false;
            }
            const HRESULT hr = d3d->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&pickRootSig_));
            sigBlob->Release();
            if (errBlob) errBlob->Release();
            if (FAILED(hr) || !pickRootSig_) return false;
        }

        if (!pickPso_) {
            static const char* kPickHlsl = R"(
cbuffer PickCB : register(b0) {
    float4x4 gMVP;
    uint     gEntityIdPlusOne;
};
float4 VSMain(float3 pos : POSITION) : SV_POSITION {
    return mul(gMVP, float4(pos, 1.0f));
}
uint PSMain() : SV_TARGET {
    return gEntityIdPlusOne;
}
)";
            ID3DBlob* vsBlob = nullptr;
            ID3DBlob* psBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            if (FAILED(D3DCompile(kPickHlsl, std::strlen(kPickHlsl), "GpuPick.hlsl", nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vsBlob, &errBlob))) {
                if (errBlob) errBlob->Release();
                return false;
            }
            if (errBlob) { errBlob->Release(); errBlob = nullptr; }
            if (FAILED(D3DCompile(kPickHlsl, std::strlen(kPickHlsl), "GpuPick.hlsl", nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &psBlob, &errBlob))) {
                vsBlob->Release();
                if (errBlob) errBlob->Release();
                return false;
            }
            if (errBlob) { errBlob->Release(); errBlob = nullptr; }

            D3D12_INPUT_ELEMENT_DESC inputElem{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
            pso.pRootSignature        = pickRootSig_;
            pso.VS                    = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
            pso.PS                    = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
            pso.InputLayout           = { &inputElem, 1 };
            pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pso.NumRenderTargets      = 1;
            pso.RTVFormats[0]         = DXGI_FORMAT_R32_UINT;
            pso.DSVFormat             = DXGI_FORMAT_D32_FLOAT;
            pso.SampleMask            = UINT_MAX;
            pso.SampleDesc.Count      = 1;
            pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; // Match two-sided & single-sided meshes
            pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            pso.DepthStencilState.DepthEnable    = TRUE;
            pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_GREATER_EQUAL; // Reversed-Z

            const HRESULT hr = d3d->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&pickPso_));
            vsBlob->Release();
            psBlob->Release();
            if (FAILED(hr) || !pickPso_) return false;
        }

        if (!pickCmdAlloc_) {
            if (FAILED(d3d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&pickCmdAlloc_)))) return false;
            if (FAILED(d3d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, pickCmdAlloc_, nullptr, IID_PPV_ARGS(&pickCmdList_)))) return false;
            pickCmdList_->Close();
        }

        if (!pickRtvHeap_) {
            D3D12_DESCRIPTOR_HEAP_DESC hd{};
            hd.NumDescriptors = 1;
            hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            if (FAILED(d3d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&pickRtvHeap_)))) return false;
        }
        if (!pickDsvHeap_) {
            D3D12_DESCRIPTOR_HEAP_DESC hd{};
            hd.NumDescriptors = 1;
            hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            if (FAILED(d3d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&pickDsvHeap_)))) return false;
        }

        if (!pickReadbackBuf_) {
            D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC rd{};
            rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            rd.Width     = 256;
            rd.Height    = 1;
            rd.DepthOrArraySize = 1;
            rd.MipLevels = 1;
            rd.SampleDesc.Count = 1;
            rd.Layout    = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if (FAILED(d3d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&pickReadbackBuf_)))) {
                return false;
            }
        }

        if (!pickRt_ || pickRtW_ != w || pickRtH_ != h) {
            if (pickRt_)    { pickRt_->Release();    pickRt_    = nullptr; }
            if (pickDepth_) { pickDepth_->Release(); pickDepth_ = nullptr; }

            D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC rtDesc{};
            rtDesc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            rtDesc.Width            = w;
            rtDesc.Height           = h;
            rtDesc.DepthOrArraySize = 1;
            rtDesc.MipLevels        = 1;
            rtDesc.Format           = DXGI_FORMAT_R32_UINT;
            rtDesc.SampleDesc.Count = 1;
            rtDesc.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_CLEAR_VALUE rtClear{};
            rtClear.Format = DXGI_FORMAT_R32_UINT;
            if (FAILED(d3d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rtDesc, D3D12_RESOURCE_STATE_COPY_SOURCE, &rtClear, IID_PPV_ARGS(&pickRt_)))) {
                return false;
            }
            d3d->CreateRenderTargetView(pickRt_, nullptr, pickRtvHeap_->GetCPUDescriptorHandleForHeapStart());

            D3D12_RESOURCE_DESC dsDesc = rtDesc;
            dsDesc.Format = DXGI_FORMAT_D32_FLOAT;
            dsDesc.Flags  = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
            D3D12_CLEAR_VALUE dsClear{};
            dsClear.Format = DXGI_FORMAT_D32_FLOAT;
            dsClear.DepthStencil.Depth = 0.0f;
            if (FAILED(d3d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &dsDesc, D3D12_RESOURCE_STATE_DEPTH_WRITE, &dsClear, IID_PPV_ARGS(&pickDepth_)))) {
                return false;
            }
            d3d->CreateDepthStencilView(pickDepth_, nullptr, pickDsvHeap_->GetCPUDescriptorHandleForHeapStart());

            pickRtW_ = w;
            pickRtH_ = h;
        }
        return true;
    }

    void ReleaseGpuPickingResources() noexcept {
        if (pickRt_)          { pickRt_->Release();          pickRt_          = nullptr; }
        if (pickDepth_)       { pickDepth_->Release();       pickDepth_       = nullptr; }
        if (pickReadbackBuf_) { pickReadbackBuf_->Release(); pickReadbackBuf_ = nullptr; }
        if (pickRtvHeap_)     { pickRtvHeap_->Release();     pickRtvHeap_     = nullptr; }
        if (pickDsvHeap_)     { pickDsvHeap_->Release();     pickDsvHeap_     = nullptr; }
        if (pickCmdList_)     { pickCmdList_->Release();     pickCmdList_     = nullptr; }
        if (pickCmdAlloc_)    { pickCmdAlloc_->Release();    pickCmdAlloc_    = nullptr; }
        if (pickPso_)         { pickPso_->Release();         pickPso_         = nullptr; }
        if (pickRootSig_)     { pickRootSig_->Release();     pickRootSig_     = nullptr; }
        pickRtW_ = 0;
        pickRtH_ = 0;
    }

    ID3D12RootSignature*        pickRootSig_     = nullptr;
    ID3D12PipelineState*        pickPso_         = nullptr;
    ID3D12CommandAllocator*     pickCmdAlloc_    = nullptr;
    ID3D12GraphicsCommandList*  pickCmdList_     = nullptr;
    ID3D12DescriptorHeap*       pickRtvHeap_     = nullptr;
    ID3D12DescriptorHeap*       pickDsvHeap_     = nullptr;
    ID3D12Resource*             pickRt_          = nullptr;
    ID3D12Resource*             pickDepth_       = nullptr;
    ID3D12Resource*             pickReadbackBuf_ = nullptr;
    u32                         pickRtW_         = 0;
    u32                         pickRtH_         = 0;
    Mat4                        lastRenderedViewProj_    = Mat4::Identity();
    bool                        hasLastRenderedViewProj_ = false;

    RHI::Handle gizmoVB_;
    u32         gizmoVertexCount_ = 0;
};

} // namespace StrataEngine::Renderer
