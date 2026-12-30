#pragma once

#include "Animation/StrataAnimClip.hpp"
#include "Animation/StrataAutoRigger.hpp"
#include "Animation/StrataProceduralRig.hpp"
#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Animation {

enum class AnimCondOp : u8 {
    Greater   = 0,
    Less      = 1,
    Equal     = 2,
    NotEqual  = 3
};

inline const char* AnimCondOpSymbol(AnimCondOp op) noexcept {
    switch (op) {
        case AnimCondOp::Greater:  return ">";
        case AnimCondOp::Less:     return "<";
        case AnimCondOp::Equal:    return "==";
        case AnimCondOp::NotEqual: return "!=";
        default:                   return ">";
    }
}

struct AnimConstructState {
    u32         id       = 1;
    std::string name     = "Idle";
    std::string clipPath; // Path to .sanim.json (imported from .glb/.fbx/.bvh/.mp4 or authored in Timeline)
    f32         playRate = 1.0f;
    bool        loop     = true;
    f32         posX     = 60.0f;
    f32         posY     = 70.0f;
};

struct AnimConstructTransition {
    u32         id                 = 1;
    u32         fromStateId        = 1;
    u32         toStateId          = 2;
    std::string paramName          = "Speed";
    AnimCondOp  op                 = AnimCondOp::Greater;
    f32         threshold          = 0.1f;
    f32         blendDurationSec   = 0.20f;
    bool        useInertialization = true;
};

// -----------------------------------------------------------------------------
// StrataAnimConstruct:
//   StrataEngine's native Animation Blueprint equivalent (.sanimconstruct.json)
//   Drives live rigged characters via State Machines, Cross-Fade Blending,
//   Parameters, and Procedural Rig Post-Processing (Foot-Lock IK + Spring Inertia).
// -----------------------------------------------------------------------------
struct AnimConstructAsset {
    std::string                          name         = "Humanoid_AnimConstruct";
    std::string                          skeletonPath;
    u32                                  entryStateId = 1;
    u32                                  nextStateId  = 1;
    u32                                  nextTransId  = 1;
    std::unordered_map<std::string, f32> parameters;
    std::vector<AnimConstructState>      states;
    std::vector<AnimConstructTransition> transitions;
    ProceduralRigSettings                proceduralLayer;

    AnimConstructState* FindState(u32 id) noexcept {
        for (auto& s : states) if (s.id == id) return &s;
        return nullptr;
    }
    const AnimConstructState* FindState(u32 id) const noexcept {
        for (const auto& s : states) if (s.id == id) return &s;
        return nullptr;
    }

    AnimConstructState& AddState(const std::string& stateName, f32 x, f32 y, const std::string& clip = "") {
        AnimConstructState s{};
        s.id       = nextStateId++;
        s.name     = stateName;
        s.clipPath = clip;
        s.posX     = x;
        s.posY     = y;
        states.push_back(std::move(s));
        return states.back();
    }

    AnimConstructTransition& AddTransition(u32 fromId, u32 toId, const std::string& param, AnimCondOp op, f32 thresh, f32 blendSec = 0.20f) {
        AnimConstructTransition t{};
        t.id               = nextTransId++;
        t.fromStateId      = fromId;
        t.toStateId        = toId;
        t.paramName        = param;
        t.op               = op;
        t.threshold        = thresh;
        t.blendDurationSec = blendSec;
        transitions.push_back(std::move(t));
        return transitions.back();
    }

