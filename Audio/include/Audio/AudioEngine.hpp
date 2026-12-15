#pragma once

#include "Core/Math.hpp"
#include "Core/StrataCompat.hpp"
#include "Core/Types.hpp"
#include <memory>
#include <string>

namespace StrataEngine::Audio {

struct AudioConfig {
    u32 sampleRate = 48000;
    u32 bufferSize = 512;
    u32 maxChannels = 2;
    u32 maxSounds = 1024;
    bool enableHRTF = true;
};

struct SoundHandle {
    u32 id = 0xFFFFFFFFu;

    constexpr bool IsValid() const noexcept { return id != 0xFFFFFFFFu; }
    constexpr bool operator==(const SoundHandle& other) const noexcept { return id == other.id; }
    constexpr bool operator!=(const SoundHandle& other) const noexcept { return id != other.id; }
};

struct ListenerData {
    Vec3 position = Vec3::Zero();
    Vec3 velocity = Vec3::Zero();
    Vec3 forward  = Vec3::Forward();
    Vec3 up       = Vec3::Up();
};

struct SoundData {
    std::string path;
    Vec3 position = Vec3::Zero();
    f32 volume = 1.0f;
    f32 pitch = 1.0f;
    bool loop = false;
    bool spatial3D = false;
    f32 minDistance = 1.0f;
    f32 maxDistance = 100.0f;
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    bool Initialize(const AudioConfig& config);
    void Shutdown() noexcept;

    void Update(f32 deltaTime) noexcept;

    SoundHandle LoadSound(const std::string& path);
    void UnloadSound(SoundHandle handle) noexcept;

    SoundHandle Play(SoundHandle clipHandle, const SoundData& data);
    void StopSound(SoundHandle instanceHandle) noexcept;
    void PauseSound(SoundHandle instanceHandle) noexcept;
    void ResumeSound(SoundHandle instanceHandle) noexcept;

    void SetListener(const ListenerData& listener) noexcept;

    void SetMasterVolume(f32 volume) noexcept;
    void SetMasterPitch(f32 pitch) noexcept;
    void PauseAll() noexcept;
    void ResumeAll() noexcept;
    void StopAll() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    AudioConfig config_;
    bool initialized_ = false;
};

} // namespace StrataEngine::Audio
