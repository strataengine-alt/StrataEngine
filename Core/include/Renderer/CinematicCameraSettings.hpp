#pragma once

#include "Core/Types.hpp"
#include <algorithm>
#include <cmath>

namespace StrataEngine::Renderer {

enum class SensorPreset : u32 {
    FullFrame35mm = 0, // 36.0 x 24.0 mm
    Super35       = 1, // 24.89 x 18.66 mm
    Micro43       = 2, // 17.30 x 13.00 mm
    IMAX70mm      = 3, // 70.41 x 52.63 mm
    Custom        = 4
};

enum class AspectGuide : u32 {
    None        = 0,
    Ratio16_9   = 1, // 1.777:1
    Ratio2_39_1 = 2, // 2.39:1 Cinemascope
    Ratio1_85_1 = 3, // 1.85:1 Theatrical Flat
    Ratio4_3    = 4  // 1.333:1 Academy / IMAX
};

enum class DoFMethod : u32 {
    VogelDisk      = 0, // Circular físico (Vogel Disk + IGN)
    PolygonalBokeh = 1, // Diafragma poligonal (5-8 aspas)
    FastGaussian   = 2  // Gaussiano rápido (Performance)
};

struct CinematicCameraSettings {
    // 1. Sensor y Lente (Óptica)
    bool         enabled           = true;
    SensorPreset sensorPreset      = SensorPreset::FullFrame35mm;
    f32          sensorWidthMm     = 36.0f;
    f32          sensorHeightMm    = 24.0f;
    f32          focalLengthMm     = 35.0f;  // 14 mm - 200 mm
    f32          nearClip          = 0.1f;
    f32          farClip           = 500.0f;
    f32          anamorphicSqueeze = 1.0f;   // 1.0 (esférico) a 2.0 (anamórfico)

    // 2. Triángulo de Exposición Física (EV100)
    bool usePhysicalExposure    = false;
    f32  apertureFStop          = 2.8f;    // f/1.4 - f/16
    f32  shutterSpeedInv        = 48.0f;   // 1 / 48 s (regla 180° a 24 fps)
    f32  shutterAngleDeg        = 180.0f;  // 90° - 360°
    f32  iso                    = 400.0f;  // 100 - 6400
    f32  exposureCompensationEV = 0.0f;    // -5.0 a +5.0 EV
    bool autoExposure           = false;

    // 3. Enfoque y Depth of Field (Bokeh Blur)
    bool      enableDoF           = false;
    DoFMethod dofMethod           = DoFMethod::VogelDisk;
    bool      depthAwareDoF       = true;   // Evita sangrado de objetos en foco sobre el fondo
    bool      autoFocusSelected   = true;
    f32       focusDistance       = 6.5f;   // metros
    f32       maxCoCRadiusPx      = 10.0f;  // 0 - 24 px
    u32       bokehBlades         = 6;      // 5-8 aspas para PolygonalBokeh
    f32       bokehHighlightBoost = 0.35f;
    bool      focusPeaking        = false;  // Resalta el plano en foco

    // 4. Movimiento (Camera Motion Blur)
    bool enableMotionBlur    = false;
    f32  motionBlurIntensity = 0.50f;  // 0.0 - 1.0
    f32  maxVelocityClamp    = 0.04f;  // Límite UV para giros bruscos

    // 5. Película y Guías de Encuadre
    f32         filmGrainIntensity = 0.06f; // 0.0 - 0.5
    bool        linkGrainToISO     = true;
    AspectGuide aspectGuide        = AspectGuide::None;
    bool        ruleOfThirds       = false;

    void ApplySensorPreset(SensorPreset preset) noexcept {
        sensorPreset = preset;
        switch (preset) {
            case SensorPreset::FullFrame35mm:
                sensorWidthMm = 36.0f; sensorHeightMm = 24.0f; break;
            case SensorPreset::Super35:
                sensorWidthMm = 24.89f; sensorHeightMm = 18.66f; break;
            case SensorPreset::Micro43:
                sensorWidthMm = 17.30f; sensorHeightMm = 13.00f; break;
            case SensorPreset::IMAX70mm:
                sensorWidthMm = 70.41f; sensorHeightMm = 52.63f; break;
            case SensorPreset::Custom:
            default:
                break;
        }
    }

    // FOV vertical derivado físicamente del lente y el sensor
    f32 GetVerticalFovDeg() const noexcept {
        if (!enabled) return 60.0f;
        f32 f = std::max(focalLengthMm, 5.0f);
        f32 h = std::max(sensorHeightMm, 4.0f);
        f32 rad = 2.0f * std::atan(h / (2.0f * f));
        return Clamp(RadToDeg(rad), 8.0f, 125.0f);
    }

    // EV100 físico: log2(N^2 / t) - log2(ISO / 100)
    f32 ComputeEV100() const noexcept {
        f32 N = std::max(apertureFStop, 0.7f);
        f32 t = 1.0f / std::max(shutterSpeedInv, 1.0f);
        f32 S = std::max(iso, 25.0f);
        return std::log2((N * N) / t) - std::log2(S / 100.0f) - exposureCompensationEV;
    }

    // Convierte EV100 a un multiplicador de exposición calibrado para el Viewport (referencia EV100 = 6.5 -> 1.0x)
    // Multiplica por postExposure para que el slider "Exposure" de Tone Mapping & Exposure siempre funcione en vivo.
    f32 ComputePhysicalExposure(f32 postExposure) const noexcept {
        if (!enabled || !usePhysicalExposure) return postExposure;
        constexpr f32 kReferenceEV = 6.5f;
        f32 evDelta = kReferenceEV - ComputeEV100();
        f32 physExp = Clamp(std::pow(2.0f, evDelta * 0.65f), 0.10f, 6.0f);
        return Clamp(physExp * std::max(postExposure, 0.01f), 0.02f, 12.0f);
    }

