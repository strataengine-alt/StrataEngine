#pragma once

#include "Core/Types.hpp"

namespace StrataEngine::Renderer {

struct OpenWorldAtmosphereSettings {
    // Physical Sky (Hillaire 2020-inspired analytic Rayleigh + Mie dome, 0% RT)
    bool physicalSkyEnabled  = true;
    f32  sunDiskIntensity    = 6.5f;
    f32  starfieldIntensity  = 0.85f;
    f32  sunAzimuthDeg       = 35.0f;

    // Auto Day/Night cycle (0 = manual Time-of-Day slider)
    bool autoCycleDayNight   = false;
    f32  dayCycleHoursPerSec = 0.35f;

    // Exponential Height Fog + Mie Solar In-Scattering (Open-World aerial perspective)
    bool fogEnabled          = true;
    f32  fogDensity          = 0.0085f;
    f32  fogHeightFalloff    = 0.09f;
    f32  fogStartDistance    = 8.0f;
    f32  fogMieAnisotropy    = 0.76f;
    f32  fogInScatterStrength = 0.85f;
};

inline OpenWorldAtmosphereSettings& GetGlobalAtmosphereSettings() noexcept {
    static OpenWorldAtmosphereSettings s_settings{};
    return s_settings;
}

} // namespace StrataEngine::Renderer
