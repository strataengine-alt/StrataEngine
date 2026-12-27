#pragma once

#include "Core/Math.hpp"
#include "Core/Types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(__has_include)
    #if __has_include(<ozz/animation/runtime/skeleton.h>)
        #define STRATA_HAS_OZZ_ANIMATION 1
        #include <ozz/animation/runtime/skeleton.h>
        #include <ozz/animation/runtime/animation.h>
        #include <ozz/base/memory/unique_ptr.h>
    #endif
#endif

namespace StrataEngine::Anim {

struct Quat {
    f32 x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;

    static Quat Identity() noexcept { return {0.0f, 0.0f, 0.0f, 1.0f}; }

    static Quat Normalize(const Quat& q) noexcept {
        const f32 len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        if (len <= 1e-8f) return Identity();
        const f32 inv = 1.0f / len;
        return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
    }

    static Quat Mul(const Quat& a, const Quat& b) noexcept {
        return {
            a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
        };
    }

    static Quat FromAxisAngle(const Vec3& axis, f32 radians) noexcept {
        const f32 len = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
        if (len <= 1e-8f) return Identity();
        const f32 half = radians * 0.5f;
        const f32 s = std::sin(half) / len;
        return {axis.x * s, axis.y * s, axis.z * s, std::cos(half)};
    }

    static Quat Nlerp(const Quat& a, const Quat& b, f32 t) noexcept {
        const f32 dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
        const f32 sign = (dot < 0.0f) ? -1.0f : 1.0f;
        const f32 invT = 1.0f - t;
        return Normalize({
            a.x * invT + b.x * sign * t,
            a.y * invT + b.y * sign * t,
            a.z * invT + b.z * sign * t,
            a.w * invT + b.w * sign * t
        });
    }
};

struct JointTransform {
    Vec3 translation = Vec3(0.0f, 0.0f, 0.0f);
    Quat rotation    = Quat::Identity();
    Vec3 scale       = Vec3(1.0f, 1.0f, 1.0f);

    static JointTransform Identity() noexcept { return {}; }

    static Mat4 ToMat4(const JointTransform& t) noexcept {
        const Quat q = Quat::Normalize(t.rotation);
        const f32 xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        const f32 xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        const f32 wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;

        Mat4 m = Mat4::Identity();
        m.m[0]  = (1.0f - 2.0f * (yy + zz)) * t.scale.x;
        m.m[1]  = (2.0f * (xy + wz))        * t.scale.x;
        m.m[2]  = (2.0f * (xz - wy))        * t.scale.x;
        m.m[3]  = 0.0f;

        m.m[4]  = (2.0f * (xy - wz))        * t.scale.y;
        m.m[5]  = (1.0f - 2.0f * (xx + zz)) * t.scale.y;
        m.m[6]  = (2.0f * (yz + wx))        * t.scale.y;
        m.m[7]  = 0.0f;

        m.m[8]  = (2.0f * (xz + wy))        * t.scale.z;
        m.m[9]  = (2.0f * (yz - wx))        * t.scale.z;
        m.m[10] = (1.0f - 2.0f * (xx + yy)) * t.scale.z;
        m.m[11] = 0.0f;

        m.m[12] = t.translation.x;
        m.m[13] = t.translation.y;
        m.m[14] = t.translation.z;
        m.m[15] = 1.0f;
        return m;
    }
};

struct BoneSocket {
    std::string name;
    int32_t     joint_index  = -1;
    Mat4        local_offset = Mat4::Identity();
};

struct SkeletonAsset {
    std::vector<std::string>             joint_names;
    std::vector<int32_t>                 joint_parents; // -1 for root; depth-first order (parent < child)
    std::vector<JointTransform>          rest_pose;
    std::vector<Mat4>                    inverse_bind_matrices;
    std::unordered_map<std::string, int32_t>    joint_name_to_index;
    std::unordered_map<std::string, BoneSocket> sockets;

#if defined(STRATA_HAS_OZZ_ANIMATION)
    ozz::unique_ptr<ozz::animation::Skeleton> ozz_skeleton;
#endif

