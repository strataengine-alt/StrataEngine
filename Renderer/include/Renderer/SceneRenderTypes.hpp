#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "RHI/Resources.hpp"
#include "Renderer/CinematicCameraSettings.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace StrataEngine::Renderer {

struct SceneRenderStats {
    u32 totalEntities = 0;
    u32 visibleEntities = 0;
    u32 culledEntities = 0;
    u32 drawCalls = 0;
    u32 triangles = 0;
    bool frustumCullingEnabled = true;
};

struct SceneCameraFrame {
    Vec3 forward    = Vec3(0.0f, 0.0f, -1.0f);
    Vec3 right      = Vec3(1.0f, 0.0f, 0.0f);
    Vec3 up         = Vec3(0.0f, 1.0f, 0.0f);
    f32  zNear      = 0.1f;
    f32  zFar       = 500.0f;
    f32  fovDeg     = 60.0f;
    f32  aspect     = 16.0f / 9.0f;
    f32  tanHalfFov = 0.57735f;
    Mat4 view       = Mat4::Identity();
    Mat4 proj       = Mat4::Identity();
    Mat4 viewProj   = Mat4::Identity();
};

struct SceneCameraView {
    Vec3 position = Vec3(0.0f, 3.0f, 7.0f);
    Vec3 forward  = Vec3(0.0f, -0.34f, -0.94f);
    f32  fovDeg   = 60.0f;
    f32  zNear    = 0.1f;
    f32  zFar     = 500.0f;
    f32  mbVelX   = 0.0f;
    f32  mbVelY   = 0.0f;
    bool useCinematicFov = true;

    SceneCameraFrame BuildFrameData(
        u32 width,
        u32 height,
        const CinematicCameraSettings& cineCam,
        f32 overrideAspect = 0.0f,
        bool reversedZ = true) const noexcept
    {
        SceneCameraFrame fd{};
        Vec3 fwd = forward;
        if (fwd.Length() < 1e-5f) fwd = Vec3(0.0f, 0.0f, -1.0f);
        else fwd = fwd.Normalized();

        Vec3 worldUp = Vec3::Up();
        if (std::abs(fwd.Dot(worldUp)) > 0.995f) {
            worldUp = Vec3(0.0f, 0.0f, 1.0f);
        }

        fd.forward    = fwd;
        fd.right      = fd.forward.Cross(worldUp).Normalized();
        fd.up         = fd.right.Cross(fd.forward).Normalized();
        fd.zNear      = (useCinematicFov && cineCam.enabled) ? std::max(cineCam.nearClip, 0.05f) : std::max(zNear, 0.05f);
        fd.zFar       = (useCinematicFov && cineCam.enabled) ? std::max(cineCam.farClip, fd.zNear + 10.0f) : std::max(zFar, fd.zNear + 10.0f);
        fd.fovDeg     = useCinematicFov ? cineCam.GetVerticalFovDeg() : std::clamp(fovDeg, 15.0f, 140.0f);
        if (overrideAspect > 0.01f) {
            fd.aspect = overrideAspect;
        } else {
            fd.aspect = (height > 0) ? (static_cast<f32>(width) / static_cast<f32>(height)) : (16.0f / 9.0f);
        }
        fd.tanHalfFov = std::tan(DegToRad(fd.fovDeg) * 0.5f);
        fd.view       = Mat4::LookAt(position, position + fd.forward, fd.up);
        fd.proj       = reversedZ
            ? Mat4::PerspectiveReversedZ(DegToRad(fd.fovDeg), fd.aspect, fd.zNear, fd.zFar)
            : Mat4::Perspective(DegToRad(fd.fovDeg), fd.aspect, fd.zNear, fd.zFar);
        fd.viewProj   = fd.proj * fd.view;
        return fd;
    }
};

struct SceneRenderOptions {
    u32               viewMode        = 0;     // 0 = Lit, 1 = Normals, 2 = Wireframe
    f32               displayAspect   = 0.0f;
    bool              drawEditorGrid  = false;
    entt::entity      selectedEntity  = entt::null;
    RHI::Handle       liveMaterialPso = {};
    SceneRenderStats* outStats        = nullptr;
};

struct TexturedVertex {
    f32 pos[3];
    f32 normal[3];
    f32 uv[2];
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
    f32 camParams[4]; // x=tanHalfFov, y=aspect, z=renderInvW, w=renderInvH
};
static_assert(sizeof(StrataGiCB) <= 256, "StrataGiCB must fit in a single 256-byte CB slot.");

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
    f32 uvTilingOffset[4]; // x=uTiling, y=vTiling, z=uOffset, w=vOffset
    f32 uvAndMatParams[4]; // x=uvRotRad, y=ambientOcclusion, z=specular, w=unlitFlag
    f32 colorGrade0[4];    // x=hueShift, y=saturation, z=brightness, w=contrast
    f32 colorGrade1[4];    // x=gamma, y=temperature, z=tint, w=invertFactor
    f32 translucencyParams[4]; // x=opacity (0..1), y=ior (1..2.5), z=opacityMaskClip, w=blendMode (0=Opaque,1=Masked,2=Translucent,3=Additive)
};

inline bool MatricesNearlyEqual(const Mat4& a, const Mat4& b) noexcept {
    for (int i = 0; i < 16; ++i) {
        if (std::abs(a.m[i] - b.m[i]) > 1e-4f) return false;
    }
    return true;
}

inline bool IsDynamicShadowCaster(const entt::registry& reg, entt::entity e) noexcept {
    // Walk up ParentComponent hierarchy so child meshes of a Buoyant/Animated/Player group
    // are NEVER frozen inside the Static Shadow Map!
    entt::entity cur = e;
    for (int depth = 0; depth < 8 && cur != entt::null && reg.valid(cur); ++depth) {
        if (const auto* rb = reg.try_get<RigidBodyComponent>(cur)) {
            if (!rb->isStatic) return true;
        }
        if (const auto* tag = reg.try_get<TagComponent>(cur)) {
            if (tag->tag == "Buoyant") return true;
        }
        if (reg.all_of<AnimationComponent>(cur) || reg.all_of<SkeletalAnimationComponent>(cur) ||
            reg.all_of<AnimConstructComponent>(cur) || reg.all_of<ClothComponent>(cur) ||
            reg.all_of<Sprite2DComponent>(cur) || reg.all_of<CharacterControllerComponent>(cur) ||
            reg.all_of<AIAgentComponent>(cur)) {
            return true;
        }
        if (const auto* pc = reg.try_get<ParentComponent>(cur)) {
            cur = pc->parent;
        } else {
            break;
        }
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

} // namespace StrataEngine::Renderer
