#pragma once

#include "Animation/ProceduralIKSolver.hpp"
#include "Animation/StrataSkeleton.hpp"
#include "Core/Types.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace StrataEngine::Animation {

// -----------------------------------------------------------------------------
// 1. Exact Critically-Damped Spring-Damper (Daniel Holden / Orange Duck)
//    Unconditionally stable at any frame rate dt, zero overshoot, C1 smooth.
// -----------------------------------------------------------------------------
inline f32 FastNegExp(f32 x) noexcept {
    return 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
}

inline f32 WrapAnglePi(f32 a) noexcept {
    constexpr f32 kPi = 3.14159265358979323846f;
    constexpr f32 kTwoPi = 6.28318530717958647692f;
    while (a >  kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

inline void SpringDamperExact(f32& x, f32& v, f32 target, f32 halflife, f32 dt) noexcept {
    if (halflife < 1e-4f) {
        x = target;
        v = 0.0f;
        return;
    }
    // y = damping / 2 = (4 * ln(2)) / halflife
    const f32 y   = (4.0f * 0.69314718056f) / std::max(halflife, 1e-4f);
    const f32 j0  = x - target;
    const f32 j1  = v + j0 * y;
    const f32 eydt = FastNegExp(y * dt);
    x = eydt * (j0 + j1 * dt) + target;
    v = eydt * (v - j1 * y * dt);
}

inline void SpringDamperExactVec3(Vec3& x, Vec3& v, const Vec3& target, f32 halflife, f32 dt) noexcept {
    SpringDamperExact(x.x, v.x, target.x, halflife, dt);
    SpringDamperExact(x.y, v.y, target.y, halflife, dt);
    SpringDamperExact(x.z, v.z, target.z, halflife, dt);
}

inline void SpringDamperExactEuler(Vec3& rot, Vec3& vel, const Vec3& target, f32 halflife, f32 dt) noexcept {
    // Shortest-path angular target relative to current angle so bones never spin 360 deg
    const Vec3 shortTarget(
        rot.x + WrapAnglePi(target.x - rot.x),
        rot.y + WrapAnglePi(target.y - rot.y),
        rot.z + WrapAnglePi(target.z - rot.z));
    SpringDamperExactVec3(rot, vel, shortTarget, halflife, dt);
}

// -----------------------------------------------------------------------------
// 2. Real-Time Procedural Rig Settings & Persistent State
// -----------------------------------------------------------------------------
struct ProceduralRigSettings {
    // Critically-Damped Spring-Damper Inertia
    bool enableSpringInertia  = false;
    f32  inertiaHalflifeSec   = 0.075f; // 0.03s = snappy, 0.08s = natural, 0.18s = heavy/cinematic
    f32  spineInertiaScale    = 0.90f;
    f32  headInertiaScale     = 1.25f;
    f32  armInertiaScale      = 1.10f;
    f32  legInertiaScale      = 0.40f;

    // 2-Bone Analytical Foot-Locking IK
    bool enableFootLockIK     = false;
    f32  groundHeightY        = 0.0f;
    f32  footSoleOffsetY      = 0.05f;
    f32  lockHeightThreshold  = 0.12f; // Lock when foot is within 12 cm of ground
    f32  lockSpeedThreshold   = 0.45f; // Lock when horizontal foot speed < 0.45 m/s
    f32  footLockBlendWeight  = 1.0f;
    bool enablePelvisDrop     = true;
};

struct FootLockRuntime {
    bool locked          = false;
    f32  lockWeight      = 0.0f;
    Vec3 lockedPosWS     = Vec3::Zero();
    Vec3 prevRawFootWS   = Vec3::Zero();
    bool hasPrevRaw      = false;
};

struct ProceduralRigRuntimeState {
    bool initialized = false;
    std::vector<Vec3> smoothedPos;
    std::vector<Vec3> velPos;
    std::vector<Vec3> smoothedRot;
    std::vector<Vec3> velRot;
    FootLockRuntime leftFoot;
    FootLockRuntime rightFoot;

    void Reset() noexcept {
        initialized = false;
        smoothedPos.clear();
        velPos.clear();
        smoothedRot.clear();
        velRot.clear();
        leftFoot  = {};
        rightFoot = {};
    }
};

// -----------------------------------------------------------------------------
// 3. Helper: 3x3 Shortest-Arc Rotation Matrix (rotates unit vec a -> unit vec b)
// -----------------------------------------------------------------------------
inline Mat4 MakeRotationBetweenVectors(Vec3 a, Vec3 b) noexcept {
    const f32 la = a.Length();
    const f32 lb = b.Length();
    if (la < 1e-5f || lb < 1e-5f) return Mat4::Identity();
    a = a * (1.0f / la);
    b = b * (1.0f / lb);

    const f32 c = std::clamp(a.Dot(b), -1.0f, 1.0f);
    if (c > 0.99995f) return Mat4::Identity();

    Vec3 v = a.Cross(b);
    f32 s = v.Length();
    if (s < 1e-5f) {
        // 180-degree flip: pick an arbitrary orthogonal axis
        Vec3 ortho = (std::abs(a.x) < 0.85f) ? Vec3(1.0f, 0.0f, 0.0f) : Vec3(0.0f, 0.0f, 1.0f);
        Vec3 axis  = a.Cross(ortho).Normalized();
        // Rodrigues for pi: R = -I + 2 * axis * axis^T
        Mat4 R = Mat4::Identity();
        R.m[0]  = 2.0f * axis.x * axis.x - 1.0f;
        R.m[1]  = 2.0f * axis.y * axis.x;
        R.m[2]  = 2.0f * axis.z * axis.x;
        R.m[4]  = 2.0f * axis.x * axis.y;
        R.m[5]  = 2.0f * axis.y * axis.y - 1.0f;
        R.m[6]  = 2.0f * axis.z * axis.y;
        R.m[8]  = 2.0f * axis.x * axis.z;
        R.m[9]  = 2.0f * axis.y * axis.z;
        R.m[10] = 2.0f * axis.z * axis.z - 1.0f;
        return R;
    }

    const Vec3 k = v * (1.0f / s);
    const f32 omc = 1.0f - c;
    // Column-major Rodrigues rotation matrix
    Mat4 R = Mat4::Identity();
    R.m[0]  = c + k.x * k.x * omc;
    R.m[1]  = k.y * k.x * omc + k.z * s;
    R.m[2]  = k.z * k.x * omc - k.y * s;

    R.m[4]  = k.x * k.y * omc - k.z * s;
    R.m[5]  = c + k.y * k.y * omc;
    R.m[6]  = k.z * k.y * omc + k.x * s;

    R.m[8]  = k.x * k.z * omc + k.y * s;
    R.m[9]  = k.y * k.z * omc - k.x * s;
    R.m[10] = c + k.z * k.z * omc;
    return R;
}

inline Mat4 ApplyWorldDeltaRotationAtPivot(const Mat4& origWorld, const Vec3& pivotWS, const Mat4& rotDelta, const Vec3& newPivotWS) noexcept {
    // Strip translation, rotate basis by rotDelta, and place at newPivotWS
    Mat4 rotOnly = origWorld;
    rotOnly.m[12] = 0.0f;
    rotOnly.m[13] = 0.0f;
    rotOnly.m[14] = 0.0f;
    Mat4 out = rotDelta * rotOnly;
    const Vec3 origPos(origWorld.m[12], origWorld.m[13], origWorld.m[14]);
    const Vec3 rel = origPos - pivotWS;
    const Vec3 rotRel(
        rotDelta.m[0] * rel.x + rotDelta.m[4] * rel.y + rotDelta.m[8]  * rel.z,
        rotDelta.m[1] * rel.x + rotDelta.m[5] * rel.y + rotDelta.m[9]  * rel.z,
        rotDelta.m[2] * rel.x + rotDelta.m[6] * rel.y + rotDelta.m[10] * rel.z);
    out.m[12] = newPivotWS.x + rotRel.x;
    out.m[13] = newPivotWS.y + rotRel.y;
    out.m[14] = newPivotWS.z + rotRel.z;
    return out;
}

// -----------------------------------------------------------------------------
// 4. StrataProceduralRigSolver:
//    Step A: Filter local bone transforms via Critically-Damped Spring-Damper
//    Step B: Apply 2-Bone Foot-Locking IK + Pelvis Drop on world matrices
// -----------------------------------------------------------------------------
class StrataProceduralRigSolver {
public:
    static f32 RoleInertiaScale(HumanoidRole role, const ProceduralRigSettings& cfg) noexcept {
        switch (role) {
            case HumanoidRole::Hips:       return 0.45f;
            case HumanoidRole::Spine:
            case HumanoidRole::Chest:
            case HumanoidRole::UpperChest: return cfg.spineInertiaScale;
            case HumanoidRole::Neck:
            case HumanoidRole::Head:       return cfg.headInertiaScale;
            case HumanoidRole::LeftShoulder:
            case HumanoidRole::LeftUpperArm:
            case HumanoidRole::LeftLowerArm:
            case HumanoidRole::LeftHand:
            case HumanoidRole::RightShoulder:
            case HumanoidRole::RightUpperArm:
            case HumanoidRole::RightLowerArm:
            case HumanoidRole::RightHand:  return cfg.armInertiaScale;
            default:                       return cfg.legInertiaScale;
        }
    }

    // Step A: Apply Critically-Damped Spring-Damper Inertia to local bone pos/rot arrays
    static void ApplySpringDamperInertia(
        const SkeletonAsset& skel,
        std::vector<Vec3>& localPos,
        std::vector<Vec3>& localRot,
        const ProceduralRigSettings& cfg,
        ProceduralRigRuntimeState& state,
        f32 dt) noexcept
    {
        const size_t n = skel.bones.size();
        if (!cfg.enableSpringInertia || n == 0 || localPos.size() != n || localRot.size() != n) {
            return;
        }

        if (!state.initialized || state.smoothedPos.size() != n) {
            state.smoothedPos = localPos;
            state.smoothedRot = localRot;
            state.velPos.assign(n, Vec3::Zero());
            state.velRot.assign(n, Vec3::Zero());
            state.initialized = true;
            return;
        }

        const f32 safeDt = std::clamp(dt, 0.001f, 0.05f);
        for (size_t i = 0; i < n; ++i) {
            const f32 hl = cfg.inertiaHalflifeSec * RoleInertiaScale(skel.bones[i].role, cfg);
            SpringDamperExactVec3(state.smoothedPos[i], state.velPos[i], localPos[i], hl, safeDt);
            SpringDamperExactEuler(state.smoothedRot[i], state.velRot[i], localRot[i], hl, safeDt);
            localPos[i] = state.smoothedPos[i];
            localRot[i] = state.smoothedRot[i];
        }
    }

    // Step B: Apply Real-Time 2-Bone Foot-Locking IK on computed boneWorld[] matrices
    static void ApplyFootLockingIK(
        const SkeletonAsset& skel,
        std::vector<Mat4>& boneWorld,
        const ProceduralRigSettings& cfg,
        ProceduralRigRuntimeState& state,
        f32 dt) noexcept
    {
        if (!cfg.enableFootLockIK || boneWorld.size() != skel.bones.size() || skel.bones.empty()) {
            return;
        }

        auto findRole = [&](HumanoidRole r) -> i32 {
            for (size_t i = 0; i < skel.bones.size(); ++i) {
                if (skel.bones[i].role == r) return static_cast<i32>(i);
            }
            return -1;
        };

        const i32 hipsIdx   = findRole(HumanoidRole::Hips);
        const i32 lUpIdx    = findRole(HumanoidRole::LeftUpperLeg);
        const i32 lLowIdx   = findRole(HumanoidRole::LeftLowerLeg);
        const i32 lFootIdx  = findRole(HumanoidRole::LeftFoot);
        const i32 lToeIdx   = findRole(HumanoidRole::LeftToes);

        const i32 rUpIdx    = findRole(HumanoidRole::RightUpperLeg);
        const i32 rLowIdx   = findRole(HumanoidRole::RightLowerLeg);
        const i32 rFootIdx  = findRole(HumanoidRole::RightFoot);
        const i32 rToeIdx   = findRole(HumanoidRole::RightToes);

        // Estimate character forward vector from Hips world Z axis
        Vec3 forwardWS(0.0f, 0.0f, 1.0f);
        if (hipsIdx >= 0) {
            const Mat4& hm = boneWorld[static_cast<size_t>(hipsIdx)];
            Vec3 fz(hm.m[8], 0.0f, hm.m[10]);
            if (fz.Length() > 1e-4f) forwardWS = fz.Normalized();
        }

        const f32 safeDt = std::clamp(dt, 0.001f, 0.05f);
        const f32 soleY  = cfg.groundHeightY + cfg.footSoleOffsetY;

        auto computeFootTarget = [&](i32 footIdx, FootLockRuntime& fl, Vec3& outTargetWS, f32& outWeight) {
            if (footIdx < 0) { outWeight = 0.0f; return; }
            const Mat4& fm = boneWorld[static_cast<size_t>(footIdx)];
            const Vec3 rawFoot(fm.m[12], fm.m[13], fm.m[14]);

            f32 horizSpeed = 0.0f;
            if (fl.hasPrevRaw) {
                const Vec3 d = rawFoot - fl.prevRawFootWS;
                horizSpeed = std::sqrt(d.x * d.x + d.z * d.z) / safeDt;
            }
            fl.prevRawFootWS = rawFoot;
            fl.hasPrevRaw    = true;

            const bool nearGround = (rawFoot.y <= soleY + cfg.lockHeightThreshold);
            const bool slowEnough = (horizSpeed <= cfg.lockSpeedThreshold);

            if (nearGround && slowEnough) {
                if (!fl.locked) {
                    fl.locked      = true;
                    fl.lockedPosWS = Vec3(rawFoot.x, std::max(rawFoot.y, soleY), rawFoot.z);
                } else {
                    // Keep XZ pinned to planted spot, clamp Y to ground plane
                    fl.lockedPosWS.y = soleY;
                }
            } else if (!nearGround || horizSpeed > cfg.lockSpeedThreshold * 1.6f) {
                fl.locked = false;
            }

            const f32 targetW = fl.locked ? cfg.footLockBlendWeight : 0.0f;
            const f32 blendRate = 1.0f - FastNegExp(18.0f * safeDt);
            fl.lockWeight += (targetW - fl.lockWeight) * blendRate;

            // Even when unlocked, prevent foot penetration below ground plane
            Vec3 clampedRaw = rawFoot;
            if (clampedRaw.y < soleY) clampedRaw.y = soleY;

            outTargetWS = clampedRaw + (fl.lockedPosWS - clampedRaw) * fl.lockWeight;
            outWeight   = (clampedRaw.y > rawFoot.y + 1e-4f) ? std::max(fl.lockWeight, 0.85f) : fl.lockWeight;
        };

        Vec3 lTarget = Vec3::Zero(), rTarget = Vec3::Zero();
        f32  lW = 0.0f, rW = 0.0f;
        computeFootTarget(lFootIdx, state.leftFoot,  lTarget, lW);
        computeFootTarget(rFootIdx, state.rightFoot, rTarget, rW);

        // Optional pelvis drop so legs never over-stretch when locking to ground
        if (cfg.enablePelvisDrop && hipsIdx >= 0) {
            f32 maxDrop = 0.0f;
            auto checkDrop = [&](i32 upIdx, i32 lowIdx, i32 ftIdx, const Vec3& tgt, f32 w) {
                if (w < 0.05f || upIdx < 0 || lowIdx < 0 || ftIdx < 0) return;
                const Vec3 pUp(boneWorld[upIdx].m[12], boneWorld[upIdx].m[13], boneWorld[upIdx].m[14]);
                const Vec3 pLo(boneWorld[lowIdx].m[12], boneWorld[lowIdx].m[13], boneWorld[lowIdx].m[14]);
                const Vec3 pFt(boneWorld[ftIdx].m[12], boneWorld[ftIdx].m[13], boneWorld[ftIdx].m[14]);
                const f32 legLen = (pLo - pUp).Length() + (pFt - pLo).Length();
                const f32 reqDist = (tgt - pUp).Length();
                if (reqDist > legLen * 0.985f) {
                    maxDrop = std::max(maxDrop, (reqDist - legLen * 0.985f) * w);
                }
            };
            checkDrop(lUpIdx, lLowIdx, lFootIdx, lTarget, lW);
            checkDrop(rUpIdx, rLowIdx, rFootIdx, rTarget, rW);
            maxDrop = std::min(maxDrop, 0.18f);
            if (maxDrop > 1e-4f) {
                for (auto& bm : boneWorld) bm.m[13] -= maxDrop;
            }
        }

        auto solveLeg = [&](i32 upIdx, i32 lowIdx, i32 ftIdx, i32 toeIdx, const Vec3& targetWS, f32 weight) {
            if (weight < 0.01f || upIdx < 0 || lowIdx < 0 || ftIdx < 0) return;

            const Vec3 pUp(boneWorld[upIdx].m[12], boneWorld[upIdx].m[13], boneWorld[upIdx].m[14]);
            const Vec3 pLo(boneWorld[lowIdx].m[12], boneWorld[lowIdx].m[13], boneWorld[lowIdx].m[14]);
            const Vec3 pFt(boneWorld[ftIdx].m[12], boneWorld[ftIdx].m[13], boneWorld[ftIdx].m[14]);

            // Blend target with current foot pos by weight
            const Vec3 blendedTarget = pFt + (targetWS - pFt) * weight;

            // Pole vector: knee bends forward along character facing direction
            const TwoBoneIKResult ik = SolveTwoBoneIK(pUp, pLo, pFt, blendedTarget, forwardWS, 0.992f);

            const Mat4 origUp  = boneWorld[upIdx];
            const Mat4 origLow = boneWorld[lowIdx];
            const Mat4 origFt  = boneWorld[ftIdx];

            // Rotate UpperLeg so (pUp -> pLo) aligns with (pUp -> ik.newMidPos)
            const Mat4 rotUp = MakeRotationBetweenVectors(pLo - pUp, ik.newMidPos - pUp);
            boneWorld[upIdx] = ApplyWorldDeltaRotationAtPivot(origUp, pUp, rotUp, pUp);

            // Rotate LowerLeg so (pLo -> pFt) aligns with (ik.newMidPos -> ik.newEndPos)
            const Mat4 rotLow = MakeRotationBetweenVectors(pFt - pLo, ik.newEndPos - ik.newMidPos);
            boneWorld[lowIdx] = ApplyWorldDeltaRotationAtPivot(origLow, pLo, rotLow, ik.newMidPos);

            // Place Foot at solved end position (keeping foot parallel to ground when locked)
            boneWorld[ftIdx] = origFt;
            boneWorld[ftIdx].m[12] = ik.newEndPos.x;
            boneWorld[ftIdx].m[13] = ik.newEndPos.y;
            boneWorld[ftIdx].m[14] = ik.newEndPos.z;

            if (toeIdx >= 0 && static_cast<size_t>(toeIdx) < boneWorld.size()) {
                const Vec3 toeDelta(
                    boneWorld[toeIdx].m[12] - pFt.x,
                    boneWorld[toeIdx].m[13] - pFt.y,
                    boneWorld[toeIdx].m[14] - pFt.z);
                boneWorld[toeIdx].m[12] = ik.newEndPos.x + toeDelta.x;
                boneWorld[toeIdx].m[13] = std::max(cfg.groundHeightY + 0.015f, ik.newEndPos.y + toeDelta.y);
                boneWorld[toeIdx].m[14] = ik.newEndPos.z + toeDelta.z;
            }
        };

        solveLeg(lUpIdx, lLowIdx, lFootIdx, lToeIdx, lTarget, lW);
        solveLeg(rUpIdx, rLowIdx, rFootIdx, rToeIdx, rTarget, rW);
    }
};

} // namespace StrataEngine::Animation
