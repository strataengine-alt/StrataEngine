#pragma once

#include "Core/Anim/SkeletonAsset.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace StrataEngine::Anim {

struct AnimLayerState {
    const AnimationClipAsset* clip = nullptr;
    const BoneMask*           mask = nullptr; // nullptr = full body
    f32                       time_ratio     = 0.0f; // [0..1]
    f32                       playback_speed = 1.0f;
    f32                       weight         = 1.0f;
    bool                      additive       = false;

    std::vector<JointTransform> local_pose;
};

struct CrossFadeTransition {
    const AnimationClipAsset* target_clip = nullptr;
    f32                       duration    = 0.25f;
    f32                       elapsed     = 0.0f;
    bool                      active      = false;
};

struct BlendSpace1DSample {
    f32                       param = 0.0f; // e.g., 0.0=Idle, 0.5=Walk, 1.0=Run
    const AnimationClipAsset* clip  = nullptr;
};

// Inertialization state (GDC 2018 Gears of War): zero double-sampling cost smooth quintic transition.
struct InertializationState {
    bool                        active   = false;
    f32                         duration = 0.20f;
    f32                         elapsed  = 0.0f;
    std::vector<JointTransform> prev_pose;
};

// Zero per-frame heap allocation skeletal animator with layered blending, masks, cross-fade & root motion.
class AnimatorComponent {
public:
    static constexpr size_t MAX_LAYERS = 4;

    void Initialize(const SkeletonAsset* skeleton_asset) {
        skeleton_asset_ = skeleton_asset;
        if (!skeleton_asset_) return;
        const size_t n = static_cast<size_t>(std::max(0, skeleton_asset_->NumJoints()));

        blended_local_pose_.assign(n, JointTransform::Identity());
        model_matrices_.assign(n, Mat4::Identity());

        for (auto& layer : layers_) {
            layer.local_pose.assign(n, JointTransform::Identity());
            layer.weight = 0.0f;
            layer.clip   = nullptr;
        }
        layers_[0].weight = 1.0f;
        prev_root_pos_ = Vec3(0.0f, 0.0f, 0.0f);
        root_motion_delta_ = Vec3(0.0f, 0.0f, 0.0f);
    }

    void Play(size_t layer_idx, const AnimationClipAsset* clip, f32 speed = 1.0f) noexcept {
        if (layer_idx >= MAX_LAYERS || !clip) return;
        auto& layer = layers_[layer_idx];
        layer.clip           = clip;
        layer.time_ratio     = 0.0f;
        layer.playback_speed = speed;
        layer.weight         = 1.0f;
    }

    void CrossFadeTo(const AnimationClipAsset* target_clip, f32 duration = 0.2f) noexcept {
        if (!target_clip || target_clip == layers_[0].clip) return;
        layers_[1].clip       = target_clip;
        layers_[1].time_ratio = 0.0f;
        layers_[1].weight     = 0.0f;
        layers_[1].mask       = nullptr;
        layers_[1].additive   = false;

        transition_.target_clip = target_clip;
        transition_.duration    = std::max(duration, 0.001f);
        transition_.elapsed     = 0.0f;
        transition_.active      = true;
    }

    // Instantaneous zero-double-sample transition using quintic polynomial decay (Inertialization).
    void InertializeTo(const AnimationClipAsset* target_clip, f32 duration = 0.18f, f32 speed = 1.0f) noexcept {
        if (!target_clip || target_clip == layers_[0].clip) return;
        inertial_.prev_pose = blended_local_pose_;
        inertial_.duration  = std::max(duration, 0.01f);
        inertial_.elapsed   = 0.0f;
        inertial_.active    = !inertial_.prev_pose.empty();

        transition_.active       = false;
        layers_[1].clip          = nullptr;
        layers_[1].weight        = 0.0f;
        layers_[0].clip          = target_clip;
        layers_[0].time_ratio    = 0.0f;
        layers_[0].playback_speed = speed;
        layers_[0].weight        = 1.0f;
    }

    // 1D Blend Space (e.g. Idle -> Walk -> Run driven by normalized speed).
    void SetBlendSpace1D(f32 param, const std::vector<BlendSpace1DSample>& sortedSamples) noexcept {
        if (sortedSamples.empty()) return;
        if (sortedSamples.size() == 1 || param <= sortedSamples.front().param) {
            layers_[0].clip   = sortedSamples.front().clip;
            layers_[0].weight = 1.0f;
            layers_[1].clip   = nullptr;
            layers_[1].weight = 0.0f;
            return;
        }
        if (param >= sortedSamples.back().param) {
            layers_[0].clip   = sortedSamples.back().clip;
            layers_[0].weight = 1.0f;
            layers_[1].clip   = nullptr;
            layers_[1].weight = 0.0f;
            return;
        }
        for (size_t i = 0; i + 1 < sortedSamples.size(); ++i) {
            const auto& a = sortedSamples[i];
            const auto& b = sortedSamples[i + 1];
            if (param >= a.param && param <= b.param) {
                const f32 span = std::max(b.param - a.param, 1e-5f);
                const f32 alpha = std::clamp((param - a.param) / span, 0.0f, 1.0f);
                layers_[0].clip   = a.clip;
                layers_[0].weight = 1.0f - alpha;
                layers_[1].clip   = b.clip;
                layers_[1].weight = alpha;
                layers_[1].mask   = nullptr;
                layers_[1].additive = false;
                transition_.active = false;
                return;
            }
        }
    }

