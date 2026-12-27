#pragma once

#include "Assets/Pipeline/AssetPipelineIR.hpp"

#include <algorithm>
#include <cmath>

namespace StrataEngine::Assets::Pipeline {

// Convert legacy .mtl Phong shininess (Ns in [0..1000+]) to PBR perceptual roughness [0.04..1.0]
inline float PhongShininessToRoughness(float shininess) noexcept {
    const float clamped = std::max(shininess, 0.0f);
    return std::clamp(std::sqrt(2.0f / (clamped + 2.0f)), 0.04f, 1.0f);
}

// Convert Specular-Glossiness to Metallic-Roughness (per Khronos KHR_materials_pbrSpecularGlossiness)
inline void SpecGlossToMetalRough(const float diffuse[3],
                                  const float specular[3],
                                  float glossiness,
                                  float out_base_color[3],
                                  float& out_metallic,
                                  float& out_roughness) noexcept {
    constexpr float dielectric_spec = 0.04f;
    auto perceived_brightness = [](const float c[3]) noexcept {
        return std::sqrt(0.299f * c[0] * c[0] + 0.587f * c[1] * c[1] + 0.114f * c[2] * c[2]);
    };

    const float spec_max = std::max({specular[0], specular[1], specular[2]});
    const float d_bright = perceived_brightness(diffuse);
    const float s_bright = perceived_brightness(specular);

    out_roughness = std::clamp(1.0f - glossiness, 0.04f, 1.0f);

    if (s_bright < dielectric_spec) {
        out_metallic = 0.0f;
    } else {
        const float a = dielectric_spec;
        const float b = d_bright * (1.0f - spec_max) / (1.0f - dielectric_spec) + s_bright - 2.0f * dielectric_spec;
        const float c = dielectric_spec - s_bright;
        const float D = std::max(b * b - 4.0f * a * c, 0.0f);
        out_metallic  = std::clamp((-b + std::sqrt(D)) / (2.0f * a), 0.0f, 1.0f);
    }

    for (int i = 0; i < 3; ++i) {
        const float base_dielectric = diffuse[i] * (1.0f - spec_max) / (1.0f - dielectric_spec);
        out_base_color[i] = std::clamp(base_dielectric * (1.0f - out_metallic) + specular[i] * out_metallic, 0.0f, 1.0f);
    }
}

// Geometric Normalization: Z-Up (Blender/Unreal/3ds Max) -> Canonical Right-Handed Y-Up
inline void ConvertZUpToYUp(MeshIR& mesh) noexcept {
    for (auto& v : mesh.vertices) {
        const float py = v.py, pz = v.pz;
        v.py = pz; v.pz = -py;
        const float ny = v.ny, nz = v.nz;
        v.ny = nz; v.nz = -ny;
        const float ty = v.ty, tz = v.tz;
        v.ty = tz; v.tz = -ty;
    }
}

// Geometric Normalization: Left-Handed -> Right-Handed (negate Z + flip triangle winding)
inline void ConvertLeftHandedToRightHanded(MeshIR& mesh) noexcept {
    for (auto& v : mesh.vertices) {
        v.pz = -v.pz;
        v.nz = -v.nz;
        v.tz = -v.tz;
        v.tw = -v.tw;
    }
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
    }
}

} // namespace StrataEngine::Assets::Pipeline