    static AnimConstructAsset CreateDefaultLocomotionConstruct() {
        AnimConstructAsset ac{};
        ac.name = "Humanoid_AnimConstruct";
        ac.parameters["Speed"]      = 0.0f;
        ac.parameters["IsGrounded"] = 1.0f;
        ac.parameters["IsJumping"]  = 0.0f;
        ac.parameters["AimPitch"]   = 0.0f;

        auto& sIdle = ac.AddState("Idle",  45.0f,  55.0f);
        auto& sWalk = ac.AddState("Walk", 275.0f,  55.0f);
        auto& sRun  = ac.AddState("Run",  505.0f,  55.0f);
        auto& sJump = ac.AddState("Jump", 275.0f, 185.0f);
        sJump.loop  = false;
        ac.entryStateId = sIdle.id;

        ac.AddTransition(sIdle.id, sWalk.id, "Speed",      AnimCondOp::Greater, 0.10f, 0.20f);
        ac.AddTransition(sWalk.id, sIdle.id, "Speed",      AnimCondOp::Less,    0.08f, 0.22f);
        ac.AddTransition(sWalk.id, sRun.id,  "Speed",      AnimCondOp::Greater, 0.60f, 0.18f);
        ac.AddTransition(sRun.id,  sWalk.id, "Speed",      AnimCondOp::Less,    0.55f, 0.20f);
        ac.AddTransition(sIdle.id, sJump.id, "IsJumping",  AnimCondOp::Greater, 0.50f, 0.10f);
        ac.AddTransition(sWalk.id, sJump.id, "IsJumping",  AnimCondOp::Greater, 0.50f, 0.10f);
        ac.AddTransition(sRun.id,  sJump.id, "IsJumping",  AnimCondOp::Greater, 0.50f, 0.10f);
        ac.AddTransition(sJump.id, sIdle.id, "IsGrounded", AnimCondOp::Greater, 0.50f, 0.16f);
        return ac;
    }

    bool SaveToFile(const std::string& path) const {
        nlohmann::json j;
        j["format"]       = "StrataAnimConstruct";
        j["version"]      = 1;
        j["name"]         = name;
        j["skeletonPath"] = skeletonPath;
        j["entryStateId"] = entryStateId;
        j["parameters"]   = parameters;

        j["proceduralLayer"] = {
            { "enableFootLockIK",    proceduralLayer.enableFootLockIK },
            { "groundHeightY",       proceduralLayer.groundHeightY },
            { "footSoleOffsetY",     proceduralLayer.footSoleOffsetY },
            { "enableSpringInertia", proceduralLayer.enableSpringInertia },
            { "inertiaHalflifeSec",  proceduralLayer.inertiaHalflifeSec }
        };

        auto& jStates = j["states"] = nlohmann::json::array();
        for (const auto& s : states) {
            jStates.push_back({
                { "id",       s.id },
                { "name",     s.name },
                { "clipPath", s.clipPath },
                { "playRate", s.playRate },
                { "loop",     s.loop },
                { "posX",     s.posX },
                { "posY",     s.posY }
            });
        }

        auto& jTrans = j["transitions"] = nlohmann::json::array();
        for (const auto& t : transitions) {
            jTrans.push_back({
                { "id",                 t.id },
                { "fromStateId",        t.fromStateId },
                { "toStateId",          t.toStateId },
                { "paramName",          t.paramName },
                { "op",                 static_cast<int>(t.op) },
                { "threshold",          t.threshold },
                { "blendDurationSec",   t.blendDurationSec },
                { "useInertialization", t.useInertialization }
            });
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
            name         = j.value("name", "Humanoid_AnimConstruct");
            skeletonPath = j.value("skeletonPath", "");
            entryStateId = j.value("entryStateId", 1u);

            parameters.clear();
            if (j.contains("parameters") && j["parameters"].is_object()) {
                for (auto it = j["parameters"].begin(); it != j["parameters"].end(); ++it) {
                    parameters[it.key()] = it.value().get<f32>();
                }
            }

            if (j.contains("proceduralLayer") && j["proceduralLayer"].is_object()) {
                const auto& pl = j["proceduralLayer"];
                proceduralLayer.enableFootLockIK    = pl.value("enableFootLockIK", false);
                proceduralLayer.groundHeightY       = pl.value("groundHeightY", 0.0f);
                proceduralLayer.footSoleOffsetY     = pl.value("footSoleOffsetY", 0.05f);
                proceduralLayer.enableSpringInertia = pl.value("enableSpringInertia", false);
                proceduralLayer.inertiaHalflifeSec  = pl.value("inertiaHalflifeSec", 0.075f);
            }

            states.clear();
            nextStateId = 1;
            if (j.contains("states") && j["states"].is_array()) {
                for (const auto& js : j["states"]) {
                    AnimConstructState s{};
                    s.id       = js.value("id", nextStateId);
                    s.name     = js.value("name", "State");
                    s.clipPath = js.value("clipPath", "");
                    s.playRate = js.value("playRate", 1.0f);
                    s.loop     = js.value("loop", true);
                    s.posX     = js.value("posX", 60.0f);
                    s.posY     = js.value("posY", 60.0f);
                    nextStateId = std::max(nextStateId, s.id + 1u);
                    states.push_back(std::move(s));
                }
            }

            transitions.clear();
            nextTransId = 1;
            if (j.contains("transitions") && j["transitions"].is_array()) {
                for (const auto& jt : j["transitions"]) {
                    AnimConstructTransition t{};
                    t.id                 = jt.value("id", nextTransId);
                    t.fromStateId        = jt.value("fromStateId", 1u);
                    t.toStateId          = jt.value("toStateId", 1u);
                    t.paramName          = jt.value("paramName", "Speed");
                    t.op                 = static_cast<AnimCondOp>(jt.value("op", 0));
                    t.threshold          = jt.value("threshold", 0.1f);
                    t.blendDurationSec   = jt.value("blendDurationSec", 0.2f);
                    t.useInertialization = jt.value("useInertialization", true);
                    nextTransId = std::max(nextTransId, t.id + 1u);
                    transitions.push_back(std::move(t));
                }
            }
            return !states.empty();
        } catch (...) {
            return false;
        }
    }
};

