#pragma once

#include "Core/Types.hpp"
#include <nlohmann/json.hpp>
#include <fstream>
#include <string>
#include <vector>

namespace StrataEngine::Core {

struct StrataPluginInfo {
    std::string id;
    std::string displayName;
    std::string category;
    std::string license;
    std::string description;
    bool        isNative     = false; // True = Core built-in module; False = Optional toggleable plugin
    bool        compiledIn   = false; // True = Linked/available in this binary
    bool        enabled      = true;  // Active for the current project
};

class PluginManager {
public:
    static PluginManager& Get() noexcept {
        static PluginManager instance;
        return instance;
    }

    const std::vector<StrataPluginInfo>& GetPlugins() const noexcept { return plugins_; }
    std::vector<StrataPluginInfo>&       GetPluginsMutable() noexcept { return plugins_; }

    bool IsEnabled(const std::string& id) const noexcept {
        for (const auto& p : plugins_) {
            if (p.id == id) return p.enabled;
        }
        return false;
    }

    bool SetEnabled(const std::string& id, bool enabled) noexcept {
        for (auto& p : plugins_) {
            if (p.id == id) {
                if (p.isNative) return false; // Core native modules stay active
                p.enabled = enabled;
                return true;
            }
        }
        return false;
    }

    nlohmann::json ToJson() const {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& p : plugins_) {
            arr.push_back({
                { "id", p.id },
                { "displayName", p.displayName },
                { "category", p.category },
                { "license", p.license },
                { "description", p.description },
                { "isNative", p.isNative },
                { "compiledIn", p.compiledIn },
                { "enabled", p.enabled }
            });
        }
        return arr;
    }

    bool SaveProjectPluginState(const std::string& configPath) const {
        nlohmann::json j;
        j["enabledPlugins"] = nlohmann::json::array();
        for (const auto& p : plugins_) {
            if (!p.isNative && p.enabled) {
                j["enabledPlugins"].push_back(p.id);
            }
        }
        std::ofstream f(configPath);
        if (!f.is_open()) return false;
        f << j.dump(2);
        return true;
    }

