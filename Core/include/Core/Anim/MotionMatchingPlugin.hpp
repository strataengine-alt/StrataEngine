#pragma once

#include "Core/Anim/AnimatorComponent.hpp"
#include "Core/PluginSystem.hpp"
#include "Core/Types.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace StrataEngine::Core::Anim {

// Compact pose + future-trajectory feature vector for real-time Motion Matching (GDC 2016/2018 style).
struct MotionFeatureFrame {
    u32 clipIndex = 0;
    f32 clipTime  = 0.0f;

    // Predicted root-space future trajectory offsets at +0.2s, +0.4s, +0.6s
    Vec2 trajPos20{};
    Vec2 trajPos40{};
    Vec2 trajPos60{};
    Vec2 trajDir60{ 0.0f, 1.0f };

    // Local root speed & turn rate for fast pruning
    f32 speed    = 0.0f;
    f32 turnRate = 0.0f;
};

struct MotionMatchingQuery {
    Vec2 desiredVelXZ{};
    Vec2 desiredFacingXZ{ 0.0f, 1.0f };
    f32  currentSpeed    = 0.0f;
    f32  currentTurnRate = 0.0f;
};

struct MotionMatchingResult {
    u32  bestClipIndex    = 0;
    f32  bestClipTime     = 0.0f;
    f32  bestCost         = 0.0f;
    f32  inertializeTime  = 0.18f;
    bool switched         = false;
};

class MotionMatchingDatabase {
public:
    void Clear() noexcept { frames_.clear(); }
    size_t Size() const noexcept { return frames_.size(); }

    void AddFrame(const MotionFeatureFrame& f) { frames_.push_back(f); }

    // Builds a procedural locomotion database (Idle, Walk, Run, Sprint, Turn) for immediate out-of-the-box testing.
    void BuildDefaultLocomotionDatabase(u32 idleClip = 0, u32 walkClip = 1, u32 runClip = 2) {
        Clear();
        auto addClipSamples = [&](u32 clipIdx, f32 duration, f32 speed, f32 turnRate) {
            constexpr int kSamples = 16;
            for (int i = 0; i < kSamples; ++i) {
                MotionFeatureFrame f{};
                f.clipIndex = clipIdx;
                f.clipTime  = (duration * static_cast<f32>(i)) / static_cast<f32>(kSamples);
                f.speed     = speed;
                f.turnRate  = turnRate;
                f.trajPos20 = Vec2(0.0f, speed * 0.2f);
                f.trajPos40 = Vec2(0.0f, speed * 0.4f);
                f.trajPos60 = Vec2(0.0f, speed * 0.6f);
                f.trajDir60 = Vec2(std::sin(turnRate * 0.6f), std::cos(turnRate * 0.6f));
                frames_.push_back(f);
            }
        };
        addClipSamples(idleClip, 1.5f, 0.0f, 0.0f);
        addClipSamples(walkClip, 1.0f, 2.2f, 0.0f);
        addClipSamples(runClip,  0.75f, 5.5f, 0.0f);
    }

    MotionMatchingResult Search(const MotionMatchingQuery& q,
                                u32 currentClipIndex,
                                f32 currentClipTime,
                                f32 continuationBias = 0.85f) const noexcept {
        MotionMatchingResult out{};
        out.bestClipIndex = currentClipIndex;
        out.bestClipTime  = currentClipTime;

        if (!PluginManager::Get().IsEnabled("motion_matching") || frames_.empty()) {
            return out;
        }

        const f32 desiredSpeed = std::sqrt(q.desiredVelXZ.x * q.desiredVelXZ.x + q.desiredVelXZ.y * q.desiredVelXZ.y);
        const Vec2 qPos20(0.0f, desiredSpeed * 0.2f);
        const Vec2 qPos40(0.0f, desiredSpeed * 0.4f);
        const Vec2 qPos60(0.0f, desiredSpeed * 0.6f);

        auto distSq2 = [](const Vec2& a, const Vec2& b) noexcept -> f32 {
            const f32 dx = a.x - b.x;
            const f32 dy = a.y - b.y;
            return dx * dx + dy * dy;
        };

        f32 bestCost = std::numeric_limits<f32>::max();
        const MotionFeatureFrame* bestFrame = nullptr;

        for (const auto& f : frames_) {
            f32 cost = 0.0f;
            cost += 1.5f * distSq2(f.trajPos20, qPos20);
            cost += 1.2f * distSq2(f.trajPos40, qPos40);
            cost += 1.0f * distSq2(f.trajPos60, qPos60);
            const f32 dSpeed = f.speed - desiredSpeed;
            cost += 2.0f * dSpeed * dSpeed;
            const f32 dTurn = f.turnRate - q.currentTurnRate;
            cost += 0.5f * dTurn * dTurn;

            // Favor continuing the current clip to prevent micro-thrashing
            if (f.clipIndex == currentClipIndex && std::abs(f.clipTime - currentClipTime) < 0.25f) {
                cost *= continuationBias;
            }

            if (cost < bestCost) {
                bestCost  = cost;
                bestFrame = &f;
            }
        }

        if (bestFrame) {
            out.bestClipIndex = bestFrame->clipIndex;
            out.bestClipTime  = bestFrame->clipTime;
            out.bestCost      = bestCost;
            out.switched      = (bestFrame->clipIndex != currentClipIndex);
        }
        return out;
    }

    // Direct bridge to AnimatorComponent::InertializeTo (GDC 2018 quintic pop-free transition).
    MotionMatchingResult ApplyToAnimator(
        StrataEngine::Anim::AnimatorComponent& animator,
        const std::vector<const StrataEngine::Anim::AnimationClipAsset*>& clips,
        const MotionMatchingQuery& q,
        u32& ioCurrentClipIndex,
        f32& ioCurrentClipTime,
        f32 dt) const noexcept
    {
        MotionMatchingResult res = Search(q, ioCurrentClipIndex, ioCurrentClipTime);
        if (res.switched && res.bestClipIndex < clips.size() && clips[res.bestClipIndex] != nullptr) {
            animator.InertializeTo(clips[res.bestClipIndex], res.inertializeTime, 1.0f);
            ioCurrentClipIndex = res.bestClipIndex;
            ioCurrentClipTime  = res.bestClipTime;
        } else {
            ioCurrentClipTime += std::max(0.0f, dt);
        }
        return res;
    }

private:
    std::vector<MotionFeatureFrame> frames_;
};

} // namespace StrataEngine::Core::Anim