    int32_t NumJoints() const noexcept { return static_cast<int32_t>(joint_names.size()); }

    int32_t FindJoint(const std::string& name) const noexcept {
        auto it = joint_name_to_index.find(name);
        return (it != joint_name_to_index.end()) ? it->second : -1;
    }

    void RegisterSocket(const std::string& socket_name,
                        const std::string& bone_name,
                        const Mat4& local_offset = Mat4::Identity()) {
        const int32_t idx = FindJoint(bone_name);
        if (idx >= 0) {
            sockets[socket_name] = BoneSocket{socket_name, idx, local_offset};
        }
    }

    void BuildNameLookup() {
        joint_name_to_index.clear();
        for (int32_t i = 0; i < NumJoints(); ++i) {
            joint_name_to_index[joint_names[static_cast<size_t>(i)]] = i;
        }
    }
};

// Per-bone weight mask [0..1] for layered animation blending.
struct BoneMask {
    std::string      name;
    std::vector<f32> joint_weights;

    void Initialize(const SkeletonAsset& skeleton, f32 default_weight = 0.0f) {
        joint_weights.assign(static_cast<size_t>(std::max(0, skeleton.NumJoints())), default_weight);
    }

    void SetJointWeight(const SkeletonAsset& skeleton, int32_t joint_idx, f32 weight, bool recursive = true) {
        const int32_t n = skeleton.NumJoints();
        if (joint_idx < 0 || joint_idx >= n) return;
        if (static_cast<int32_t>(joint_weights.size()) < n) Initialize(skeleton, 0.0f);

        joint_weights[static_cast<size_t>(joint_idx)] = std::clamp(weight, 0.0f, 1.0f);
        if (recursive) {
            std::vector<bool> affected(static_cast<size_t>(n), false);
            affected[static_cast<size_t>(joint_idx)] = true;
            for (int32_t i = joint_idx + 1; i < n; ++i) {
                const int32_t p = skeleton.joint_parents[static_cast<size_t>(i)];
                if (p >= 0 && affected[static_cast<size_t>(p)]) {
                    affected[static_cast<size_t>(i)] = true;
                    joint_weights[static_cast<size_t>(i)] = std::clamp(weight, 0.0f, 1.0f);
                }
            }
        }
    }
};

struct JointKeyframe {
    f32            time = 0.0f;
    JointTransform transform{};
};

struct JointTrack {
    std::vector<JointKeyframe> keys;

    JointTransform Sample(f32 timeSec, const JointTransform& fallback) const noexcept {
        if (keys.empty()) return fallback;
        if (keys.size() == 1 || timeSec <= keys.front().time) return keys.front().transform;
        if (timeSec >= keys.back().time) return keys.back().transform;

        for (size_t i = 0; i + 1 < keys.size(); ++i) {
            if (timeSec >= keys[i].time && timeSec <= keys[i + 1].time) {
                const f32 span = std::max(keys[i + 1].time - keys[i].time, 1e-6f);
                const f32 alpha = std::clamp((timeSec - keys[i].time) / span, 0.0f, 1.0f);
                JointTransform out{};
                out.translation = keys[i].transform.translation * (1.0f - alpha) + keys[i + 1].transform.translation * alpha;
                out.scale       = keys[i].transform.scale       * (1.0f - alpha) + keys[i + 1].transform.scale       * alpha;
                out.rotation    = Quat::Nlerp(keys[i].transform.rotation, keys[i + 1].transform.rotation, alpha);
                return out;
            }
        }
        return keys.back().transform;
    }
};

struct AnimationClipAsset {
    std::string             name;
    f32                     duration = 0.0f;
    bool                    looping  = true;
    int32_t                 root_motion_joint = 0;
    std::vector<JointTrack> tracks; // Indexed by skeleton joint index

#if defined(STRATA_HAS_OZZ_ANIMATION)
    ozz::unique_ptr<ozz::animation::Animation> ozz_animation;
#endif
};

} // namespace StrataEngine::Anim