// -----------------------------------------------------------------------------
// Real-Time Anim Construct Evaluator + Smooth Cross-Fade Blender
// -----------------------------------------------------------------------------
class AnimConstructRuntime {
public:
    u32  activeStateId   = 1;
    f32  activeTimeSec   = 0.0f;
    u32  prevStateId     = 0;
    f32  prevTimeSec     = 0.0f;
    f32  blendElapsedSec = 0.0f;
    f32  blendTotalSec   = 0.0f;
    u32  lastTransId     = 0;

    std::unordered_map<u32, StrataAnimClip> clipCache;
    std::unordered_map<u32, std::string>    clipCachePaths;

    void ClearCache() noexcept {
        clipCache.clear();
        clipCachePaths.clear();
    }

    const StrataAnimClip* GetClipForState(const AnimConstructState& s) {
        if (s.clipPath.empty()) return nullptr;
        auto itPath = clipCachePaths.find(s.id);
        if (itPath != clipCachePaths.end() && itPath->second == s.clipPath) {
            auto itC = clipCache.find(s.id);
            if (itC != clipCache.end()) return &itC->second;
        }
        StrataAnimClip loaded{};
        if (loaded.LoadFromFile(s.clipPath)) {
            clipCachePaths[s.id] = s.clipPath;
            clipCache[s.id]      = std::move(loaded);
            return &clipCache[s.id];
        }
        return nullptr;
    }

    f32 GetActiveNormalizedRatio(const AnimConstructAsset& asset) const noexcept {
        const auto* st = asset.FindState(activeStateId);
        if (!st) return 0.0f;
        auto it = clipCache.find(st->id);
        const f32 dur = (it != clipCache.end() && it->second.duration > 0.01f) ? it->second.duration : 1.0f;
        return std::clamp(activeTimeSec / dur, 0.0f, 1.0f);
    }