    // Factor físico del Circle of Confusion (en metros) para el shader DoF
    f32 ComputeCoCScale() const noexcept {
        f32 fMeters = std::max(focalLengthMm, 8.0f) * 0.001f;
        f32 N       = std::max(apertureFStop, 1.0f);
        f32 dFocus  = std::max(focusDistance, fMeters + 0.15f);
        f32 sensorH = std::max(sensorHeightMm, 4.0f) * 0.001f;
        return (fMeters * fMeters) / (N * (dFocus - fMeters) * sensorH);
    }

    // Grano de película modulado por el ISO si está enlazado
    f32 ComputeEffectiveFilmGrain() const noexcept {
        if (!enabled) return 0.0f;
        if (!linkGrainToISO) return filmGrainIntensity;
        f32 isoFactor = Clamp(std::sqrt(std::max(iso, 100.0f) / 400.0f), 0.35f, 3.0f);
        return Clamp(filmGrainIntensity * isoFactor, 0.0f, 0.65f);
    }

    f32 GetTargetAspectRatio() const noexcept {
        switch (aspectGuide) {
            case AspectGuide::Ratio16_9:   return 16.0f / 9.0f;
            case AspectGuide::Ratio2_39_1: return 2.39f;
            case AspectGuide::Ratio1_85_1: return 1.85f;
            case AspectGuide::Ratio4_3:    return 4.0f / 3.0f;
            default:                       return 0.0f;
        }
    }

    // Presets Cinematográficos
    void ApplyCinema35mmPreset() noexcept {
        enabled = true;
        ApplySensorPreset(SensorPreset::Super35);
        focalLengthMm          = 35.0f;
        anamorphicSqueeze      = 1.0f;
        usePhysicalExposure    = true;
        apertureFStop          = 2.8f;
        shutterSpeedInv        = 48.0f;
        shutterAngleDeg        = 180.0f;
        iso                    = 400.0f;
        exposureCompensationEV = 0.0f;
        enableDoF              = true;
        dofMethod              = DoFMethod::VogelDisk;
        depthAwareDoF          = true;
        maxCoCRadiusPx         = 9.0f;
        bokehHighlightBoost    = 0.35f;
        enableMotionBlur       = true;
        motionBlurIntensity    = 0.50f;
        filmGrainIntensity     = 0.05f;
        aspectGuide            = AspectGuide::Ratio1_85_1;
    }

    void ApplyPortraitF14Preset() noexcept {
        enabled = true;
        ApplySensorPreset(SensorPreset::FullFrame35mm);
        focalLengthMm          = 85.0f;
        anamorphicSqueeze      = 1.0f;
        usePhysicalExposure    = true;
        apertureFStop          = 1.4f;
        shutterSpeedInv        = 125.0f;
        shutterAngleDeg        = 180.0f;
        iso                    = 200.0f;
        exposureCompensationEV = 0.0f;
        enableDoF              = true;
        dofMethod              = DoFMethod::PolygonalBokeh;
        depthAwareDoF          = true;
        bokehBlades            = 7;
        maxCoCRadiusPx         = 16.0f;
        bokehHighlightBoost    = 0.60f;
        enableMotionBlur       = false;
        filmGrainIntensity     = 0.03f;
        aspectGuide            = AspectGuide::Ratio16_9;
    }

    void ApplyAnamorphic239Preset() noexcept {
        enabled = true;
        ApplySensorPreset(SensorPreset::Super35);
        focalLengthMm          = 50.0f;
        anamorphicSqueeze      = 1.8f;
        usePhysicalExposure    = true;
        apertureFStop          = 2.0f;
        shutterSpeedInv        = 48.0f;
        shutterAngleDeg        = 180.0f;
        iso                    = 800.0f;
        exposureCompensationEV = 0.0f;
        enableDoF              = true;
        dofMethod              = DoFMethod::PolygonalBokeh;
        depthAwareDoF          = true;
        bokehBlades            = 6;
        maxCoCRadiusPx         = 14.0f;
        bokehHighlightBoost    = 0.75f;
        enableMotionBlur       = true;
        motionBlurIntensity    = 0.55f;
        filmGrainIntensity     = 0.08f;
        aspectGuide            = AspectGuide::Ratio2_39_1;
    }

    void ApplyAction1000Preset() noexcept {
        enabled = true;
        ApplySensorPreset(SensorPreset::FullFrame35mm);
        focalLengthMm          = 24.0f;
        anamorphicSqueeze      = 1.0f;
        usePhysicalExposure    = true;
        apertureFStop          = 5.6f;
        shutterSpeedInv        = 1000.0f;
        shutterAngleDeg        = 90.0f;
        iso                    = 1600.0f;
        exposureCompensationEV = 0.5f;
        enableDoF              = false;
        dofMethod              = DoFMethod::FastGaussian;
        enableMotionBlur       = true;
        motionBlurIntensity    = 0.25f;
        filmGrainIntensity     = 0.07f;
        aspectGuide            = AspectGuide::Ratio16_9;
    }
};

inline CinematicCameraSettings& GetGlobalCineCameraSettings() noexcept {
    static CinematicCameraSettings s_cineCam;
    return s_cineCam;
}

} // namespace StrataEngine::Renderer
