#pragma once

#include "Core/PluginSystem.hpp"
#include "Core/Types.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

#if defined(STRATA_PLUGIN_STEAM_AUDIO) && STRATA_PLUGIN_STEAM_AUDIO
#include <phonon.h>
#endif

namespace StrataEngine::Audio {

class SteamAudioEngine {
public:
    static SteamAudioEngine& Get() noexcept {
        static SteamAudioEngine instance;
        return instance;
    }

    static constexpr bool IsCompiledIn() noexcept {
#if defined(STRATA_PLUGIN_STEAM_AUDIO) && STRATA_PLUGIN_STEAM_AUDIO
        return true;
#else
        return false;
#endif
    }

    static bool IsPluginActive() noexcept {
        return IsCompiledIn() && Core::PluginManager::Get().IsEnabled("steam_audio");
    }

    bool IsInitialized() const noexcept { return initialized_; }

    bool Initialize(i32 sampleRate = 48000, i32 frameSize = 1024) noexcept {
        if (initialized_) return true;
        if (!IsPluginActive()) return false;

#if defined(STRATA_PLUGIN_STEAM_AUDIO) && STRATA_PLUGIN_STEAM_AUDIO
        IPLContextSettings ctxSettings{};
        ctxSettings.version = STEAMAUDIO_VERSION;
        if (iplContextCreate(&ctxSettings, &context_) != IPL_STATUS_SUCCESS || !context_) {
            return false;
        }

        audioSettings_.samplingRate = sampleRate;
        audioSettings_.frameSize    = frameSize;

        IPLHRTFSettings hrtfSettings{};
        hrtfSettings.type = IPL_HRTFTYPE_DEFAULT;
        if (iplHRTFCreate(context_, &audioSettings_, &hrtfSettings, &hrtf_) != IPL_STATUS_SUCCESS) {
            Shutdown();
            return false;
        }

        IPLSceneSettings sceneSettings{};
        sceneSettings.type = IPL_SCENETYPE_DEFAULT;
        if (iplSceneCreate(context_, &sceneSettings, &scene_) != IPL_STATUS_SUCCESS) {
            Shutdown();
            return false;
        }

        IPLSimulationSettings simSettings{};
        simSettings.flags            = static_cast<IPLSimulationFlags>(IPL_SIMULATIONFLAGS_DIRECT | IPL_SIMULATIONFLAGS_REFLECTIONS);
        simSettings.sceneType        = IPL_SCENETYPE_DEFAULT;
        simSettings.reflectionType   = IPL_REFLECTIONEFFECTTYPE_CONVOLUTION;
        simSettings.maxNumOcclusionSamples = 16;
        simSettings.maxNumRays       = 1024;
        simSettings.numDiffuseSamples = 32;
        simSettings.maxDuration      = 1.0f;
        simSettings.maxOrder         = 1;
        simSettings.maxNumSources    = 32;
        simSettings.numThreads       = 2;
        simSettings.samplingRate     = sampleRate;
        simSettings.frameSize        = frameSize;

        if (iplSimulatorCreate(context_, &simSettings, &simulator_) != IPL_STATUS_SUCCESS) {
            Shutdown();
            return false;
        }
        iplSimulatorSetScene(simulator_, scene_);
        iplSimulatorCommit(simulator_);

        initialized_ = true;
        return true;
#else
        (void)sampleRate; (void)frameSize;
        return false;
#endif
    }

    void Shutdown() noexcept {
#if defined(STRATA_PLUGIN_STEAM_AUDIO) && STRATA_PLUGIN_STEAM_AUDIO
        for (auto* mesh : staticMeshes_) {
            if (mesh) iplStaticMeshRelease(&mesh);
        }
        staticMeshes_.clear();
        if (simulator_) { iplSimulatorRelease(&simulator_); simulator_ = nullptr; }
        if (scene_)     { iplSceneRelease(&scene_);         scene_     = nullptr; }
        if (hrtf_)      { iplHRTFRelease(&hrtf_);           hrtf_      = nullptr; }
        if (context_)   { iplContextRelease(&context_);     context_   = nullptr; }
#endif
        initialized_ = false;
    }

    bool AddAcousticGeometry(const std::vector<Vec3>& vertices, const std::vector<i32>& indices) noexcept {
        if (!initialized_ || !IsPluginActive() || vertices.empty() || indices.size() < 3) return false;
#if defined(STRATA_PLUGIN_STEAM_AUDIO) && STRATA_PLUGIN_STEAM_AUDIO
        std::vector<IPLVector3> iplVerts(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            iplVerts[i] = IPLVector3{ vertices[i].x, vertices[i].y, vertices[i].z };
        }
        const size_t ntris = indices.size() / 3u;
        std::vector<IPLTriangle> iplTris(ntris);
        std::vector<IPLint32> matIndices(ntris, 0);
        for (size_t t = 0; t < ntris; ++t) {
            iplTris[t].indices[0] = indices[t * 3u + 0u];
            iplTris[t].indices[1] = indices[t * 3u + 1u];
            iplTris[t].indices[2] = indices[t * 3u + 2u];
        }
        IPLMaterial defaultMat{};
        defaultMat.absorption[0] = 0.15f; defaultMat.absorption[1] = 0.25f; defaultMat.absorption[2] = 0.35f;
        defaultMat.scattering = 0.5f;
        defaultMat.transmission[0] = 0.1f; defaultMat.transmission[1] = 0.05f; defaultMat.transmission[2] = 0.02f;

        IPLStaticMeshSettings meshSettings{};
        meshSettings.numVertices     = static_cast<IPLint32>(iplVerts.size());
        meshSettings.numTriangles    = static_cast<IPLint32>(iplTris.size());
        meshSettings.numMaterials    = 1;
        meshSettings.vertices        = iplVerts.data();
        meshSettings.triangles       = iplTris.data();
        meshSettings.materialIndices = matIndices.data();
        meshSettings.materials       = &defaultMat;

        IPLStaticMesh mesh = nullptr;
        if (iplStaticMeshCreate(scene_, &meshSettings, &mesh) != IPL_STATUS_SUCCESS || !mesh) {
            return false;
        }
        iplStaticMeshAdd(mesh, scene_);
        staticMeshes_.push_back(mesh);
        return true;
#else
        return false;
#endif
    }

    void CommitScene() noexcept {
#if defined(STRATA_PLUGIN_STEAM_AUDIO) && STRATA_PLUGIN_STEAM_AUDIO
        if (!initialized_ || !scene_ || !simulator_) return;
        iplSceneCommit(scene_);
        iplSimulatorSetScene(simulator_, scene_);
        iplSimulatorCommit(simulator_);
#endif
    }

private:
    SteamAudioEngine() = default;
    ~SteamAudioEngine() { Shutdown(); }

    bool initialized_ = false;
#if defined(STRATA_PLUGIN_STEAM_AUDIO) && STRATA_PLUGIN_STEAM_AUDIO
    IPLAudioSettings           audioSettings_{};
    IPLContext                 context_   = nullptr;
    IPLHRTF                    hrtf_      = nullptr;
    IPLScene                   scene_     = nullptr;
    IPLSimulator               simulator_ = nullptr;
    std::vector<IPLStaticMesh> staticMeshes_;
#endif
};

} // namespace StrataEngine::Audio