    f32 GetCrossFadeAlpha() const noexcept {
        if (prevStateId == 0 || blendTotalSec <= 1e-4f) return 1.0f;
        const f32 t = std::clamp(blendElapsedSec / blendTotalSec, 0.0f, 1.0f);
        // Smoothstep S-curve for organic transitions
        return t * t * (3.0f - 2.0f * t);
    }

    static bool EvaluateCondition(const std::unordered_map<std::string, f32>& params, const AnimConstructTransition& tr) noexcept {
        auto it = params.find(tr.paramName);
        const f32 v = (it != params.end()) ? it->second : 0.0f;
        switch (tr.op) {
            case AnimCondOp::Greater:  return v > tr.threshold;
            case AnimCondOp::Less:     return v < tr.threshold;
            case AnimCondOp::Equal:    return std::abs(v - tr.threshold) < 0.01f;
            case AnimCondOp::NotEqual: return std::abs(v - tr.threshold) >= 0.01f;
            default:                   return false;
        }
    }

    // Pure Runtime Evaluation: advances state machine + cross-fade and writes directly into local bone arrays
    // (Zero RigCtrl_* entity spam, supports unlimited simultaneous characters in Editor AND Standalone Runtime!)
    bool EvaluateToLocalBoneArrays(
        const AnimConstructAsset& asset,
        const SkeletonAsset& skel,
        f32 dt,
        std::vector<Vec3>& ioLocalPos,
        std::vector<Vec3>& ioLocalRot,
        std::vector<Vec3>& ioLocalScl)
    {
        const auto* currState = asset.FindState(activeStateId);
        if (!currState && !asset.states.empty()) {
            activeStateId = asset.entryStateId;
            currState = asset.FindState(activeStateId);
            if (!currState) {
                activeStateId = asset.states[0].id;
                currState = &asset.states[0];
            }
        }
        if (!currState) return false;

        for (const auto& tr : asset.transitions) {
            if (tr.fromStateId != activeStateId) continue;
            if (EvaluateCondition(asset.parameters, tr)) {
                if (asset.FindState(tr.toStateId)) {
                    prevStateId     = activeStateId;
                    prevTimeSec     = activeTimeSec;
                    activeStateId   = tr.toStateId;
                    activeTimeSec   = 0.0f;
                    blendElapsedSec = 0.0f;
                    blendTotalSec   = std::max(0.01f, tr.blendDurationSec);
                    lastTransId     = tr.id;
                    currState       = asset.FindState(activeStateId);
                    break;
                }
            }
        }

        const StrataAnimClip* currClip = GetClipForState(*currState);
        const f32 currDur = (currClip && currClip->duration > 0.01f) ? currClip->duration : 1.0f;
        activeTimeSec += dt * std::max(0.05f, currState->playRate);
        if (currState->loop) {
            activeTimeSec = std::fmod(activeTimeSec, currDur);
            if (activeTimeSec < 0.0f) activeTimeSec += currDur;
        } else {
            activeTimeSec = std::min(activeTimeSec, currDur);
        }

        const StrataAnimClip* prevClip = nullptr;
        if (prevStateId != 0) {
            blendElapsedSec += dt;
            if (blendElapsedSec >= blendTotalSec) {
                prevStateId = 0;
            } else if (const auto* ps = asset.FindState(prevStateId)) {
                prevClip = GetClipForState(*ps);
                const f32 prevDur = (prevClip && prevClip->duration > 0.01f) ? prevClip->duration : 1.0f;
                prevTimeSec += dt * std::max(0.05f, ps->playRate);
                if (ps->loop) prevTimeSec = std::fmod(prevTimeSec, prevDur);
                else prevTimeSec = std::min(prevTimeSec, prevDur);
            }
        }

        if (!currClip) return false;

        const size_t n = skel.bones.size();
        const f32 alpha = GetCrossFadeAlpha();
        for (size_t i = 0; i < n; ++i) {
            const auto& b = skel.bones[i];
            const AnimTrack* trCurr = currClip->FindTrackByBone(b.name);
            if (!trCurr) continue;

            Vec3 posB = ioLocalPos[i], rotB = ioLocalRot[i], sclB = ioLocalScl[i];
            trCurr->EvaluateTransform(activeTimeSec, posB, rotB, sclB);

            Vec3 finalPos = ioLocalPos[i]; // Preserve exact target bone lengths (never detach/teleport limbs!)
            Vec3 finalRot = rotB;
            Vec3 finalScl = sclB;

            // For root/Hips bone, apply only the clip's relative motion delta so the character stays in place!
            if (b.parentIndex < 0) {
                Vec3 pos0 = posB, rot0 = rotB, scl0 = sclB;
                trCurr->EvaluateTransform(0.0f, pos0, rot0, scl0);
                finalPos = ioLocalPos[i] + (posB - pos0);
            }

            if (prevClip && alpha < 0.999f) {
                if (const AnimTrack* trPrev = prevClip->FindTrackByBone(b.name)) {
                    Vec3 posA = posB, rotA = rotB, sclA = sclB;
                    trPrev->EvaluateTransform(prevTimeSec, posA, rotA, sclA);
                    if (b.parentIndex < 0) {
                        Vec3 posA0 = posA, r0 = rotA, s0 = sclA;
                        trPrev->EvaluateTransform(0.0f, posA0, r0, s0);
                        const Vec3 prevDelta = ioLocalPos[i] + (posA - posA0);
                        finalPos = prevDelta + (finalPos - prevDelta) * alpha;
                    }
                    finalScl = sclA + (sclB - sclA) * alpha;
                    finalRot = Vec3(
                        rotA.x + WrapAnglePi(rotB.x - rotA.x) * alpha,
                        rotA.y + WrapAnglePi(rotB.y - rotA.y) * alpha,
                        rotA.z + WrapAnglePi(rotB.z - rotA.z) * alpha);
                }
            }
            ioLocalPos[i] = finalPos;
            ioLocalRot[i] = finalRot;
            ioLocalScl[i] = finalScl;
        }
        return true;
    }

