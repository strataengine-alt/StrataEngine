#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace StrataEngine::Core {

enum class PlatformTarget : u8 {
    Windows_DX12 = 0,
    Web_WebGPU,
    MetaQuest_OpenXR_Vulkan,
    Android_Vulkan,
    iOS_Metal,
    Count
};

struct PlatformProfile {
    PlatformTarget target            = PlatformTarget::Windows_DX12;
    const char*    name              = "Windows (DirectX 12)";
    const char*    graphicsApi       = "DirectX 12";
    const char*    shaderTarget      = "DXIL (SM 6.5)";
    const char*    textureFormat     = "BC7 / KTX2";
    const char*    audioBackend      = "XAudio2 / miniaudio";
    u32            targetFps         = 60;
    u32            maxDrawCalls      = 2000;
    u32            maxTriangles      = 3000000;
    bool           supportsBakedGI   = true;
    bool           requiresOpenXR    = false;
};

inline PlatformProfile GetPlatformProfile(PlatformTarget t) noexcept {
    switch (t) {
        case PlatformTarget::Windows_DX12:
            return { t, "Windows (DirectX 12)", "DirectX 12", "DXIL (SM 6.5)", "BC7 / KTX2", "XAudio2", 60, 2500, 5000000, true, false };
        case PlatformTarget::Web_WebGPU:
            return { t, "Web Browser (WebGPU)", "WebGPU", "WGSL", "BC7 / ETC2 (KTX2)", "Web Audio API", 60, 350, 450000, true, false };
        case PlatformTarget::MetaQuest_OpenXR_Vulkan:
            return { t, "Meta Quest (OpenXR + Vulkan)", "Vulkan 1.3 + OpenXR", "SPIR-V", "ASTC 4x4 / KTX2", "miniaudio / Oboe", 90, 180, 350000, true, true };
        case PlatformTarget::Android_Vulkan:
            return { t, "Android (Vulkan)", "Vulkan 1.2+", "SPIR-V", "ASTC 6x6 / KTX2", "miniaudio / AAudio", 60, 250, 500000, true, false };
        case PlatformTarget::iOS_Metal:
            return { t, "iOS (Metal)", "Metal 3", "MSL", "ASTC 4x4 / KTX2", "miniaudio / CoreAudio", 60, 300, 600000, true, false };
        default:
            return GetPlatformProfile(PlatformTarget::Windows_DX12);
    }
}

inline PlatformTarget ParsePlatformTarget(const std::string& s) noexcept {
    if (s == "web" || s == "webgpu" || s == "Web_WebGPU") return PlatformTarget::Web_WebGPU;
    if (s == "quest" || s == "metaquest" || s == "vr" || s == "MetaQuest_OpenXR_Vulkan") return PlatformTarget::MetaQuest_OpenXR_Vulkan;
    if (s == "android" || s == "Android_Vulkan") return PlatformTarget::Android_Vulkan;
    if (s == "ios" || s == "metal" || s == "iOS_Metal") return PlatformTarget::iOS_Metal;
    return PlatformTarget::Windows_DX12;
}

struct PlatformAuditReport {
    PlatformProfile          profile;
    u32                      entityCount       = 0;
    u32                      estimatedDraws    = 0;
    u32                      estimatedTris     = 0;
    u32                      uncompressedTex   = 0;
    u32                      dynamicLights     = 0;
    bool                     ready             = true;
    std::vector<std::string> warnings;

    nlohmann::json ToJson() const {
        return {
            { "target", profile.name },
            { "graphicsApi", profile.graphicsApi },
            { "shaderTarget", profile.shaderTarget },
            { "recommendedTextureFormat", profile.textureFormat },
            { "audioBackend", profile.audioBackend },
            { "targetFps", profile.targetFps },
            { "requiresOpenXR", profile.requiresOpenXR },
            { "entityCount", entityCount },
            { "estimatedDraws", estimatedDraws },
            { "budgetMaxDraws", profile.maxDrawCalls },
            { "estimatedTriangles", estimatedTris },
            { "budgetMaxTriangles", profile.maxTriangles },
            { "uncompressedTextureRefs", uncompressedTex },
            { "dynamicLights", dynamicLights },
            { "ready", ready },
            { "warnings", warnings }
        };
    }
};

// Audits the active ECS scene against a target platform's GPU/draw-call/texture budget before export.
inline PlatformAuditReport AuditSceneForPlatform(entt::registry* reg, PlatformTarget target) {
    PlatformAuditReport rep{};
    rep.profile = GetPlatformProfile(target);
    if (!reg) {
        rep.ready = false;
        rep.warnings.push_back("Scene registry is null.");
        return rep;
    }

    for (auto [e, tr] : reg->view<TransformComponent>().each()) {
        ++rep.entityCount;
        if (const auto* mc = reg->try_get<MeshComponent>(e)) {
            if (mc->visible) {
                ++rep.estimatedDraws;
                rep.estimatedTris += (mc->indexCount > 0) ? (mc->indexCount / 3u) : 12u;
            }
        } else if (reg->all_of<Sprite2DComponent>(e)) {
            ++rep.estimatedDraws;
            rep.estimatedTris += 2u;
        } else if (reg->all_of<MaterialComponent>(e) && !reg->all_of<LightComponent>(e) && !reg->all_of<CameraComponent>(e)) {
            ++rep.estimatedDraws;
            rep.estimatedTris += 12u;
        }

        if (const auto* mat = reg->try_get<MaterialComponent>(e)) {
            auto checkTex = [&](const std::string& p) {
                if (!p.empty() && p.find(".ktx2") == std::string::npos) ++rep.uncompressedTex;
            };
            checkTex(mat->albedoMapPath);
            checkTex(mat->normalMapPath);
            checkTex(mat->metallicRoughnessMapPath);
        }
        if (reg->all_of<LightComponent>(e)) ++rep.dynamicLights;
    }

    if (rep.estimatedDraws > rep.profile.maxDrawCalls) {
        rep.ready = false;
        rep.warnings.push_back("Estimated draw calls (" + std::to_string(rep.estimatedDraws) +
                               ") exceed target budget (" + std::to_string(rep.profile.maxDrawCalls) +
                               "). Enable instancing or merge static meshes.");
    }
    if (rep.estimatedTris > rep.profile.maxTriangles) {
        rep.ready = false;
        rep.warnings.push_back("Estimated triangles (" + std::to_string(rep.estimatedTris) +
                               ") exceed target budget (" + std::to_string(rep.profile.maxTriangles) +
                               "). Generate LODs via meshoptimizer.");
    }
    if (target != PlatformTarget::Windows_DX12 && rep.uncompressedTex > 0) {
        rep.warnings.push_back("Found " + std::to_string(rep.uncompressedTex) +
                               " uncompressed PNG/JPG texture refs. Convert to " + rep.profile.textureFormat +
                               " for optimal mobile/VR/Web VRAM.");
    }
    if (target == PlatformTarget::MetaQuest_OpenXR_Vulkan && rep.dynamicLights > 4) {
        rep.warnings.push_back("Meta Quest recommends <= 4 dynamic lights; bake indirect lighting with StrataBake GI for locked 90/120 Hz.");
    }
    return rep;
}

} // namespace StrataEngine::Core
