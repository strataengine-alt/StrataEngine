#pragma once

#include "Core/Anim/AnimatorComponent.hpp"

#include <cstdint>
#include <cstring>
#include <vector>

namespace StrataEngine::Renderer {

// 16-byte aligned 4x4 matrix matching HLSL StructuredBuffer<float4x4> / GLSL std430 mat4.
struct alignas(16) GPUSkinMatrix {
    float m[16];
};
static_assert(sizeof(GPUSkinMatrix) == 64, "GPUSkinMatrix must be exactly 64 bytes (4 float4s)");

// Multi-character skinning palette buffer packed into a single GPU StructuredBuffer per frame.
class GlobalSkinningBuffer {
public:
    void Reserve(size_t max_total_bones) {
        cpu_palette_.reserve(max_total_bones);
    }

    void BeginFrame() noexcept {
        cpu_palette_.clear();
    }

    // Appends a character's skinning matrices and returns its boneOffset for the vertex shader.
    uint32_t AppendCharacter(const Anim::AnimatorComponent& animator) {
        const auto* skel = animator.GetSkeletonAsset();
        if (!skel) return 0u;

        const auto& model_mats = animator.GetModelMatrices();
        const auto& inv_bind   = skel->inverse_bind_matrices;
        const size_t num_joints = model_mats.size();
        if (num_joints == 0) return 0u;

        const uint32_t bone_offset = static_cast<uint32_t>(cpu_palette_.size());
        cpu_palette_.resize(bone_offset + num_joints);

        for (size_t i = 0; i < num_joints; ++i) {
            const Mat4 skinMat = (i < inv_bind.size())
                ? (model_mats[i] * inv_bind[i])
                : model_mats[i];
            std::memcpy(cpu_palette_[bone_offset + i].m, skinMat.m, sizeof(GPUSkinMatrix));
        }

        return bone_offset;
    }

    const void* GetData() const noexcept      { return cpu_palette_.data(); }
    size_t      GetByteSize() const noexcept  { return cpu_palette_.size() * sizeof(GPUSkinMatrix); }
    size_t      GetBoneCount() const noexcept { return cpu_palette_.size(); }

private:
    std::vector<GPUSkinMatrix> cpu_palette_;
};

} // namespace StrataEngine::Renderer