    // Advance state machine, evaluate clips with smooth cross-fade, and drive RigCtrl_* bones in Viewport!
    void StepAndApply(const AnimConstructAsset& asset, entt::registry* reg, f32 dt, bool driveViewportRig) {
        const auto* currState = asset.FindState(activeStateId);
        if (!currState && !asset.states.empty()) {
            activeStateId = asset.entryStateId;
            currState = asset.FindState(activeStateId);
            if (!currState) {
                activeStateId = asset.states[0].id;
                currState = &asset.states[0];
            }
        }
        if (!currState) return;

        // 1. Check outgoing transitions from current state
        for (const auto& tr : asset.transitions) {
            if (tr.fromStateId != activeStateId) continue;
            if (EvaluateCondition(asset.parameters, tr)) {
                if (asset.FindState(tr.toStateId)) {
                    prevStateId     = activeStateId;
                    prevTimeSec     = activeTimeSec;
                    activeStateId   = tr.toStateId;
                    activeTimeSec   = 0.0f;
                    blendElapsedSec = 0.0f;
                    blendTotalSec   = std::max(0.01f, tr.blendDurationSec);
                    lastTransId     = tr.id;
                    currState       = asset.FindState(activeStateId);
                    break;
                }
            }
        }

        // 2. Advance playback timers
        const StrataAnimClip* currClip = GetClipForState(*currState);
        const f32 currDur = (currClip && currClip->duration > 0.01f) ? currClip->duration : 1.0f;
        activeTimeSec += dt * std::max(0.05f, currState->playRate);
        if (currState->loop) {
            activeTimeSec = std::fmod(activeTimeSec, currDur);
            if (activeTimeSec < 0.0f) activeTimeSec += currDur;
        } else {
            activeTimeSec = std::min(activeTimeSec, currDur);
        }

        const StrataAnimClip* prevClip = nullptr;
        if (prevStateId != 0) {
            blendElapsedSec += dt;
            if (blendElapsedSec >= blendTotalSec) {
                prevStateId = 0;
            } else if (const auto* ps = asset.FindState(prevStateId)) {
                prevClip = GetClipForState(*ps);
                const f32 prevDur = (prevClip && prevClip->duration > 0.01f) ? prevClip->duration : 1.0f;
                prevTimeSec += dt * std::max(0.05f, ps->playRate);
                if (ps->loop) prevTimeSec = std::fmod(prevTimeSec, prevDur);
                else prevTimeSec = std::min(prevTimeSec, prevDur);
            }
        }

        if (!driveViewportRig || !reg || !currClip) return;

        // 3. Apply (with cross-fade blending) directly to live RigCtrl_* entities in the scene
        const f32 alpha = GetCrossFadeAlpha();
        auto view = reg->view<TagComponent, TransformComponent>();

        for (const auto& track : currClip->tracks) {
            Vec3 posB = Vec3::Zero(), rotB = Vec3::Zero(), sclB(1.0f, 1.0f, 1.0f);
            track.EvaluateTransform(activeTimeSec, posB, rotB, sclB);

            Vec3 finalPos = posB;
            Vec3 finalRot = rotB;
            Vec3 finalScl = sclB;

            if (prevClip && alpha < 0.999f) {
                const AnimTrack* prevTr = prevClip->FindTrackByBone(track.boneName);
                if (prevTr) {
                    Vec3 posA = posB, rotA = rotB, sclA = sclB;
                    prevTr->EvaluateTransform(prevTimeSec, posA, rotA, sclA);
                    finalPos = posA + (posB - posA) * alpha;
                    finalScl = sclA + (sclB - sclA) * alpha;
                    // Shortest-path angular blend per axis
                    finalRot = Vec3(
                        rotA.x + WrapAnglePi(rotB.x - rotA.x) * alpha,
                        rotA.y + WrapAnglePi(rotB.y - rotA.y) * alpha,
                        rotA.z + WrapAnglePi(rotB.z - rotA.z) * alpha);
                }
            }

            for (auto entity : view) {
                const auto& tag = view.get<TagComponent>(entity);
                if (tag.name == track.boneName || tag.name == ("RigCtrl_" + track.boneName)) {
                    auto& tc = view.get<TransformComponent>(entity);
                    tc.position = finalPos;
                    tc.rotation = finalRot;
                    tc.scale    = finalScl;
                    break;
                }
            }
        }
    }
};

