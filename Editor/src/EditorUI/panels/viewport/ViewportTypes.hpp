#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace StrataEngine::ViewportDetail {

struct DebugVertex {
    f32 pos[3];
    f32 normal[3];
};

struct GpuLight {
    f32 posOrDirAndType[4];
    f32 colorAndIntensity[4];
    f32 spotDirAndRadius[4];
    f32 spotAnglesAndShadowIdx[4];
};

struct ClusterAABB {
    f32 minPoint[4];
    f32 maxPoint[4];
};

struct ClusterGridEntry {
    u32 offset;
    u32 count;
};

struct ClusterComputeCB {
    f32 camPos[4];
    f32 camRight[4];
    f32 camUp[4];
    f32 camForward[4];
    u32 clusterDims[4];
    u32 extraParams[4];
};

struct StrataGiCB {
    f32 screenParams[4];
    u32 frameParams[4];
    f32 postParams0[4];
    f32 postParams1[4];
    f32 postParams2[4];
    u32 qualityParams[4];
    f32 cineParams0[4];
    f32 cineParams1[4];
    f32 cineParams2[4];
    f32 cineParams3[4];
    f32 aoParams0[4];
    f32 aoParams1[4];
};

struct ObjectConstants {
    f32 mvp[16];
    f32 world[16];
    f32 baseColorAndMetallic[4];
    f32 emissiveAndIntensity[4];
    f32 cameraPosAndMode[4];
    f32 camForwardAndNear[4];
    f32 globalParams[4];
    f32 clusterParams[4];
    f32 lobeParams0[4];
    f32 lobeParams1[4];
    f32 weatherParams[4];  // x=rain, y=porosity, z=coatF0, w=shadowPcfSamples
    f32 envParams[4];      // x=hdrIntensity, y=hdrRotationRad, z=showSkybox, w=hasHdr
    f32 lightViewProj[16][16];
};

inline bool MatricesNearlyEqual(const Mat4& a, const Mat4& b) noexcept {
    for (int i = 0; i < 16; ++i) {
        if (std::abs(a.m[i] - b.m[i]) > 1e-4f) return false;
    }
    return true;
}

inline bool IsDynamicShadowCaster(const entt::registry& reg, entt::entity e) noexcept {
    if (const auto* rb = reg.try_get<RigidBodyComponent>(e)) {
        return !rb->isStatic;
    }
    if (reg.all_of<AnimationComponent>(e) || reg.all_of<ClothComponent>(e)) {
        return true;
    }
    return false;
}

inline bool IsTerrainEntity(const entt::registry& reg, entt::entity e) noexcept {
    if (const auto* tag = reg.try_get<TagComponent>(e)) {
        if (tag->tag == "Terrain") return true;
        if (tag->name.find("Terrain") != std::string::npos) return true;
    }
    return false;
}

inline Mat4 MakeOrthoRH(f32 left, f32 right, f32 bottom, f32 top, f32 zNear, f32 zFar) noexcept {
    Mat4 r{};
    for (int i = 0; i < 16; ++i) r.m[i] = 0.0f;
    r.m[0]  =  2.0f / (right - left);
    r.m[5]  =  2.0f / (top - bottom);
    r.m[10] = -1.0f / (zFar - zNear);
    r.m[12] = -(right + left) / (right - left);
    r.m[13] = -(top + bottom) / (top - bottom);
    r.m[14] = -zNear / (zFar - zNear);
    r.m[15] =  1.0f;
    return r;
}

inline bool WorldToScreen(const Vec3& worldPos, const Mat4& viewProj, f32 minX, f32 minY, f32 width, f32 height, ImVec2& outScreen) noexcept {
    f32 x = viewProj.m[0] * worldPos.x + viewProj.m[4] * worldPos.y + viewProj.m[8]  * worldPos.z + viewProj.m[12];
    f32 y = viewProj.m[1] * worldPos.x + viewProj.m[5] * worldPos.y + viewProj.m[9]  * worldPos.z + viewProj.m[13];
    f32 w = viewProj.m[3] * worldPos.x + viewProj.m[7] * worldPos.y + viewProj.m[11] * worldPos.z + viewProj.m[15];
    if (w <= 0.001f) return false;
    f32 ndcX = x / w;
    f32 ndcY = y / w;
    outScreen.x = minX + (ndcX * 0.5f + 0.5f) * width;
    outScreen.y = minY + (0.5f - ndcY * 0.5f) * height;
    return true;
}

