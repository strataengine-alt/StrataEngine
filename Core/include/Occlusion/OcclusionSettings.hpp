#pragma once

#include "Core/Types.hpp"

namespace StrataEngine::Renderer {

enum class OcclusionMode : u8 {
    Disabled         = 0, // Solo Frustum Culling
    FoxSoftwareCPU   = 1, // PVS + Rasterizador Software SIMD (256x144 en CPU)
    DecimaTwoPassHiZ = 2, // GPU-Driven Two-Pass Hi-Z (Reversed-Z) + StaticTiles
    HybridAuto       = 3  // Fox (PVS/macro) -> Decima (Hi-Z + Meshlets en GPU)
};

enum class AmbientOcclusionMode : u8 {
    Off              = 0,
    FoxFastSSAO      = 1, // SSAO ligero de bajo costo (perfil rendimiento / iGPU)
    DecimaMultiScale = 2  // Multi-Scale GTAO + Bent Normals + Capsule AO
};

struct OcclusionSettings {
    OcclusionMode        visibilityMode       = OcclusionMode::FoxSoftwareCPU;
    AmbientOcclusionMode aoMode               = AmbientOcclusionMode::DecimaMultiScale;

    // Parámetros de Ambient Occlusion (Screen-Space sobre Depth Buffer)
    f32  aoRadiusPx  = 18.0f;  // Radio de muestreo en píxeles (4 - 48 px)
    f32  aoIntensity = 1.35f;  // Intensidad de oscurecimiento en esquinas/contacto
    f32  aoBias      = 0.025f; // Sesgo de profundidad para evitar auto-oclusión en planos
    bool debugAoOnly = false;  // Muestra únicamente el buffer AO en escala de grises

    // Configuración Fox Engine (Software Occlusion CPU)
    u32  foxSoftwareWidth   = 256;
    u32  foxSoftwareHeight  = 144;
    u32  foxMaxOccluders    = 32;
    f32  foxMinOccluderSize = 1.25f;

    // Configuración Decima Engine (GPU Two-Pass Hi-Z)
    bool decimaEnablePass2    = true; // Rescate anti-popping en el mismo frame
    bool decimaUseStaticTiles = true;

    // Diagnóstico visual
    bool freezeOcclusion     = false; // Congela la cámara de oclusión para inspeccionar descartes
    bool debugVisualizeDepth = false;
    bool debugShowStats      = true;
};

struct OcclusionStats {
    u32 totalTested         = 0;
    u32 frustumCulled       = 0;
    u32 foxOcclusionCulled  = 0;
    u32 decimaPass1Culled   = 0;
    u32 decimaPass2Rescued  = 0;
    u32 activeOccluders     = 0;
    f32 cpuTimeMs           = 0.0f;
    f32 gpuTimeMs           = 0.0f;

    void Reset() noexcept {
        totalTested        = 0;
        frustumCulled      = 0;
        foxOcclusionCulled = 0;
        decimaPass1Culled  = 0;
        decimaPass2Rescued = 0;
        activeOccluders    = 0;
        cpuTimeMs          = 0.0f;
        gpuTimeMs          = 0.0f;
    }
};

inline OcclusionSettings& GetGlobalOcclusionSettings() noexcept {
    static OcclusionSettings s_settings;
    return s_settings;
}

inline OcclusionStats& GetGlobalOcclusionStats() noexcept {
    static OcclusionStats s_stats;
    return s_stats;
}

} // namespace StrataEngine::Renderer