    bool LoadProjectPluginState(const std::string& configPath) {
        std::ifstream f(configPath);
        if (!f.is_open()) return false;
        try {
            nlohmann::json j;
            f >> j;
            if (j.contains("enabledPlugins") && j["enabledPlugins"].is_array()) {
                for (auto& p : plugins_) {
                    if (!p.isNative) p.enabled = false;
                }
                for (const auto& idVal : j["enabledPlugins"]) {
                    if (idVal.is_string()) SetEnabled(idVal.get<std::string>(), true);
                }
            }
            return true;
        } catch (...) {
            return false;
        }
    }

private:
    PluginManager() {
#if defined(STRATA_HAS_MESHOPTIMIZER) && STRATA_HAS_MESHOPTIMIZER
        constexpr bool hasMeshOpt = true;
#else
        constexpr bool hasMeshOpt = false;
#endif
#if defined(STRATA_HAS_OZZ) && STRATA_HAS_OZZ
        constexpr bool hasOzz = true;
#else
        constexpr bool hasOzz = false;
#endif
#if defined(STRATA_HAS_BASISU) && STRATA_HAS_BASISU
        constexpr bool hasBasisu = true;
#else
        constexpr bool hasBasisu = false;
#endif
#if defined(STRATA_HAS_SLANG) && STRATA_HAS_SLANG
        constexpr bool hasSlang = true;
#else
        constexpr bool hasSlang = false;
#endif
#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
        constexpr bool hasEffekseer = true;
#else
        constexpr bool hasEffekseer = false;
#endif
#if defined(STRATA_HAS_MINIAUDIO) && STRATA_HAS_MINIAUDIO
        constexpr bool hasMiniaudio = true;
#else
        constexpr bool hasMiniaudio = false;
#endif
#if defined(STRATA_PLUGIN_TINYBVH) && STRATA_PLUGIN_TINYBVH
        constexpr bool hasTinyBvh = true;
#else
        constexpr bool hasTinyBvh = false;
#endif
#if defined(STRATA_PLUGIN_OPENXR) && STRATA_PLUGIN_OPENXR
        constexpr bool hasOpenXR = true;
#else
        constexpr bool hasOpenXR = false;
#endif
#if defined(STRATA_PLUGIN_RECAST) && STRATA_PLUGIN_RECAST
        constexpr bool hasRecast = true;
#else
        constexpr bool hasRecast = false;
#endif
#if defined(STRATA_PLUGIN_STEAM_AUDIO) && STRATA_PLUGIN_STEAM_AUDIO
        constexpr bool hasSteamAudio = true;
#else
        constexpr bool hasSteamAudio = false;
#endif

        // 7 Native Core Modules + Piccolo Asset Meta / World Partition
        plugins_ = {
            { "meshoptimizer", "meshoptimizer (Mesh Cache & LODs)", "Core / Geometry", "MIT",
              "GPU vertex cache, overdraw, vertex fetch optimization and automatic LOD generation on import.", true, hasMeshOpt, true },
            { "vrm_1_0", "VRM 1.0 Humanoid & SpringBone", "Core / Animation", "MIT",
              "Native .vrm / VRMC_vrm humanoid bone role extraction and SpringBone rigging.", true, true, true },
            { "ozz_animation", "ozz-animation (SIMD Skeletal Core)", "Core / Animation", "MIT",
              "Data-oriented SIMD skeletal pose sampling, blending, and skinning palette pipeline.", true, hasOzz, true },
            { "basis_universal", "Basis Universal (KTX2 Compression)", "Core / Textures", "Apache-2.0",
              "Supercompressed .ktx2 GPU texture transcoding to BC7 (DX12), ASTC (Quest/Mobile), ETC2 (WebGPU).", true, hasBasisu, true },
            { "slang_compiler", "Slang Shader Compiler", "Core / Shaders", "Apache-2.0",
              "Unified cross-API shader compilation to DXIL, SPIR-V, WGSL, and MSL.", true, hasSlang, true },
            { "effekseer", "Effekseer VFX Runtime", "Core / VFX", "MIT",
              "Production 3D/HD-2D particle and ribbon VFX runtime integrated with StrataFX.", true, hasEffekseer, true },
            { "miniaudio", "miniaudio Spatial Audio", "Core / Audio", "MIT-0",
              "Cross-platform 3D spatial audio backend for Windows, Quest, Android, iOS, and Web.", true, hasMiniaudio, true },
            { "piccolo_meta_wp", "Asset Meta (.smeta.json) & World Partition", "Core / Pipeline", "MIT",
              "Stable 64-bit GUID asset metadata and cell-based open-world streaming.", true, true, true },
            { "strata_auto_rigger", "Strata Auto-Rigger (Mixamo-Style GVB)", "Core / Animation", "MIT",
              "Interactive landmark-based 22-bone StrataHumanoid auto-rigging with Geodesic Voxel Binding & Laplacian weight smoothing.", true, true, true },

            // 5 Optional Toggleable Plugins
            { "motion_matching", "Motion Matching", "Plugin / Animation", "MIT",
              "Trajectory-driven animation database search paired with Inertialization.", false, true, false },
            { "tinybvh", "tinybvh (CWBVH Accelerator)", "Plugin / GI", "MIT",
              "High-speed SAH-binned 8-wide CWBVH builder and dynamic refit for software RT GI.", false, hasTinyBvh, false },
            { "openxr_sdk", "OpenXR SDK (Meta Quest / VR)", "Plugin / XR", "Apache-2.0",
              "Stereo VR rendering and 6DoF tracking for Meta Quest and PCVR headsets.", false, hasOpenXR, false },
            { "recast_detour", "Recast & Detour (3D NavMesh)", "Plugin / AI", "Zlib",
              "Multi-level 3D NavMesh generation and Detour Crowd avoidance over complex geometry.", false, hasRecast, false },
            { "steam_audio", "Steam Audio (Acoustic Occlusion)", "Plugin / Audio", "Apache-2.0",
              "Geometry-based sound occlusion, reflections, and spatial HRTF reverb.", false, hasSteamAudio, false }
        };
    }

    std::vector<StrataPluginInfo> plugins_;
};

} // namespace StrataEngine::Core