inline f32 DistancePointToSegment2D(ImVec2 p, ImVec2 a, ImVec2 b) noexcept {
    f32 abx = b.x - a.x;
    f32 aby = b.y - a.y;
    f32 lenSq = abx * abx + aby * aby;
    if (lenSq < 1e-5f) {
        f32 dx = p.x - a.x, dy = p.y - a.y;
        return std::sqrt(dx * dx + dy * dy);
    }
    f32 t = Clamp(((p.x - a.x) * abx + (p.y - a.y) * aby) / lenSq, 0.0f, 1.0f);
    f32 cx = a.x + abx * t;
    f32 cy = a.y + aby * t;
    f32 dx = p.x - cx, dy = p.y - cy;
    return std::sqrt(dx * dx + dy * dy);
}

struct FrustumPlane {
    f32 a = 0.0f, b = 0.0f, c = 0.0f, d = 0.0f;
    void Normalize() noexcept {
        f32 len = std::sqrt(a * a + b * b + c * c);
        if (len > 1e-6f) { a /= len; b /= len; c /= len; d /= len; }
    }
    f32 DistanceToPoint(const Vec3& p) const noexcept {
        return a * p.x + b * p.y + c * p.z + d;
    }
};

struct Frustum {
    FrustumPlane planes[6];

    static Frustum FromViewProj(const Mat4& vp) noexcept {
        Frustum f{};
        auto row = [&](int r, int c) { return vp.m[c * 4 + r]; };
        f.planes[0] = { row(3,0) + row(0,0), row(3,1) + row(0,1), row(3,2) + row(0,2), row(3,3) + row(0,3) };
        f.planes[1] = { row(3,0) - row(0,0), row(3,1) - row(0,1), row(3,2) - row(0,2), row(3,3) - row(0,3) };
        f.planes[2] = { row(3,0) + row(1,0), row(3,1) + row(1,1), row(3,2) + row(1,2), row(3,3) + row(1,3) };
        f.planes[3] = { row(3,0) - row(1,0), row(3,1) - row(1,1), row(3,2) - row(1,2), row(3,3) - row(1,3) };
        f.planes[4] = { row(2,0),            row(2,1),            row(2,2),            row(2,3) };
        f.planes[5] = { row(3,0) - row(2,0), row(3,1) - row(2,1), row(3,2) - row(2,2), row(3,3) - row(2,3) };
        for (int i = 0; i < 6; ++i) f.planes[i].Normalize();
        return f;
    }

    bool IntersectsSphere(const Vec3& center, f32 radius) const noexcept {
        for (int i = 0; i < 6; ++i) {
            if (planes[i].DistanceToPoint(center) < -radius) return false;
        }
        return true;
    }
};

inline bool RayIntersectAABB(const Vec3& rayOrigin, const Vec3& rayDir, const Vec3& boxMin, const Vec3& boxMax, f32& outT) noexcept {
    f32 tMin = 0.0f;
    f32 tMax = std::numeric_limits<f32>::max();

    const f32 orig[3] = { rayOrigin.x, rayOrigin.y, rayOrigin.z };
    const f32 dir[3]  = { rayDir.x,    rayDir.y,    rayDir.z    };
    const f32 bMin[3] = { boxMin.x,    boxMin.y,    boxMin.z    };
    const f32 bMax[3] = { boxMax.x,    boxMax.y,    boxMax.z    };

    for (int i = 0; i < 3; ++i) {
        if (std::abs(dir[i]) < 1e-6f) {
            if (orig[i] < bMin[i] || orig[i] > bMax[i]) return false;
        } else {
            f32 invD = 1.0f / dir[i];
            f32 t1 = (bMin[i] - orig[i]) * invD;
            f32 t2 = (bMax[i] - orig[i]) * invD;
            if (t1 > t2) std::swap(t1, t2);
            tMin = std::max(tMin, t1);
            tMax = std::min(tMax, t2);
            if (tMin > tMax) return false;
        }
    }

    if (tMax < 0.0f) return false;
    outT = (tMin > 0.0f) ? tMin : tMax;
    return true;
}

} // namespace StrataEngine::ViewportDetail
