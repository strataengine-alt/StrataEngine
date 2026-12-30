#pragma once

#include "Core/Types.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <string>
#include <vector>

namespace StrataEngine::Animation {

enum class KeyInterpMode : u8 {
    AutoSmooth = 0, // Catmull-Rom smooth tangents (default)
    Linear     = 1, // Straight line between keys
    Stepped    = 2, // Constant hold until next key (blocking pass)
    FlatEase   = 3, // Zero slope at key (smooth ease-in / ease-out)
    FreeBezier = 4  // User-dragged independent in/out tangent handles
};

inline const char* KeyInterpModeName(KeyInterpMode m) noexcept {
    switch (m) {
        case KeyInterpMode::AutoSmooth: return "Auto-Smooth";
        case KeyInterpMode::Linear:     return "Linear";
        case KeyInterpMode::Stepped:    return "Stepped (Hold)";
        case KeyInterpMode::FlatEase:   return "Flat (Ease)";
        case KeyInterpMode::FreeBezier: return "Free Tangent";
        default:                        return "Auto-Smooth";
    }
}

struct CurveKey {
    f32           time       = 0.0f;
    f32           value      = 0.0f;
    f32           inTangent  = 0.0f; // dv/dt slope entering key
    f32           outTangent = 0.0f; // dv/dt slope leaving key
    KeyInterpMode mode       = KeyInterpMode::AutoSmooth;
};

struct AnimCurve {
    std::vector<CurveKey> keys;

    void SortKeys() noexcept {
        std::sort(keys.begin(), keys.end(), [](const CurveKey& a, const CurveKey& b) {
            return a.time < b.time;
        });
    }

    void RecomputeAutoTangents() noexcept {
        SortKeys();
        const size_t n = keys.size();
        if (n == 0) return;
        for (size_t i = 0; i < n; ++i) {
            auto& k = keys[i];
            if (k.mode == KeyInterpMode::FreeBezier) continue;
            if (k.mode == KeyInterpMode::FlatEase || k.mode == KeyInterpMode::Stepped) {
                k.inTangent  = 0.0f;
                k.outTangent = 0.0f;
                continue;
            }
            if (k.mode == KeyInterpMode::Linear) {
                k.inTangent = (i > 0 && (k.time - keys[i - 1].time) > 1e-5f)
                    ? ((k.value - keys[i - 1].value) / (k.time - keys[i - 1].time)) : 0.0f;
                k.outTangent = (i + 1 < n && (keys[i + 1].time - k.time) > 1e-5f)
                    ? ((keys[i + 1].value - k.value) / (keys[i + 1].time - k.time)) : 0.0f;
                continue;
            }
            // AutoSmooth (Catmull-Rom with clamped overshoot)
            if (n == 1) {
                k.inTangent = k.outTangent = 0.0f;
            } else if (i == 0) {
                const f32 dt = std::max(1e-5f, keys[1].time - k.time);
                k.inTangent = k.outTangent = (keys[1].value - k.value) / dt;
            } else if (i + 1 == n) {
                const f32 dt = std::max(1e-5f, k.time - keys[i - 1].time);
                k.inTangent = k.outTangent = (k.value - keys[i - 1].value) / dt;
            } else {
                const f32 dt = std::max(1e-5f, keys[i + 1].time - keys[i - 1].time);
                const f32 slope = (keys[i + 1].value - keys[i - 1].value) / dt;
                k.inTangent  = slope;
                k.outTangent = slope;
            }
        }
    }

    // Insert or update a key at time t (merges if within 0.005s)
    size_t SetKey(f32 time, f32 value, KeyInterpMode defaultMode = KeyInterpMode::AutoSmooth) {
        time = std::max(0.0f, time);
        for (size_t i = 0; i < keys.size(); ++i) {
            if (std::abs(keys[i].time - time) < 0.005f) {
                keys[i].value = value;
                RecomputeAutoTangents();
                return i;
            }
        }
        CurveKey k{};
        k.time  = time;
        k.value = value;
        k.mode  = defaultMode;
        keys.push_back(k);
        RecomputeAutoTangents();
        for (size_t i = 0; i < keys.size(); ++i) {
            if (std::abs(keys[i].time - time) < 0.005f) return i;
        }
        return keys.size() - 1;
    }

