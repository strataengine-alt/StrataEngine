#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace StrataEngine::Audio {

struct AudioBusSettings {
    f32 masterVolume   = 0.85f;
    f32 sfxVolume      = 1.00f;
    f32 ambienceVolume = 0.70f;
    f32 uiVolume       = 0.90f;
    bool muted         = false;

    // Reverb Procedural (Schroeder / Freeverb params)
    bool reverbEnabled = true;
    f32  reverbWetMix  = 0.25f;
    f32  reverbRoomSize = 0.65f;
    f32  reverbDamping  = 0.45f;

    // Espacialización 3D
    f32 minDistance    = 1.5f;
    f32 maxDistance    = 28.0f;
    f32 rolloffFactor  = 1.25f;
    f32 airAbsorption  = 0.35f; // Filtro pasa-bajos por distancia
};

struct SpatialVoiceTelemetry {
    entt::entity entity = entt::null;
    std::string  name;
    f32 distance        = 0.0f;
    f32 attenuation     = 1.0f;
    f32 pan             = 0.0f;  // -1.0 (L) a +1.0 (R)
    f32 lowPassCutoffHz = 20000.0f;
    f32 effectiveGainL  = 0.0f;
    f32 effectiveGainR  = 0.0f;
    bool isPlaying      = false;
};

class AudioDSPSystem {
public:
    static AudioDSPSystem& Get() noexcept {
        static AudioDSPSystem instance;
        return instance;
    }

    AudioBusSettings& GetSettings() noexcept { return settings_; }
    const AudioBusSettings& GetSettings() const noexcept { return settings_; }

    void UpdateListener(const Vec3& pos, const Vec3& forward, const Vec3& right) noexcept {
        listenerPos_     = pos;
        listenerForward_ = forward.Normalized();
        listenerRight_   = right.Normalized();
    }

    void EvaluateScene(entt::registry* reg, f32 dt) noexcept {
        voices_.clear();
        masterMeterL_ = 0.0f;
        masterMeterR_ = 0.0f;
        simPhase_ += dt;

        if (!reg) return;

        const f32 masterGain = settings_.muted ? 0.0f : settings_.masterVolume;

        for (auto [entity, tr, aud] : reg->view<TransformComponent, AudioSourceComponent>().each()) {
            if (auto* tag = reg->try_get<TagComponent>(entity); tag && !tag->visible) continue;

            Mat4 world = ComputeEntityWorldMatrix(*reg, entity);
            Vec3 srcPos(world.m[12], world.m[13], world.m[14]);

            Vec3 toSrc = srcPos - listenerPos_;
            f32 dist   = toSrc.Length();
            Vec3 dir   = (dist > 1e-4f) ? (toSrc * (1.0f / dist)) : Vec3(0.0f, 0.0f, -1.0f);

            f32 atten = 1.0f;
            f32 pan   = 0.0f;
            f32 cutoffHz = 20000.0f;

            if (aud.spatial3D) {
                f32 clampedDist = std::clamp(dist, settings_.minDistance, settings_.maxDistance);
                f32 denom = settings_.minDistance + settings_.rolloffFactor * (clampedDist - settings_.minDistance);
                atten = (denom > 1e-4f) ? (settings_.minDistance / denom) : 1.0f;
                if (dist >= settings_.maxDistance) atten = 0.0f;

                pan = Clamp(dir.Dot(listenerRight_), -1.0f, 1.0f);

                // Atenuación de agudos por distancia (air absorption)
                f32 distRatio = Clamp((dist - settings_.minDistance) / std::max(settings_.maxDistance - settings_.minDistance, 1.0f), 0.0f, 1.0f);
                cutoffHz = 20000.0f * (1.0f - distRatio * settings_.airAbsorption * 0.85f);
                cutoffHz = std::clamp(cutoffHz, 800.0f, 20000.0f);
            }

            // Ley de paneo de potencia constante (constant-power panning)
            f32 angle = (pan + 1.0f) * 0.25f * 3.14159265f;
            f32 gainL = std::cos(angle);
            f32 gainR = std::sin(angle);

            f32 activeMod = aud.isPlaying ? (0.65f + 0.35f * std::abs(std::sin(simPhase_ * 4.2f * aud.pitch + static_cast<f32>(static_cast<u32>(entity))))) : 0.0f;
            f32 finalGain = aud.volume * settings_.sfxVolume * masterGain * atten * activeMod;

            SpatialVoiceTelemetry vt{};
            vt.entity          = entity;
            vt.name            = reg->all_of<TagComponent>(entity) ? reg->get<TagComponent>(entity).name : "AudioSource";
            vt.distance        = dist;
            vt.attenuation     = atten;
            vt.pan             = pan;
            vt.lowPassCutoffHz = cutoffHz;
            vt.effectiveGainL  = finalGain * gainL;
            vt.effectiveGainR  = finalGain * gainR;
            vt.isPlaying       = aud.isPlaying;
            voices_.push_back(vt);

            masterMeterL_ = std::min(1.0f, masterMeterL_ + vt.effectiveGainL);
            masterMeterR_ = std::min(1.0f, masterMeterR_ + vt.effectiveGainR);
        }

        // Contribución de Reverb procedural al bus maestro
        if (settings_.reverbEnabled && !settings_.muted && (masterMeterL_ > 0.01f || masterMeterR_ > 0.01f)) {
            f32 tail = settings_.reverbWetMix * settings_.reverbRoomSize * 0.35f;
            masterMeterL_ = std::min(1.0f, masterMeterL_ + tail * masterMeterR_);
            masterMeterR_ = std::min(1.0f, masterMeterR_ + tail * masterMeterL_);
        }
    }

    const std::vector<SpatialVoiceTelemetry>& GetVoices() const noexcept { return voices_; }
    f32 GetMasterMeterL() const noexcept { return masterMeterL_; }
    f32 GetMasterMeterR() const noexcept { return masterMeterR_; }

private:
    AudioBusSettings settings_{};
    Vec3 listenerPos_     = Vec3(0.0f, 3.0f, 7.0f);
    Vec3 listenerForward_ = Vec3(0.0f, 0.0f, -1.0f);
    Vec3 listenerRight_   = Vec3(1.0f, 0.0f, 0.0f);
    std::vector<SpatialVoiceTelemetry> voices_;
    f32 masterMeterL_ = 0.0f;
    f32 masterMeterR_ = 0.0f;
    f32 simPhase_     = 0.0f;
};

} // namespace StrataEngine::Audio