    void SetLayerMask(size_t layer_idx, const BoneMask* mask, f32 weight, bool additive = false) noexcept {
        if (layer_idx >= MAX_LAYERS) return;
        layers_[layer_idx].mask     = mask;
        layers_[layer_idx].weight   = std::clamp(weight, 0.0f, 1.0f);
        layers_[layer_idx].additive = additive;
    }

    void Update(f32 dt) noexcept {
        if (!skeleton_asset_) return;
        const size_t n = static_cast<size_t>(std::max(0, skeleton_asset_->NumJoints()));
        if (n == 0) return;

        // 1. Update Cross-Fade (Layer 0 -> Layer 1)
        if (transition_.active) {
            transition_.elapsed += dt;
            const f32 alpha = std::clamp(transition_.elapsed / transition_.duration, 0.0f, 1.0f);
            layers_[0].weight = 1.0f - alpha;
            layers_[1].weight = alpha;

            if (alpha >= 1.0f) {
                layers_[0].clip       = layers_[1].clip;
                layers_[0].time_ratio = layers_[1].time_ratio;
                layers_[0].weight     = 1.0f;
                layers_[1].clip       = nullptr;
                layers_[1].weight     = 0.0f;
                transition_.active    = false;
            }
        }

        // 2. Sample active layers
        for (size_t l = 0; l < MAX_LAYERS; ++l) {
            auto& layer = layers_[l];
            if (!layer.clip || layer.weight <= 0.0001f) continue;

            const f32 prevRatio = layer.time_ratio;
            AdvanceLayerTime(layer, dt);

            const f32 sampleTime = layer.time_ratio * layer.clip->duration;
            for (size_t j = 0; j < n; ++j) {
                const JointTransform& rest = (j < skeleton_asset_->rest_pose.size())
                    ? skeleton_asset_->rest_pose[j] : JointTransform::Identity();
                if (j < layer.clip->tracks.size()) {
                    layer.local_pose[j] = layer.clip->tracks[j].Sample(sampleTime, rest);
                } else {
                    layer.local_pose[j] = rest;
                }
            }

            if (l == 0) {
                ExtractRootMotion(layer, prevRatio);
            }
        }

        // 3. Blend base layers + additive layers
        for (size_t j = 0; j < n; ++j) {
            const JointTransform& rest = (j < skeleton_asset_->rest_pose.size())
                ? skeleton_asset_->rest_pose[j] : JointTransform::Identity();

            JointTransform accum = rest;
            f32 totalWeight = 0.0f;

            for (size_t l = 0; l < MAX_LAYERS; ++l) {
                const auto& layer = layers_[l];
                if (!layer.clip || layer.additive || layer.weight <= 0.0001f) continue;

                const f32 maskW = (layer.mask && j < layer.mask->joint_weights.size())
                    ? layer.mask->joint_weights[j] : 1.0f;
                const f32 w = layer.weight * maskW;
                if (w <= 0.0001f) continue;

                if (totalWeight <= 0.0001f) {
                    accum = layer.local_pose[j];
                    totalWeight = w;
                } else {
                    const f32 blendAlpha = w / (totalWeight + w);
                    accum.translation = accum.translation * (1.0f - blendAlpha) + layer.local_pose[j].translation * blendAlpha;
                    accum.scale       = accum.scale       * (1.0f - blendAlpha) + layer.local_pose[j].scale       * blendAlpha;
                    accum.rotation    = Quat::Nlerp(accum.rotation, layer.local_pose[j].rotation, blendAlpha);
                    totalWeight += w;
                }
            }

            // Additive layers
            for (size_t l = 0; l < MAX_LAYERS; ++l) {
                const auto& layer = layers_[l];
                if (!layer.clip || !layer.additive || layer.weight <= 0.0001f) continue;

                const f32 maskW = (layer.mask && j < layer.mask->joint_weights.size())
                    ? layer.mask->joint_weights[j] : 1.0f;
                const f32 w = layer.weight * maskW;
                if (w <= 0.0001f) continue;

                accum.translation = accum.translation + layer.local_pose[j].translation * w;
                const Quat addRot = Quat::Nlerp(Quat::Identity(), layer.local_pose[j].rotation, w);
                accum.rotation    = Quat::Normalize(Quat::Mul(addRot, accum.rotation));
            }

            blended_local_pose_[j] = accum;
        }

        // 3b. Apply Inertialization quintic polynomial decay (1 - 10t^3 + 15t^4 - 6t^5)
        if (inertial_.active && inertial_.prev_pose.size() == n) {
            inertial_.elapsed += dt;
            const f32 t = std::clamp(inertial_.elapsed / inertial_.duration, 0.0f, 1.0f);
            const f32 t3 = t * t * t;
            const f32 decay = std::clamp(1.0f - (10.0f * t3 - 15.0f * t3 * t + 6.0f * t3 * t * t), 0.0f, 1.0f);
            if (t >= 1.0f || decay <= 0.0001f) {
                inertial_.active = false;
            } else {
                for (size_t j = 0; j < n; ++j) {
                    const auto& prev = inertial_.prev_pose[j];
                    auto& cur = blended_local_pose_[j];
                    cur.translation = cur.translation * (1.0f - decay) + prev.translation * decay;
                    cur.scale       = cur.scale       * (1.0f - decay) + prev.scale       * decay;
                    cur.rotation    = Quat::Nlerp(cur.rotation, prev.rotation, decay);
                }
            }
        }

        // 4. Local-to-Model (depth-first order: parent < child)
        ComputeModelMatricesFrom(0);
    }

