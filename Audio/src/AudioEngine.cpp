#include "Audio/AudioEngine.hpp"
#if defined(STRATA_HAS_MINIAUDIO) && STRATA_HAS_MINIAUDIO
#define MINIAUDIO_IMPLEMENTATION
#endif
#include "Audio/MiniaudioBackend.hpp"
#include "Audio/SteamAudioPlugin.hpp"
#include "Audio/DspFilters.hpp"

#include <Windows.h>
#include <objbase.h>
#include <xaudio2.h>
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Audio {

struct SoundClip {
    std::vector<f32> samples;
    u32 sampleRate = 48000;
    u32 channels = 2;
    u32 frames = 0;
    bool loaded = false;
};

struct PlayingVoice {
    SoundHandle instanceHandle;
    SoundHandle clipHandle;
    IXAudio2SourceVoice* voice = nullptr;
    f32 volume = 1.0f;
    f32 pitch = 1.0f;
    f32 elapsed = 0.0f;
    f32 duration = 0.0f;
    bool loop = false;
    bool paused = false;
    bool spatial3D = false;
    Vec3 position = Vec3::Zero();
    f32 minDistance = 1.0f;
    f32 maxDistance = 100.0f;
};

struct AudioEngine::Impl {
    IXAudio2* xaudio = nullptr;
    IXAudio2MasteringVoice* masteringVoice = nullptr;
    IXAudio2SubmixVoice* submixVoice = nullptr;
    bool comInitialized = false;

    std::unordered_map<u32, SoundClip> clips;
    std::vector<PlayingVoice> playing;

    ListenerData listener;
    DspFilters dsp;

    u32 nextClipId = 1;
    u32 nextInstanceId = 1;
    f32 masterVolume = 1.0f;
    f32 masterPitch = 1.0f;
};

AudioEngine::AudioEngine() = default;
AudioEngine::~AudioEngine() { Shutdown(); }

bool AudioEngine::Initialize(const AudioConfig& config) {
    if (initialized_) return true;

    config_ = config;
    impl_ = std::make_unique<Impl>();

    HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(comHr)) {
        impl_->comInitialized = true;
    } else if (comHr != RPC_E_CHANGED_MODE) {
        impl_.reset();
        return false;
    }

    HRESULT hr = XAudio2Create(&impl_->xaudio, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr)) {
        Shutdown();
        return false;
    }

    hr = impl_->xaudio->CreateMasteringVoice(
        &impl_->masteringVoice,
        XAUDIO2_DEFAULT_CHANNELS,
        config.sampleRate
    );
    if (FAILED(hr)) {
        Shutdown();
        return false;
    }

    u32 submixChannels = std::clamp(config.maxChannels, 1u, 8u);
    hr = impl_->xaudio->CreateSubmixVoice(
        &impl_->submixVoice,
        submixChannels,
        config.sampleRate
    );
    if (FAILED(hr)) {
        Shutdown();
        return false;
    }

    impl_->dsp.Initialize(static_cast<f32>(config.sampleRate));
    initialized_ = true;
    return true;
}

void AudioEngine::Shutdown() noexcept {
    if (!impl_) return;

    StopAll();

    if (impl_->submixVoice) {
        impl_->submixVoice->DestroyVoice();
        impl_->submixVoice = nullptr;
    }
    if (impl_->masteringVoice) {
        impl_->masteringVoice->DestroyVoice();
        impl_->masteringVoice = nullptr;
    }
    if (impl_->xaudio) {
        impl_->xaudio->Release();
        impl_->xaudio = nullptr;
    }
    if (impl_->comInitialized) {
        CoUninitialize();
        impl_->comInitialized = false;
    }

    impl_.reset();
    initialized_ = false;
}

void AudioEngine::Update(f32 deltaTime) noexcept {
    if (!initialized_ || !impl_ || deltaTime <= 0.0f) return;

    for (auto& p : impl_->playing) {
        if (p.paused || !p.voice) continue;

        f32 attenuation = 1.0f;
        if (p.spatial3D) {
            f32 dist = (impl_->listener.position - p.position).Length();
            if (dist > p.minDistance) {
                f32 range = std::max(0.001f, p.maxDistance - p.minDistance);
                attenuation = std::clamp(1.0f - (dist - p.minDistance) / range, 0.0f, 1.0f);
            }
        }

        p.voice->SetVolume(p.volume * impl_->masterVolume * attenuation);
        p.voice->SetFrequencyRatio(std::clamp(p.pitch * impl_->masterPitch, 0.1f, 4.0f));
        p.elapsed += deltaTime * p.pitch * impl_->masterPitch;
    }

    impl_->playing.erase(
        std::remove_if(impl_->playing.begin(), impl_->playing.end(), [](PlayingVoice& p) {
            if (!p.voice) return true;
            XAUDIO2_VOICE_STATE state{};
            p.voice->GetState(&state);
            if (!p.loop && state.BuffersQueued == 0) {
                p.voice->DestroyVoice();
                p.voice = nullptr;
                return true;
            }
            return false;
        }),
        impl_->playing.end()
    );
}

SoundHandle AudioEngine::LoadSound(const std::string& path) {
    (void)path;
    if (!initialized_ || !impl_) return SoundHandle{};

    SoundHandle handle{ impl_->nextClipId++ };
    SoundClip clip{};
    clip.sampleRate = config_.sampleRate;
    clip.channels = 2;
    clip.frames = config_.sampleRate;
    clip.samples.resize(static_cast<size_t>(clip.frames) * clip.channels, 0.0f);
    clip.loaded = true;

    impl_->clips[handle.id] = std::move(clip);
    return handle;
}

