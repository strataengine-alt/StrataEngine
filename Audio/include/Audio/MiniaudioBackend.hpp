#pragma once

#include "Core/Types.hpp"
#include <string>

#if defined(STRATA_HAS_MINIAUDIO) && STRATA_HAS_MINIAUDIO
#include <miniaudio.h>
#endif

namespace StrataEngine::Audio {

// Cross-platform 3D spatial audio backend powered by miniaudio (MIT-0).
// Ready for Windows, Meta Quest, Android, iOS, and WebAssembly alongside XAudio2.
class MiniaudioSpatialBackend {
public:
    static MiniaudioSpatialBackend& Get() noexcept {
        static MiniaudioSpatialBackend inst;
        return inst;
    }

    bool Initialize() noexcept {
        if (initialized_) return true;
#if defined(STRATA_HAS_MINIAUDIO) && STRATA_HAS_MINIAUDIO
        if (ma_engine_init(nullptr, &engine_) == MA_SUCCESS) {
            initialized_ = true;
            return true;
        }
#endif
        return false;
    }

    void Shutdown() noexcept {
#if defined(STRATA_HAS_MINIAUDIO) && STRATA_HAS_MINIAUDIO
        if (initialized_) {
            ma_engine_uninit(&engine_);
            initialized_ = false;
        }
#endif
    }

    void SetListener(const Vec3& pos, const Vec3& forward, const Vec3& up) noexcept {
#if defined(STRATA_HAS_MINIAUDIO) && STRATA_HAS_MINIAUDIO
        if (!initialized_) return;
        ma_engine_listener_set_position(&engine_, 0, pos.x, pos.y, pos.z);
        ma_engine_listener_set_direction(&engine_, 0, forward.x, forward.y, forward.z);
        ma_engine_listener_set_world_up(&engine_, 0, up.x, up.y, up.z);
#else
        (void)pos; (void)forward; (void)up;
#endif
    }

    bool PlayOneShot(const std::string& filePath) noexcept {
#if defined(STRATA_HAS_MINIAUDIO) && STRATA_HAS_MINIAUDIO
        if (!initialized_ && !Initialize()) return false;
        return ma_engine_play_sound(&engine_, filePath.c_str(), nullptr) == MA_SUCCESS;
#else
        (void)filePath;
        return false;
#endif
    }

    bool IsInitialized() const noexcept { return initialized_; }

private:
    MiniaudioSpatialBackend() = default;
    ~MiniaudioSpatialBackend() { Shutdown(); }

#if defined(STRATA_HAS_MINIAUDIO) && STRATA_HAS_MINIAUDIO
    ma_engine engine_{};
#endif
    bool initialized_ = false;
};

} // namespace StrataEngine::Audio
