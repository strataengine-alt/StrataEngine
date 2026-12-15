#pragma once

#include "Core/Types.hpp"
#include <memory>

namespace StrataEngine::Audio {

class LowPassFilter {
public:
    void Initialize(f32 sampleRate, f32 cutoff);
    void SetCutoff(f32 cutoff);
    void Reset() noexcept;

    f32 Process(f32 input) noexcept;
    void ProcessBlock(f32* samples, u32 count) noexcept;

private:
    void UpdateCoefficients();

    f32 sampleRate_ = 48000.0f;
    f32 cutoff_ = 5000.0f;
    f32 b0_ = 1.0f, b1_ = 0.0f, b2_ = 0.0f;
    f32 a0_ = 1.0f, a1_ = 0.0f, a2_ = 0.0f;
    f32 x1_ = 0.0f, x2_ = 0.0f, y1_ = 0.0f, y2_ = 0.0f;
};

class HighPassFilter {
public:
    void Initialize(f32 sampleRate, f32 cutoff);
    void SetCutoff(f32 cutoff);
    void Reset() noexcept;

    f32 Process(f32 input) noexcept;
    void ProcessBlock(f32* samples, u32 count) noexcept;

private:
    void UpdateCoefficients();

    f32 sampleRate_ = 48000.0f;
    f32 cutoff_ = 100.0f;
    f32 b0_ = 1.0f, b1_ = 0.0f, b2_ = 0.0f;
    f32 a0_ = 1.0f, a1_ = 0.0f, a2_ = 0.0f;
    f32 x1_ = 0.0f, x2_ = 0.0f, y1_ = 0.0f, y2_ = 0.0f;
};

class DspFilters {
public:
    DspFilters();
    ~DspFilters();

    void Initialize(f32 sampleRate) noexcept;
    void ProcessLowPass(f32* samples, u32 count, f32 cutoff) noexcept;
    void ProcessHighPass(f32* samples, u32 count, f32 cutoff) noexcept;
    void ProcessGain(f32* samples, u32 count, f32 gain) noexcept;
    void ProcessPanning(f32* left, f32* right, u32 count, f32 pan) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace StrataEngine::Audio
