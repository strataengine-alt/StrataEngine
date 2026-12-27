#pragma once

#include "Core/Types.hpp"
#include <cstring>
#include <vector>

#if defined(STRATA_HAS_OZZ) && STRATA_HAS_OZZ
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/containers/vector.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/soa_transform.h>
#include <ozz/base/span.h>
#endif

namespace StrataEngine::Anim {

// Native ozz-animation SIMD runtime evaluator (MIT).
// Evaluates compressed ozz skeletons/clips in SoA SIMD and writes column-major Mat4 palettes
// directly ready for Renderer::GlobalSkinningBuffer -> Shaders/SkinnedMesh.hlsl.
class OzzRuntimeEvaluator {
public:
#if defined(STRATA_HAS_OZZ) && STRATA_HAS_OZZ
    bool EvaluateClip(
        const ozz::animation::Skeleton& skeleton,
        const ozz::animation::Animation& animation,
        f32 timeRatio,
        std::vector<Mat4>& outModelMatrices)
    {
        const int numSoaJoints = skeleton.num_soa_joints();
        const int numJoints    = skeleton.num_joints();
        if (numJoints <= 0) return false;

        if (static_cast<int>(locals_.size()) != numSoaJoints) {
            locals_.resize(static_cast<size_t>(numSoaJoints));
        }
        if (static_cast<int>(models_.size()) != numJoints) {
            models_.resize(static_cast<size_t>(numJoints));
        }
        cache_.Resize(numJoints);

        ozz::animation::SamplingJob sampleJob;
        sampleJob.animation = &animation;
        sampleJob.context   = &cache_;
        sampleJob.ratio     = timeRatio;
        sampleJob.output    = ozz::make_span(locals_);
        if (!sampleJob.Run()) return false;

        ozz::animation::LocalToModelJob ltmJob;
        ltmJob.skeleton = &skeleton;
        ltmJob.input    = ozz::make_span(locals_);
        ltmJob.output   = ozz::make_span(models_);
        if (!ltmJob.Run()) return false;

        outModelMatrices.resize(static_cast<size_t>(numJoints));
        for (int i = 0; i < numJoints; ++i) {
            float m[16];
            ozz::math::StorePtrU(models_[static_cast<size_t>(i)].cols[0], m + 0);
            ozz::math::StorePtrU(models_[static_cast<size_t>(i)].cols[1], m + 4);
            ozz::math::StorePtrU(models_[static_cast<size_t>(i)].cols[2], m + 8);
            ozz::math::StorePtrU(models_[static_cast<size_t>(i)].cols[3], m + 12);
            std::memcpy(outModelMatrices[static_cast<size_t>(i)].m, m, sizeof(m));
        }
        return true;
    }

private:
    ozz::animation::SamplingJob::Context cache_;
    ozz::vector<ozz::math::SoaTransform> locals_;
    ozz::vector<ozz::math::Float4x4>     models_;
#else
public:
    static constexpr bool kAvailable = false;
#endif
};

} // namespace StrataEngine::Anim
