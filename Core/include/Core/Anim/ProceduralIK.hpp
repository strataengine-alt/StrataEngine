#pragma once

#include "Core/Anim/AnimatorComponent.hpp"

#include <algorithm>
#include <cmath>

namespace StrataEngine::Anim {

inline Vec3 ExtractTranslation(const Mat4& m) noexcept {
    return Vec3(m.m[12], m.m[13], m.m[14]);
}

inline void MultiplyLocalJointRotation(std::vector<JointTransform>& local_pose,
                                       int32_t joint_idx,
                                       const Quat& delta_rot) noexcept {
    if (joint_idx < 0 || static_cast<size_t>(joint_idx) >= local_pose.size()) return;
    local_pose[static_cast<size_t>(joint_idx)].rotation =
        Quat::Normalize(Quat::Mul(delta_rot, local_pose[static_cast<size_t>(joint_idx)].rotation));
}

struct TwoBoneIKConfig {
    int32_t start_joint = -1; // e.g. UpperLeg / UpperArm
    int32_t mid_joint   = -1; // e.g. LowerLeg / Forearm
    int32_t end_joint   = -1; // e.g. Foot / Hand
    Vec3    pole_vector = Vec3(0.0f, 0.0f, 1.0f);
    Vec3    mid_axis    = Vec3(1.0f, 0.0f, 0.0f);
    f32     weight      = 1.0f;
    f32     soften      = 0.97f;
};

// Analytic Two-Bone IK solver applied post-blending on model-space matrices.
inline bool ApplyTwoBoneIK(AnimatorComponent& animator,
                           const TwoBoneIKConfig& cfg,
                           const Vec3& target_model_space) noexcept {
    const auto* skel = animator.GetSkeletonAsset();
    if (!skel || cfg.start_joint < 0 || cfg.mid_joint < 0 || cfg.end_joint < 0 || cfg.weight <= 0.001f) {
        return false;
    }

    auto& model_mats = animator.GetModelMatrices();
    auto& local_pose = animator.GetBlendedLocalPose();
    const int32_t n  = skel->NumJoints();
    if (cfg.start_joint >= n || cfg.mid_joint >= n || cfg.end_joint >= n) return false;

    const Vec3 pA = ExtractTranslation(model_mats[static_cast<size_t>(cfg.start_joint)]);
    const Vec3 pB = ExtractTranslation(model_mats[static_cast<size_t>(cfg.mid_joint)]);
    const Vec3 pC = ExtractTranslation(model_mats[static_cast<size_t>(cfg.end_joint)]);

    const Vec3 ab = pB - pA;
    const Vec3 bc = pC - pB;
    const Vec3 ac = pC - pA;
    const Vec3 at = target_model_space - pA;

    const f32 lenAB = ab.Length();
    const f32 lenBC = bc.Length();
    const f32 lenAC = ac.Length();
    const f32 lenAT = std::clamp(at.Length(), 1e-4f, (lenAB + lenBC) * cfg.soften);
    if (lenAB <= 1e-5f || lenBC <= 1e-5f || lenAC <= 1e-5f) return false;

    // Desired knee/elbow bend angle via law of cosines
    const f32 cosCurrent = std::clamp((lenAB * lenAB + lenBC * lenBC - lenAC * lenAC) / (2.0f * lenAB * lenBC), -1.0f, 1.0f);
    const f32 cosDesired = std::clamp((lenAB * lenAB + lenBC * lenBC - lenAT * lenAT) / (2.0f * lenAB * lenBC), -1.0f, 1.0f);
    const f32 midDelta   = (std::acos(cosDesired) - std::acos(cosCurrent)) * cfg.weight;

    // Align start->end towards start->target
    const Vec3 dirAC = ac.Normalized();
    const Vec3 dirAT = at.Normalized();
    Vec3 swingAxis   = dirAC.Cross(dirAT);
    const f32 swingSin = swingAxis.Length();
    const f32 swingCos = std::clamp(dirAC.Dot(dirAT), -1.0f, 1.0f);
    const f32 swingAngle = std::atan2(swingSin, swingCos) * cfg.weight;

    if (swingSin > 1e-5f && std::abs(swingAngle) > 1e-5f) {
        MultiplyLocalJointRotation(local_pose, cfg.start_joint, Quat::FromAxisAngle(swingAxis, swingAngle));
    }
    if (std::abs(midDelta) > 1e-5f) {
        MultiplyLocalJointRotation(local_pose, cfg.mid_joint, Quat::FromAxisAngle(cfg.mid_axis, midDelta));
    }

    animator.ComputeModelMatricesFrom(cfg.start_joint);
    return true;
}

// Aim / Look-At IK solver for head, spine, or weapon aiming.
inline bool ApplyAimIK(AnimatorComponent& animator,
                       int32_t joint_idx,
                       const Vec3& target_model_space,
                       f32 weight = 1.0f,
                       const Vec3& forward_axis = Vec3(0.0f, 0.0f, 1.0f)) noexcept {
    const auto* skel = animator.GetSkeletonAsset();
    if (!skel || joint_idx < 0 || joint_idx >= skel->NumJoints() || weight <= 0.001f) return false;

    auto& model_mats = animator.GetModelMatrices();
    auto& local_pose = animator.GetBlendedLocalPose();

    const Vec3 jointPos = ExtractTranslation(model_mats[static_cast<size_t>(joint_idx)]);
    const Vec3 toTarget = (target_model_space - jointPos).Normalized();
    const Vec3 fwd      = forward_axis.Normalized();

    const Vec3 axis = fwd.Cross(toTarget);
    const f32 s     = axis.Length();
    const f32 c     = std::clamp(fwd.Dot(toTarget), -1.0f, 1.0f);
    if (s <= 1e-5f) return false;

    const f32 angle = std::atan2(s, c) * std::clamp(weight, 0.0f, 1.0f);
    MultiplyLocalJointRotation(local_pose, joint_idx, Quat::FromAxisAngle(axis, angle));
    animator.ComputeModelMatricesFrom(joint_idx);
    return true;
}

// Procedural spine pitch / weapon recoil override.
inline void ApplyProceduralSpineTilt(AnimatorComponent& animator, int32_t spine_joint, f32 radians_pitch) noexcept {
    if (spine_joint < 0) return;
    MultiplyLocalJointRotation(animator.GetBlendedLocalPose(), spine_joint, Quat::FromAxisAngle(Vec3(1.0f, 0.0f, 0.0f), radians_pitch));
    animator.ComputeModelMatricesFrom(spine_joint);
}

} // namespace StrataEngine::Anim