void AudioEngine::UnloadSound(SoundHandle handle) noexcept {
    if (!impl_) return;

    // [NEW-03] Stop and destroy all active voices referencing this clip before freeing its samples
    impl_->playing.erase(
        std::remove_if(impl_->playing.begin(), impl_->playing.end(), [handle](PlayingVoice& p) {
            if (p.clipHandle == handle) {
                if (p.voice) {
                    p.voice->Stop(0);
                    p.voice->FlushSourceBuffers();
                    p.voice->DestroyVoice();
                    p.voice = nullptr;
                }
                return true;
            }
            return false;
        }),
        impl_->playing.end()
    );

    impl_->clips.erase(handle.id);
}

SoundHandle AudioEngine::Play(SoundHandle clipHandle, const SoundData& data) {
    if (!initialized_ || !impl_ || !impl_->xaudio) return SoundHandle{};

    auto it = impl_->clips.find(clipHandle.id);
    if (it == impl_->clips.end() || !it->second.loaded || it->second.samples.empty()) {
        return SoundHandle{};
    }

    const SoundClip& clip = it->second;

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    wfx.nChannels = static_cast<WORD>(clip.channels);
    wfx.nSamplesPerSec = clip.sampleRate;
    wfx.wBitsPerSample = 32;
    wfx.nBlockAlign = (wfx.nChannels * wfx.wBitsPerSample) / 8;
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    IXAudio2SourceVoice* voice = nullptr;
    if (FAILED(impl_->xaudio->CreateSourceVoice(&voice, &wfx))) {
        return SoundHandle{};
    }

    XAUDIO2_BUFFER buffer{};
    buffer.AudioBytes = static_cast<UINT32>(clip.samples.size() * sizeof(f32));
    buffer.pAudioData = reinterpret_cast<const BYTE*>(clip.samples.data());
    buffer.Flags = XAUDIO2_END_OF_STREAM;
    buffer.LoopCount = data.loop ? XAUDIO2_LOOP_INFINITE : 0;

    if (FAILED(voice->SubmitSourceBuffer(&buffer)) || FAILED(voice->Start(0))) {
        voice->DestroyVoice();
        return SoundHandle{};
    }

    SoundHandle instanceHandle{ impl_->nextInstanceId++ };
    PlayingVoice pv{};
    pv.instanceHandle = instanceHandle;
    pv.clipHandle = clipHandle;
    pv.voice = voice;
    pv.volume = data.volume;
    pv.pitch = data.pitch;
    pv.duration = static_cast<f32>(clip.frames) / static_cast<f32>(std::max(1u, clip.sampleRate));
    pv.loop = data.loop;
    pv.spatial3D = data.spatial3D;
    pv.position = data.position;
    pv.minDistance = data.minDistance;
    pv.maxDistance = data.maxDistance;

    voice->SetVolume(pv.volume * impl_->masterVolume);
    voice->SetFrequencyRatio(std::clamp(pv.pitch * impl_->masterPitch, 0.1f, 4.0f));

    impl_->playing.push_back(pv);
    return instanceHandle;
}

void AudioEngine::StopSound(SoundHandle instanceHandle) noexcept {
    if (!impl_) return;
    auto it = std::find_if(impl_->playing.begin(), impl_->playing.end(),
        [instanceHandle](const PlayingVoice& p) { return p.instanceHandle == instanceHandle; });
    if (it != impl_->playing.end()) {
        if (it->voice) {
            it->voice->Stop(0);
            it->voice->DestroyVoice();
        }
        impl_->playing.erase(it);
    }
}

void AudioEngine::PauseSound(SoundHandle instanceHandle) noexcept {
    if (!impl_) return;
    for (auto& p : impl_->playing) {
        if (p.instanceHandle == instanceHandle && p.voice) {
            p.voice->Stop(0);
            p.paused = true;
        }
    }
}

void AudioEngine::ResumeSound(SoundHandle instanceHandle) noexcept {
    if (!impl_) return;
    for (auto& p : impl_->playing) {
        if (p.instanceHandle == instanceHandle && p.voice) {
            p.voice->Start(0);
            p.paused = false;
        }
    }
}

void AudioEngine::SetListener(const ListenerData& listener) noexcept {
    if (impl_) impl_->listener = listener;
}

void AudioEngine::SetMasterVolume(f32 volume) noexcept {
    if (impl_) impl_->masterVolume = std::clamp(volume, 0.0f, 1.0f);
}

void AudioEngine::SetMasterPitch(f32 pitch) noexcept {
    if (impl_) impl_->masterPitch = std::max(0.1f, pitch);
}

void AudioEngine::PauseAll() noexcept {
    if (!impl_) return;
    for (auto& p : impl_->playing) {
        if (p.voice) p.voice->Stop(0);
        p.paused = true;
    }
}

void AudioEngine::ResumeAll() noexcept {
    if (!impl_) return;
    for (auto& p : impl_->playing) {
        if (p.voice) p.voice->Start(0);
        p.paused = false;
    }
}

void AudioEngine::StopAll() noexcept {
    if (!impl_) return;
    for (auto& p : impl_->playing) {
        if (p.voice) {
            p.voice->Stop(0);
            p.voice->DestroyVoice();
        }
    }
    impl_->playing.clear();
}

} // namespace StrataEngine::Audio