// Shared bridge so InspectorPanel can connect any character entity to Anim Construct & Auto-Rig live playback
struct AnimConstructLiveBridge {
    static AnimConstructLiveBridge& Get() noexcept {
        static AnimConstructLiveBridge s_inst;
        return s_inst;
    }

    entt::entity boundEntity = entt::null;
    std::string  pendingLoadConstructPath;
    std::string  pendingDirectClipPath;
    entt::entity pendingBindRigEntity = entt::null;
    bool         pendingAutoBindRig   = false;
    bool         focusAnimStudioRequested = false;
    std::string  activeConstructName  = "Humanoid_AnimConstruct";
    std::string  activeStateName      = "Idle";

    void RequestLoadConstruct(entt::entity e, const std::string& path) {
        boundEntity              = e;
        pendingLoadConstructPath = path;
        pendingBindRigEntity     = e;
        pendingAutoBindRig       = true;
    }

    void RequestPlayDirectClip(entt::entity e, const std::string& clipPath) {
        boundEntity           = e;
        pendingDirectClipPath = clipPath;
        pendingBindRigEntity  = e;
        pendingAutoBindRig    = true;
    }

    void RequestAutoBindCharacter(entt::entity e) {
        boundEntity          = e;
        pendingBindRigEntity = e;
        pendingAutoBindRig   = true;
    }
};

} // namespace StrataEngine::Animation