    f32 Evaluate(f32 time, f32 defaultValue = 0.0f) const noexcept {
        if (keys.empty()) return defaultValue;
        if (keys.size() == 1 || time <= keys.front().time) return keys.front().value;
        if (time >= keys.back().time) return keys.back().value;

        for (size_t i = 0; i + 1 < keys.size(); ++i) {
            const auto& k0 = keys[i];
            const auto& k1 = keys[i + 1];
            if (time >= k0.time && time <= k1.time) {
                if (k0.mode == KeyInterpMode::Stepped) return k0.value;
                const f32 dt = k1.time - k0.time;
                if (dt <= 1e-6f) return k0.value;
                const f32 u = std::clamp((time - k0.time) / dt, 0.0f, 1.0f);
                if (k0.mode == KeyInterpMode::Linear && k1.mode == KeyInterpMode::Linear) {
                    return k0.value + (k1.value - k0.value) * u;
                }
                // Cubic Hermite spline (equivalent to Cubic Bézier with 1/3 time handles!)
                const f32 u2 = u * u;
                const f32 u3 = u2 * u;
                const f32 h00 =  2.0f * u3 - 3.0f * u2 + 1.0f;
                const f32 h10 =         u3 - 2.0f * u2 + u;
                const f32 h01 = -2.0f * u3 + 3.0f * u2;
                const f32 h11 =         u3 -        u2;
                return h00 * k0.value + h10 * (k0.outTangent * dt) + h01 * k1.value + h11 * (k1.inTangent * dt);
            }
        }
        return keys.back().value;
    }
};

// 9 F-Curve channels for a single bone or scene entity:
// 0..2 = Pos X/Y/Z, 3..5 = Rot X/Y/Z (radians), 6..8 = Scale X/Y/Z
struct AnimTrack {
    std::string                 targetName; // e.g. "RigCtrl_LeftUpperArm" or entity name
    std::string                 boneName;   // e.g. "LeftUpperArm" (stripped RigCtrl_ prefix for export)
    std::array<AnimCurve, 9>    channels;

    static const char* ChannelName(int ch) noexcept {
        static constexpr const char* kNames[9] = {
            "Pos X", "Pos Y", "Pos Z",
            "Rot X", "Rot Y", "Rot Z",
            "Scale X", "Scale Y", "Scale Z"
        };
        return (ch >= 0 && ch < 9) ? kNames[ch] : "?";
    }

    void KeyTransform(f32 time, const Vec3& pos, const Vec3& rot, const Vec3& scl, KeyInterpMode mode = KeyInterpMode::AutoSmooth) {
        channels[0].SetKey(time, pos.x, mode);
        channels[1].SetKey(time, pos.y, mode);
        channels[2].SetKey(time, pos.z, mode);
        channels[3].SetKey(time, rot.x, mode);
        channels[4].SetKey(time, rot.y, mode);
        channels[5].SetKey(time, rot.z, mode);
        channels[6].SetKey(time, scl.x, mode);
        channels[7].SetKey(time, scl.y, mode);
        channels[8].SetKey(time, scl.z, mode);
    }

    void EvaluateTransform(f32 time, Vec3& ioPos, Vec3& ioRot, Vec3& ioScl) const noexcept {
        if (!channels[0].keys.empty()) ioPos.x = channels[0].Evaluate(time, ioPos.x);
        if (!channels[1].keys.empty()) ioPos.y = channels[1].Evaluate(time, ioPos.y);
        if (!channels[2].keys.empty()) ioPos.z = channels[2].Evaluate(time, ioPos.z);
        if (!channels[3].keys.empty()) ioRot.x = channels[3].Evaluate(time, ioRot.x);
        if (!channels[4].keys.empty()) ioRot.y = channels[4].Evaluate(time, ioRot.y);
        if (!channels[5].keys.empty()) ioRot.z = channels[5].Evaluate(time, ioRot.z);
        if (!channels[6].keys.empty()) ioScl.x = channels[6].Evaluate(time, ioScl.x);
        if (!channels[7].keys.empty()) ioScl.y = channels[7].Evaluate(time, ioScl.y);
        if (!channels[8].keys.empty()) ioScl.z = channels[8].Evaluate(time, ioScl.z);
    }