    void ComputeModelMatricesFrom(int32_t startJoint) noexcept {
        if (!skeleton_asset_) return;
        const int32_t n = skeleton_asset_->NumJoints();
        const int32_t begin = std::max(0, startJoint);
        for (int32_t i = begin; i < n; ++i) {
            const Mat4 localM = JointTransform::ToMat4(blended_local_pose_[static_cast<size_t>(i)]);
            const int32_t parent = skeleton_asset_->joint_parents[static_cast<size_t>(i)];
            if (parent >= 0 && parent < n) {
                model_matrices_[static_cast<size_t>(i)] = model_matrices_[static_cast<size_t>(parent)] * localM;
            } else {
                model_matrices_[static_cast<size_t>(i)] = localM;
            }
        }
    }

    std::vector<JointTransform>& GetBlendedLocalPose() noexcept { return blended_local_pose_; }
    std::vector<Mat4>&           GetModelMatrices() noexcept    { return model_matrices_; }
    const std::vector<Mat4>&     GetModelMatrices() const noexcept { return model_matrices_; }
    const SkeletonAsset*         GetSkeletonAsset() const noexcept { return skeleton_asset_; }
    Vec3                         GetRootMotionDelta() const noexcept { return root_motion_delta_; }

    Mat4 GetSocketWorldMatrix(const std::string& socket_name, const Mat4& entity_world_matrix) const noexcept {
        if (!skeleton_asset_) return entity_world_matrix;
        auto it = skeleton_asset_->sockets.find(socket_name);
        if (it == skeleton_asset_->sockets.end()) return entity_world_matrix;
        const BoneSocket& sock = it->second;
        if (sock.joint_index < 0 || static_cast<size_t>(sock.joint_index) >= model_matrices_.size()) {
            return entity_world_matrix;
        }
        return entity_world_matrix * model_matrices_[static_cast<size_t>(sock.joint_index)] * sock.local_offset;
    }

private:
    void AdvanceLayerTime(AnimLayerState& layer, f32 dt) noexcept {
        if (!layer.clip || layer.clip->duration <= 0.0f) return;
        const f32 next = layer.time_ratio + (dt * layer.playback_speed) / layer.clip->duration;
        layer.time_ratio = layer.clip->looping ? (next - std::floor(next)) : std::clamp(next, 0.0f, 1.0f);
    }

    void ExtractRootMotion(const AnimLayerState& base_layer, f32 prev_ratio) noexcept {
        if (!base_layer.clip) return;
        const int32_t rmJoint = base_layer.clip->root_motion_joint;
        if (rmJoint < 0 || static_cast<size_t>(rmJoint) >= base_layer.local_pose.size()) {
            root_motion_delta_ = Vec3(0.0f, 0.0f, 0.0f);
            return;
        }
        const Vec3 t = base_layer.local_pose[static_cast<size_t>(rmJoint)].translation;
        const Vec3 currentRoot(t.x, 0.0f, t.z);
        if (base_layer.time_ratio < prev_ratio) {
            root_motion_delta_ = Vec3(0.0f, 0.0f, 0.0f);
        } else {
            root_motion_delta_ = currentRoot - prev_root_pos_;
        }
        prev_root_pos_ = currentRoot;
    }

    const SkeletonAsset*        skeleton_asset_ = nullptr;
    AnimLayerState              layers_[MAX_LAYERS];
    CrossFadeTransition         transition_;
    InertializationState        inertial_;
    std::vector<JointTransform> blended_local_pose_;
    std::vector<Mat4>           model_matrices_;
    Vec3                        prev_root_pos_     = Vec3(0.0f, 0.0f, 0.0f);
    Vec3                        root_motion_delta_ = Vec3(0.0f, 0.0f, 0.0f);
};

} // namespace StrataEngine::Anim
