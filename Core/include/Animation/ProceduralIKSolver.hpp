#pragma once

#include "Core/Types.hpp"
#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

namespace StrataEngine::Animation {

struct TwoBoneIKResult {
    Vec3 newMidPos = Vec3::Zero();
    Vec3 newEndPos = Vec3::Zero();
};

// 1. Two-Bone IK Analítico (Ley de Cosenos + Pole Vector)
inline TwoBoneIKResult SolveTwoBoneIK(
    const Vec3& rootPos, const Vec3& midPos, const Vec3& endPos,
    const Vec3& targetPos, const Vec3& poleDirWS, f32 maxStretchRatio = 0.995f) noexcept
{
    const f32 lenUpper = (midPos - rootPos).Length();
    const f32 lenLower = (endPos - midPos).Length();
    const f32 maxReach = (lenUpper + lenLower) * maxStretchRatio;
    const f32 minReach = std::fabs(lenUpper - lenLower) + 1e-3f;

    Vec3 toTarget = targetPos - rootPos;
    const f32 targetDist = std::clamp(toTarget.Length(), minReach, maxReach);
    const Vec3 targetDir = (toTarget.Length() > 1e-5f) ? toTarget.Normalized() : Vec3(0.0f, 1.0f, 0.0f);

    const f32 cosUpper = std::clamp(
        (lenUpper * lenUpper + targetDist * targetDist - lenLower * lenLower) /
        std::max(2.0f * lenUpper * targetDist, 1e-5f),
        -1.0f, 1.0f);
    const f32 sinUpper = std::sqrt(std::max(0.0f, 1.0f - cosUpper * cosUpper));

    Vec3 bendAxis = targetDir.Cross(poleDirWS);
    if (bendAxis.Length() < 1e-4f) bendAxis = targetDir.Cross(Vec3(1.0f, 0.0f, 0.0f));
    bendAxis = bendAxis.Normalized();
    const Vec3 orthoPole = bendAxis.Cross(targetDir).Normalized();

    TwoBoneIKResult out{};
    out.newMidPos = rootPos + (targetDir * cosUpper + orthoPole * sinUpper) * lenUpper;
    out.newEndPos = rootPos + targetDir * targetDist;
    return out;
}

// 2. FABRIK con Restricciones Cónicas Angulares
struct FABRIKJoint {
    Vec3 position = Vec3::Zero();
    f32  maxConeCosAngle = 0.7071f; // cos(45 grados)
};

inline void SolveFABRIK(
    std::span<FABRIKJoint> joints,
    const Vec3& targetPos,
    u32 maxIterations = 6,
    f32 tolerance = 0.005f) noexcept
{
    const size_t n = joints.size();
    if (n < 2) return;

    std::vector<f32> lengths(n - 1);
    f32 totalLength = 0.0f;
    for (size_t i = 0; i < n - 1; ++i) {
        lengths[i] = std::max((joints[i + 1].position - joints[i].position).Length(), 0.05f);
        totalLength += lengths[i];
    }

    const Vec3 rootOrigin = joints[0].position;
    const f32 rootToTargetDist = (targetPos - rootOrigin).Length();

    if (rootToTargetDist >= totalLength) {
        const Vec3 dir = (targetPos - rootOrigin).Normalized();
        for (size_t i = 0; i < n - 1; ++i) {
            joints[i + 1].position = joints[i].position + dir * lengths[i];
        }
        return;
    }

    for (u32 iter = 0; iter < maxIterations; ++iter) {
        if ((joints[n - 1].position - targetPos).Length() <= tolerance) break;

        // Pasada hacia atrás (efector -> raíz)
        joints[n - 1].position = targetPos;
        for (int i = static_cast<int>(n) - 2; i >= 0; --i) {
            Vec3 diff = joints[i].position - joints[i + 1].position;
            Vec3 dir = (diff.Length() > 1e-5f) ? diff.Normalized() : Vec3(0.0f, 1.0f, 0.0f);
            joints[i].position = joints[i + 1].position + dir * lengths[i];
        }

        // Pasada hacia adelante (raíz -> efector) con límite cónico
        joints[0].position = rootOrigin;
        Vec3 parentDir = (joints[1].position - joints[0].position).Normalized();
        for (size_t i = 0; i < n - 1; ++i) {
            Vec3 diff = joints[i + 1].position - joints[i].position;
            Vec3 segDir = (diff.Length() > 1e-5f) ? diff.Normalized() : parentDir;

            if (i > 0) {
                const f32 cosTheta = parentDir.Dot(segDir);
                const f32 minCos   = joints[i].maxConeCosAngle;
                if (cosTheta < minCos) {
                    Vec3 tangent = (segDir - parentDir * cosTheta);
                    tangent = (tangent.Length() > 1e-5f) ? tangent.Normalized() : Vec3(1.0f, 0.0f, 0.0f);
                    f32 sinMax = std::sqrt(std::max(0.0f, 1.0f - minCos * minCos));
                    segDir = (parentDir * minCos + tangent * sinMax).Normalized();
                }
            }

            joints[i + 1].position = joints[i].position + segDir * lengths[i];
            parentDir = segDir;
        }
    }
}

} // namespace StrataEngine::Animation