    std::vector<f32> GatherUniqueKeyTimes() const {
        std::vector<f32> times;
        for (const auto& c : channels) {
            for (const auto& k : c.keys) times.push_back(k.time);
        }
        std::sort(times.begin(), times.end());
        std::vector<f32> uniq;
        for (f32 t : times) {
            if (uniq.empty() || std::abs(t - uniq.back()) > 0.004f) uniq.push_back(t);
        }
        return uniq;
    }
};

struct StrataAnimClip {
    std::string            name       = "NewAnimation";
    std::string            linkedPath; // Connected .sanim.json file path on disk
    f32                    duration   = 2.0f;
    f32                    fps        = 30.0f;
    bool                   loop       = true;
    std::vector<AnimTrack> tracks;

    AnimTrack* FindTrack(const std::string& targetName) noexcept {
        for (auto& t : tracks) {
            if (t.targetName == targetName) return &t;
        }
        return nullptr;
    }

    const AnimTrack* FindTrackByBone(const std::string& boneName) const noexcept {
        for (const auto& t : tracks) {
            if (t.boneName == boneName || t.targetName == boneName || t.targetName == ("RigCtrl_" + boneName)) {
                return &t;
            }
        }
        return nullptr;
    }

    AnimTrack& GetOrCreateTrack(const std::string& targetName) {
        if (auto* existing = FindTrack(targetName)) return *existing;
        AnimTrack tr{};
        tr.targetName = targetName;
        if (targetName.rfind("RigCtrl_", 0) == 0) tr.boneName = targetName.substr(8);
        else tr.boneName = targetName;
        tracks.push_back(std::move(tr));
        return tracks.back();
    }

    bool SaveToFile(const std::string& path) const {
        nlohmann::json j;
        j["format"]   = "strata_anim_v1";
        j["name"]     = name;
        j["duration"] = duration;
        j["fps"]      = fps;
        j["loop"]     = loop;

        auto& jTracks = j["tracks"] = nlohmann::json::array();
        for (const auto& tr : tracks) {
            nlohmann::json jt;
            jt["targetName"] = tr.targetName;
            jt["boneName"]   = tr.boneName;
            auto& jChs = jt["channels"] = nlohmann::json::array();
            for (int c = 0; c < 9; ++c) {
                nlohmann::json jKeys = nlohmann::json::array();
                for (const auto& k : tr.channels[c].keys) {
                    jKeys.push_back({
                        k.time, k.value, k.inTangent, k.outTangent, static_cast<u32>(k.mode)
                    });
                }
                jChs.push_back(std::move(jKeys));
            }
            jTracks.push_back(std::move(jt));
        }

        std::ofstream f(path);
        if (!f.is_open()) return false;
        f << j.dump(2);
        return true;
    }

    bool LoadFromFile(const std::string& path) {
        std::ifstream f(path);
        if (!f.is_open()) return false;
        try {
            nlohmann::json j;
            f >> j;
            name       = j.value("name", "LoadedClip");
            duration   = std::max(0.1f, j.value("duration", 2.0f));
            fps        = std::clamp(j.value("fps", 30.0f), 1.0f, 120.0f);
            loop       = j.value("loop", true);
            linkedPath = path;
            tracks.clear();

            if (j.contains("tracks") && j["tracks"].is_array()) {
                for (const auto& jt : j["tracks"]) {
                    AnimTrack tr{};
                    tr.targetName = jt.value("targetName", "");
                    tr.boneName   = jt.value("boneName", tr.targetName);
                    if (jt.contains("channels") && jt["channels"].is_array()) {
                        const size_t chCount = std::min<size_t>(9u, jt["channels"].size());
                        for (size_t c = 0; c < chCount; ++c) {
                            for (const auto& jk : jt["channels"][c]) {
                                if (!jk.is_array() || jk.size() < 5) continue;
                                CurveKey k{};
                                k.time       = jk[0].get<f32>();
                                k.value      = jk[1].get<f32>();
                                k.inTangent  = jk[2].get<f32>();
                                k.outTangent = jk[3].get<f32>();
                                k.mode       = static_cast<KeyInterpMode>(jk[4].get<u32>());
                                tr.channels[c].keys.push_back(k);
                            }
                            tr.channels[c].RecomputeAutoTangents();
                        }
                    }
                    tracks.push_back(std::move(tr));
                }
            }
            return true;
        } catch (...) {
            return false;
        }
    }
};

} // namespace StrataEngine::Animation
