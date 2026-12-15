#pragma once

#include "Core/Types.hpp"
#include <immintrin.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace StrataEngine::Animation {

// Paquete alineado a 16 bytes: almacena 4 huesos simultáneos para mezclado SSE
struct alignas(16) SoABonePack4 {
    f32 px[4]{}, py[4]{}, pz[4]{};
    f32 qx[4]{}, qy[4]{}, qz[4]{}, qw[4]{ 1.0f, 1.0f, 1.0f, 1.0f };
    f32 sx[4]{ 1.0f, 1.0f, 1.0f, 1.0f };
    f32 sy[4]{ 1.0f, 1.0f, 1.0f, 1.0f };
    f32 sz[4]{ 1.0f, 1.0f, 1.0f, 1.0f };
};

struct SoAPoseBuffer {
    u32 boneCount = 0;
    std::vector<SoABonePack4> packs;

    void Resize(u32 count) {
        boneCount = count;
        packs.resize((count + 3u) / 4u);
    }
};

struct AnimNotifyEvent {
    u64 eventHash = 0;
    u32 boneIndex = 0;
    f32 weight    = 1.0f;
};

enum class AnimCmdOp : u8 { SampleClip, Blend2, LayeredMaskBlend, SolveFullBodyIK };

struct AnimGraphCommand {
    AnimCmdOp op = AnimCmdOp::SampleClip;
    u16 dstRegister = 0;
    u16 srcRegA     = 0;
    u16 srcRegB     = 0;
    u32 assetOrParamIdx = 0;
    f32 scalarParam     = 0.0f;
};

// Mezcla SIMD (LERP de posición/escala + NLERP de cuaterniones con corrección de hemisferio)
inline void BlendPosesSIMD(const SoAPoseBuffer& poseA, const SoAPoseBuffer& poseB,
                           f32 alpha, SoAPoseBuffer& outPose) noexcept
{
    const __m128 wB = _mm_set1_ps(alpha);
    const __m128 wA = _mm_set1_ps(1.0f - alpha);
    const __m128 signMask = _mm_set1_ps(-0.0f);
    const __m128 eps = _mm_set1_ps(1e-8f);

    const size_t packCount = std::min({ poseA.packs.size(), poseB.packs.size(), outPose.packs.size() });
    for (size_t i = 0; i < packCount; ++i) {
        const auto& a = poseA.packs[i];
        const auto& b = poseB.packs[i];
        auto& o       = outPose.packs[i];

        // 1. Traslación (4 huesos a la vez)
        _mm_store_ps(o.px, _mm_add_ps(_mm_mul_ps(_mm_load_ps(a.px), wA), _mm_mul_ps(_mm_load_ps(b.px), wB)));
        _mm_store_ps(o.py, _mm_add_ps(_mm_mul_ps(_mm_load_ps(a.py), wA), _mm_mul_ps(_mm_load_ps(b.py), wB)));
        _mm_store_ps(o.pz, _mm_add_ps(_mm_mul_ps(_mm_load_ps(a.pz), wA), _mm_mul_ps(_mm_load_ps(b.pz), wB)));

        // 2. Cuaterniones NLERP con alineación de hemisferio sin ramas
        __m128 ax = _mm_load_ps(a.qx), ay = _mm_load_ps(a.qy), az = _mm_load_ps(a.qz), aw = _mm_load_ps(a.qw);
        __m128 bx = _mm_load_ps(b.qx), by = _mm_load_ps(b.qy), bz = _mm_load_ps(b.qz), bw = _mm_load_ps(b.qw);

        __m128 dot = _mm_add_ps(
            _mm_add_ps(_mm_mul_ps(ax, bx), _mm_mul_ps(ay, by)),
            _mm_add_ps(_mm_mul_ps(az, bz), _mm_mul_ps(aw, bw)));

        __m128 flipSign = _mm_and_ps(dot, signMask);
        bx = _mm_xor_ps(bx, flipSign);
        by = _mm_xor_ps(by, flipSign);
        bz = _mm_xor_ps(bz, flipSign);
        bw = _mm_xor_ps(bw, flipSign);

        __m128 rx = _mm_add_ps(_mm_mul_ps(ax, wA), _mm_mul_ps(bx, wB));
        __m128 ry = _mm_add_ps(_mm_mul_ps(ay, wA), _mm_mul_ps(by, wB));
        __m128 rz = _mm_add_ps(_mm_mul_ps(az, wA), _mm_mul_ps(bz, wB));
        __m128 rw = _mm_add_ps(_mm_mul_ps(aw, wA), _mm_mul_ps(bw, wB));

        __m128 lenSq = _mm_add_ps(
            _mm_add_ps(_mm_mul_ps(rx, rx), _mm_mul_ps(ry, ry)),
            _mm_add_ps(_mm_mul_ps(rz, rz), _mm_mul_ps(rw, rw)));
        __m128 invLen = _mm_div_ps(_mm_set1_ps(1.0f), _mm_sqrt_ps(_mm_max_ps(lenSq, eps)));

        _mm_store_ps(o.qx, _mm_mul_ps(rx, invLen));
        _mm_store_ps(o.qy, _mm_mul_ps(ry, invLen));
        _mm_store_ps(o.qz, _mm_mul_ps(rz, invLen));
        _mm_store_ps(o.qw, _mm_mul_ps(rw, invLen));

        // 3. Escala
        _mm_store_ps(o.sx, _mm_add_ps(_mm_mul_ps(_mm_load_ps(a.sx), wA), _mm_mul_ps(_mm_load_ps(b.sx), wB)));
        _mm_store_ps(o.sy, _mm_add_ps(_mm_mul_ps(_mm_load_ps(a.sy), wA), _mm_mul_ps(_mm_load_ps(b.sy), wB)));
        _mm_store_ps(o.sz, _mm_add_ps(_mm_mul_ps(_mm_load_ps(a.sz), wA), _mm_mul_ps(_mm_load_ps(b.sz), wB)));
    }
}

} // namespace StrataEngine::Animation
