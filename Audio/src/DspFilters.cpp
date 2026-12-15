#include "Audio/DspFilters.hpp"
#include <algorithm>
#include <cmath>

namespace StrataEngine::Audio {

void LowPassFilter::Initialize(f32 sampleRate, f32 cutoff) {
    sampleRate_ = std::max(8000.0f, sampleRate);
    SetCutoff(cutoff);
    Reset();
}

void LowPassFilter::SetCutoff(f32 cutoff) {
    cutoff_ = std::clamp(cutoff, 20.0f, sampleRate_ * 0.45f);
    UpdateCoefficients();
}

void LowPassFilter::Reset() noexcept {
    x1_ = x2_ = y1_ = y2_ = 0.0f;
}

void LowPassFilter::UpdateCoefficients() {
    f32 omega = 2.0f * 3.14159265f * cutoff_ / sampleRate_;
    f32 sinOmega = std::sin(omega);
    f32 cosOmega = std::cos(omega);
    f32 alpha = sinOmega / (2.0f * 0.70710678f);

    b0_ = (1.0f - cosOmega) * 0.5f;
    b1_ = 1.0f - cosOmega;
    b2_ = (1.0f - cosOmega) * 0.5f;
    a0_ = 1.0f + alpha;
    a1_ = -2.0f * cosOmega;
    a2_ = 1.0f - alpha;

    b0_ /= a0_; b1_ /= a0_; b2_ /= a0_;
    a1_ /= a0_; a2_ /= a0_;
}

f32 LowPassFilter::Process(f32 input) noexcept {
    f32 output = b0_ * input + b1_ * x1_ + b2_ * x2_ - a1_ * y1_ - a2_ * y2_;
    x2_ = x1_; x1_ = input;
    y2_ = y1_; y1_ = output;
    return output;
}

void LowPassFilter::ProcessBlock(f32* samples, u32 count) noexcept {
    for (u32 i = 0; i < count; ++i) {
        samples[i] = Process(samples[i]);
    }
}

void HighPassFilter::Initialize(f32 sampleRate, f32 cutoff) {
    sampleRate_ = std::max(8000.0f, sampleRate);
    SetCutoff(cutoff);
    Reset();
}

void HighPassFilter::SetCutoff(f32 cutoff) {
    cutoff_ = std::clamp(cutoff, 20.0f, sampleRate_ * 0.45f);
    UpdateCoefficients();
}

void HighPassFilter::Reset() noexcept {
    x1_ = x2_ = y1_ = y2_ = 0.0f;
}

void HighPassFilter::UpdateCoefficients() {
    f32 omega = 2.0f * 3.14159265f * cutoff_ / sampleRate_;
    f32 sinOmega = std::sin(omega);
    f32 cosOmega = std::cos(omega);
    f32 alpha = sinOmega / (2.0f * 0.70710678f);

    b0_ = (1.0f + cosOmega) * 0.5f;
    b1_ = -(1.0f + cosOmega);
    b2_ = (1.0f + cosOmega) * 0.5f;
    a0_ = 1.0f + alpha;
    a1_ = -2.0f * cosOmega;
    a2_ = 1.0f - alpha;

    b0_ /= a0_; b1_ /= a0_; b2_ /= a0_;
    a1_ /= a0_; a2_ /= a0_;
}

f32 HighPassFilter::Process(f32 input) noexcept {
    f32 output = b0_ * input + b1_ * x1_ + b2_ * x2_ - a1_ * y1_ - a2_ * y2_;
    x2_ = x1_; x1_ = input;
    y2_ = y1_; y1_ = output;
    return output;
}

void HighPassFilter::ProcessBlock(f32* samples, u32 count) noexcept {
    for (u32 i = 0; i < count; ++i) {
        samples[i] = Process(samples[i]);
    }
}

struct DspFilters::Impl {
    LowPassFilter lowPass;
    HighPassFilter highPass;
    f32 sampleRate = 48000.0f;
};

DspFilters::DspFilters() : impl_(std::make_unique<Impl>()) {}
DspFilters::~DspFilters() = default;

void DspFilters::Initialize(f32 sampleRate) noexcept {
    impl_->sampleRate = sampleRate;
    impl_->lowPass.Initialize(sampleRate, 5000.0f);
    impl_->highPass.Initialize(sampleRate, 100.0f);
}

void DspFilters::ProcessLowPass(f32* samples, u32 count, f32 cutoff) noexcept {
    impl_->lowPass.SetCutoff(cutoff);
    impl_->lowPass.ProcessBlock(samples, count);
}

void DspFilters::ProcessHighPass(f32* samples, u32 count, f32 cutoff) noexcept {
    impl_->highPass.SetCutoff(cutoff);
    impl_->highPass.ProcessBlock(samples, count);
}

void DspFilters::ProcessGain(f32* samples, u32 count, f32 gain) noexcept {
    for (u32 i = 0; i < count; ++i) {
        samples[i] *= gain;
    }
}

void DspFilters::ProcessPanning(f32* left, f32* right, u32 count, f32 pan) noexcept {
    f32 clampedPan = std::clamp(pan, -1.0f, 1.0f);
    f32 leftGain  = std::sqrt(0.5f * (1.0f - clampedPan));
    f32 rightGain = std::sqrt(0.5f * (1.0f + clampedPan));

    for (u32 i = 0; i < count; ++i) {
        left[i]  *= leftGain;
        right[i] *= rightGain;
    }
}

} // namespace StrataEngine::Audio
