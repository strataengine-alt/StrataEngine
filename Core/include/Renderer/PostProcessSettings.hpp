#pragma once

#include "Core/Types.hpp"

namespace StrataEngine::Renderer {

enum class ToneMapper : u8 {
    None       = 0,
    ACESFilmic = 1,
    AgXDefault = 2,
    AgXPunchy  = 3
};

enum class AntiAliasingMode : u8 {
    None      = 0,
    FXAA      = 1,
    MLAA      = 2,
    SMAA      = 3,
    SSAA      = 4,
    MSAA      = 5,
    CSAA_EQAA = 6
};

inline const char* AntiAliasingModeName(AntiAliasingMode mode) noexcept {
    switch (mode) {
        case AntiAliasingMode::None:      return "Off";
        case AntiAliasingMode::FXAA:      return "FXAA (Post)";
        case AntiAliasingMode::MLAA:      return "MLAA (Post)";
        case AntiAliasingMode::SMAA:      return "SMAA (Post)";
        case AntiAliasingMode::SSAA:      return "SSAA (Supersample)";
        case AntiAliasingMode::MSAA:      return "MSAA (Multisample)";
        case AntiAliasingMode::CSAA_EQAA: return "CSAA / EQAA (Coverage)";
        default:                          return "Off";
    }
}

struct PostProcessSettings {
    bool       enabled             = true;
    bool       enableACES          = true; // Sincronizado con toneMapper para compatibilidad
    ToneMapper toneMapper          = ToneMapper::AgXDefault;
    f32        exposure            = 1.15f;
    f32        bloomThreshold      = 1.05f; // Umbral HDR (> 1.0) gracias a R11G11B10F
    f32        bloomIntensity      = 0.32f;
    f32        bloomRadius         = 2.2f;
    f32        vignette            = 0.22f;
    f32        saturation          = 1.06f;
    f32        contrast            = 1.03f;
    f32        temperature         = 0.0f;
    f32        chromaticAberration = 0.0015f;
    f32        gamma               = 1.0f;

    // Anti-Aliasing (Espacial + Post-procesado)
    AntiAliasingMode aaMode            = AntiAliasingMode::SMAA;
    f32              aaEdgeThreshold   = 0.0833f; // Umbral de contraste de borde (FXAA/MLAA/SMAA)
    f32              aaSubpixelQuality = 0.75f;   // Suavizado subpixel (FXAA/SMAA)
    f32              aaSharpness       = 0.20f;   // Nitidez adaptativa post-AA (SMAA)
    f32              ssaaScale         = 1.5f;    // Factor de supersampling (1.25x - 2.0x)
    u32              msaaSamples       = 4u;      // Muestras MSAA/CSAA (2, 4, 8)

    // Control de Samples (Vogel Disk + IGN)
    u32  bloomSamples        = 16;
    u32  giRaySamples        = 8;
    u32  shadowPcfSamples    = 9;
    u32  dofSamples          = 16;
    u32  motionBlurSamples   = 8;

    void ApplyPerformanceQuality() noexcept {
        bloomSamples      = 8;
        bloomRadius       = 1.8f;
        giRaySamples      = 4;
        shadowPcfSamples  = 4;
        dofSamples        = 8;
        motionBlurSamples = 4;
        aaMode            = AntiAliasingMode::FXAA;
    }

    void ApplyRealtimeQuality() noexcept {
        bloomSamples      = 16;
        bloomRadius       = 2.2f;
        giRaySamples      = 8;
        shadowPcfSamples  = 9;
        dofSamples        = 16;
        motionBlurSamples = 8;
        aaMode            = AntiAliasingMode::SMAA;
    }

    void ApplyUltraQuality() noexcept {
        bloomSamples      = 48;
        bloomRadius       = 3.2f;
        giRaySamples      = 24;
        shadowPcfSamples  = 25;
        dofSamples        = 48;
        motionBlurSamples = 16;
        aaMode            = AntiAliasingMode::SMAA;
        aaSharpness       = 0.25f;
    }

    void ApplyAgXCinematicPreset() noexcept {
        enabled             = true;
        toneMapper          = ToneMapper::AgXPunchy;
        enableACES          = true;
        exposure            = 1.20f;
        bloomThreshold      = 1.05f;
        bloomIntensity      = 0.30f;
        bloomRadius         = 2.4f;
        vignette            = 0.20f;
        saturation          = 1.04f;
        contrast            = 1.02f;
        temperature         = 0.03f;
        chromaticAberration = 0.0012f;
        gamma               = 1.0f;
    }

    void ApplyCinematicPreset() noexcept {
        enabled             = true;
        toneMapper          = ToneMapper::ACESFilmic;
        enableACES          = true;
        exposure            = 1.15f;
        bloomThreshold      = 0.95f;
        bloomIntensity      = 0.35f;
        bloomRadius         = 2.2f;
        vignette            = 0.22f;
        saturation          = 1.08f;
        contrast            = 1.04f;
        temperature         = 0.04f;
        chromaticAberration = 0.0015f;
        gamma               = 1.0f;
    }

    void ApplyNeutralPreset() noexcept {
        enabled             = true;
        toneMapper          = ToneMapper::None;
        enableACES          = false;
        exposure            = 1.0f;
        bloomThreshold      = 1.5f;
        bloomIntensity      = 0.0f;
        bloomRadius         = 1.5f;
        vignette            = 0.0f;
        saturation          = 1.0f;
        contrast            = 1.0f;
        temperature         = 0.0f;
        chromaticAberration = 0.0f;
        gamma               = 1.0f;
    }

    void ApplyWarmSunsetPreset() noexcept {
        enabled             = true;
        toneMapper          = ToneMapper::AgXPunchy;
        enableACES          = true;
        exposure            = 1.25f;
        bloomThreshold      = 0.90f;
        bloomIntensity      = 0.45f;
        bloomRadius         = 2.8f;
        vignette            = 0.30f;
        saturation          = 1.15f;
        contrast            = 1.06f;
        temperature         = 0.32f;
        chromaticAberration = 0.002f;
        gamma               = 1.0f;
    }

    void ApplyNoirPreset() noexcept {
        enabled             = true;
        toneMapper          = ToneMapper::ACESFilmic;
        enableACES          = true;
        exposure            = 1.05f;
        bloomThreshold      = 0.95f;
        bloomIntensity      = 0.25f;
        bloomRadius         = 2.0f;
        vignette            = 0.45f;
        saturation          = 0.12f;
        contrast            = 1.28f;
        temperature         = -0.15f;
        chromaticAberration = 0.0025f;
        gamma               = 1.0f;
    }
};

inline PostProcessSettings& GetGlobalPostProcessSettings() noexcept {
    static PostProcessSettings s_settings;
    return s_settings;
}

} // namespace StrataEngine::Renderer
