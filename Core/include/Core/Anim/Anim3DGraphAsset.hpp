#pragma once

#include "Core/Types.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Anim {

enum class TransitionOp : u8 {
    Greater = 0,
    Less,
    Equal,
    NotEqual
};

inline const char* TransitionOpName(TransitionOp op) noexcept {
    switch (op) {
        case TransitionOp::Greater:  return ">";
        case TransitionOp::Less:     return "<";
        case TransitionOp::Equal:    return "==";
        case TransitionOp::NotEqual: return "!=";
    }
    return ">";
}

struct Anim3DBlendPoint {
    f32         param = 0.0f;
    std::string clipName;
    i32         clipIndex = 0;
};

struct Anim3DState {
    u32         id              = 0;
    std::string name            = "State";
    std::string clipName        = "Idle";
    i32         clipIndex       = 0;
    f32         playbackSpeed   = 1.0f;
    f32         durationSec     = 1.0f;
    bool        looping         = true;
    bool        useBlendSpace1D = false;
    std::string blendParamName  = "Speed";
    std::vector<Anim3DBlendPoint> blendPoints;

    // Visual canvas coordinates
    f32 posX = 80.0f;
    f32 posY = 80.0f;
};

struct Anim3DTransition {
    u32          id                 = 0;
    u32          fromStateId        = 0;
    u32          toStateId          = 0;
    std::string  paramName          = "Speed";
    TransitionOp op                 = TransitionOp::Greater;
    f32          threshold          = 0.1f;
    f32          blendDuration      = 0.18f;
    bool         useInertialization = true; // GDC 2018 zero double-sampling pop-free blend
};

struct Anim3DNotify {
    u32         stateId   = 0;
    f32         timeRatio = 0.5f; // [0..1]
    std::string eventName = "Footstep";
};

struct Anim3DGraphAsset {
    std::string name = "Strata_3D_Locomotion";
    u32         entryStateId = 1;
    u32         nextId       = 1;

    std::vector<Anim3DState>      states;
    std::vector<Anim3DTransition> transitions;
    std::vector<Anim3DNotify>     notifies;
    std::unordered_map<std::string, f32> defaultParams;

    Anim3DState& AddState(const std::string& label, f32 x, f32 y) {
        Anim3DState s{};
        s.id = nextId++;
        s.name = label;
        s.clipName = label;
        s.posX = x;
        s.posY = y;
        states.push_back(std::move(s));
        return states.back();
    }

    Anim3DTransition& AddTransition(u32 fromId, u32 toId, const std::string& param,
                                    TransitionOp op, f32 threshold, f32 blendSec = 0.18f, bool inertialize = true) {
        Anim3DTransition t{};
        t.id = nextId++;
        t.fromStateId = fromId;
        t.toStateId = toId;
        t.paramName = param;
        t.op = op;
        t.threshold = threshold;
        t.blendDuration = blendSec;
        t.useInertialization = inertialize;
        transitions.push_back(std::move(t));
        return transitions.back();
    }

    Anim3DState* FindState(u32 id) noexcept {
        for (auto& s : states) if (s.id == id) return &s;
        return nullptr;
    }

    const Anim3DState* FindState(u32 id) const noexcept {
        for (const auto& s : states) if (s.id == id) return &s;
        return nullptr;
    }

    static Anim3DGraphAsset CreateDefaultLocomotionGraph() {
        Anim3DGraphAsset g;
        g.name = "Humanoid_3D_Locomotion";
        g.defaultParams["Speed"]       = 0.0f;
        g.defaultParams["IsAttacking"] = 0.0f;
        g.defaultParams["IsGrounded"]  = 1.0f;

        auto& idle = g.AddState("Idle", 40.0f, 110.0f);
        idle.clipIndex = 0; idle.durationSec = 1.6f;

        auto& loco = g.AddState("Locomotion (1D BS)", 290.0f, 40.0f);
        loco.clipName = "Walk_Run_BS";
        loco.durationSec = 0.85f;
        loco.useBlendSpace1D = true;
        loco.blendParamName = "Speed";
        loco.blendPoints = {
            { 0.0f, "Idle", 0 },
            { 0.5f, "Walk", 1 },
            { 1.0f, "Run",  2 }
        };

        auto& attack = g.AddState("Melee Attack", 290.0f, 210.0f);
        attack.clipIndex = 3; attack.durationSec = 0.55f; attack.looping = false;

        auto& jump = g.AddState("Jump / Air", 560.0f, 110.0f);
        jump.clipIndex = 4; jump.durationSec = 0.75f; jump.looping = false;

        g.entryStateId = idle.id;

        g.AddTransition(idle.id, loco.id,   "Speed",       TransitionOp::Greater, 0.08f, 0.16f, true);
        g.AddTransition(loco.id, idle.id,   "Speed",       TransitionOp::Less,    0.05f, 0.20f, true);
        g.AddTransition(idle.id, attack.id, "IsAttacking", TransitionOp::Greater, 0.50f, 0.10f, true);
        g.AddTransition(loco.id, attack.id, "IsAttacking", TransitionOp::Greater, 0.50f, 0.10f, true);
        g.AddTransition(attack.id, idle.id, "IsAttacking", TransitionOp::Less,    0.50f, 0.15f, true);
        g.AddTransition(loco.id, jump.id,   "IsGrounded",  TransitionOp::Less,    0.50f, 0.10f, true);
        g.AddTransition(jump.id, idle.id,   "IsGrounded",  TransitionOp::Greater, 0.50f, 0.14f, true);

        g.notifies.push_back({ loco.id,   0.25f, "Footstep_L" });
        g.notifies.push_back({ loco.id,   0.75f, "Footstep_R" });
        g.notifies.push_back({ attack.id, 0.45f, "MeleeHitbox_On" });
        return g;
    }

    static bool EvalCondition(f32 val, TransitionOp op, f32 thr) noexcept {
        switch (op) {
            case TransitionOp::Greater:  return val > thr;
            case TransitionOp::Less:     return val < thr;
            case TransitionOp::Equal:    return std::fabs(val - thr) < 1e-3f;
            case TransitionOp::NotEqual: return std::fabs(val - thr) >= 1e-3f;
        }
        return false;
    }

    // Steps the state machine and emits any Anim Notifies crossed during dt.
    void EvaluateStep(f32 dt,
                      const std::unordered_map<std::string, f32>& params,
                      u32& ioActiveStateId,
                      f32& ioStateTimeRatio,
                      std::vector<std::string>& outFiredNotifies,
                      u32* outLastTransitionId = nullptr) const
    {
        if (states.empty()) return;
        const Anim3DState* cur = FindState(ioActiveStateId);
        if (!cur) {
            ioActiveStateId = entryStateId;
            cur = FindState(ioActiveStateId);
            if (!cur) cur = &states.front();
            ioActiveStateId = cur->id;
            ioStateTimeRatio = 0.0f;
        }

        const f32 prevRatio = ioStateTimeRatio;
        const f32 dur = std::max(cur->durationSec, 0.05f);
        f32 nextRatio = prevRatio + (dt * cur->playbackSpeed) / dur;
        const bool wrapped = cur->looping && (nextRatio >= 1.0f);
        if (cur->looping) nextRatio -= std::floor(nextRatio);
        else              nextRatio = std::clamp(nextRatio, 0.0f, 1.0f);
        ioStateTimeRatio = nextRatio;

        // Fire notifies crossed on this frame
        for (const auto& n : notifies) {
            if (n.stateId != cur->id) continue;
            const bool crossed = (!wrapped && n.timeRatio > prevRatio && n.timeRatio <= nextRatio) ||
                                 (wrapped && (n.timeRatio > prevRatio || n.timeRatio <= nextRatio));
            if (crossed) outFiredNotifies.push_back(n.eventName);
        }

        // Evaluate outgoing transitions
        for (const auto& tr : transitions) {
            if (tr.fromStateId != cur->id) continue;
            auto it = params.find(tr.paramName);
            const f32 pv = (it != params.end()) ? it->second : 0.0f;
            if (EvalCondition(pv, tr.op, tr.threshold)) {
                ioActiveStateId = tr.toStateId;
                ioStateTimeRatio = 0.0f;
                if (outLastTransitionId) *outLastTransitionId = tr.id;
                break;
            }
        }
    }

    bool SaveToFile(const std::string& path) const {
        nlohmann::json j;
        j["name"] = name;
        j["entryStateId"] = entryStateId;
        j["defaultParams"] = defaultParams;

        auto& js = j["states"] = nlohmann::json::array();
        for (const auto& s : states) {
            nlohmann::json bp = nlohmann::json::array();
            for (const auto& p : s.blendPoints) {
                bp.push_back({ { "param", p.param }, { "clipName", p.clipName }, { "clipIndex", p.clipIndex } });
            }
            js.push_back({
                { "id", s.id }, { "name", s.name }, { "clipName", s.clipName }, { "clipIndex", s.clipIndex },
                { "playbackSpeed", s.playbackSpeed }, { "durationSec", s.durationSec }, { "looping", s.looping },
                { "useBlendSpace1D", s.useBlendSpace1D }, { "blendParamName", s.blendParamName },
                { "blendPoints", bp }, { "pos", { s.posX, s.posY } }
            });
        }

        auto& jt = j["transitions"] = nlohmann::json::array();
        for (const auto& t : transitions) {
            jt.push_back({
                { "id", t.id }, { "from", t.fromStateId }, { "to", t.toStateId },
                { "param", t.paramName }, { "op", static_cast<int>(t.op) }, { "threshold", t.threshold },
                { "blendDuration", t.blendDuration }, { "useInertialization", t.useInertialization }
            });
        }

        auto& jn = j["notifies"] = nlohmann::json::array();
        for (const auto& n : notifies) {
            jn.push_back({ { "stateId", n.stateId }, { "timeRatio", n.timeRatio }, { "eventName", n.eventName } });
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
            name = j.value("name", "Anim3DGraph");
            entryStateId = j.value("entryStateId", 1u);
            defaultParams.clear();
            if (j.contains("defaultParams") && j["defaultParams"].is_object()) {
                for (auto& [k, v] : j["defaultParams"].items()) defaultParams[k] = v.get<f32>();
            }
            states.clear(); transitions.clear(); notifies.clear(); nextId = 1;
            if (j.contains("states") && j["states"].is_array()) {
                for (const auto& s : j["states"]) {
                    Anim3DState st{};
                    st.id = s.value("id", nextId++);
                    nextId = std::max(nextId, st.id + 1);
                    st.name = s.value("name", "State");
                    st.clipName = s.value("clipName", st.name);
                    st.clipIndex = s.value("clipIndex", 0);
                    st.playbackSpeed = s.value("playbackSpeed", 1.0f);
                    st.durationSec = s.value("durationSec", 1.0f);
                    st.looping = s.value("looping", true);
                    st.useBlendSpace1D = s.value("useBlendSpace1D", false);
                    st.blendParamName = s.value("blendParamName", "Speed");
                    if (s.contains("pos") && s["pos"].size() == 2) { st.posX = s["pos"][0]; st.posY = s["pos"][1]; }
                    if (s.contains("blendPoints") && s["blendPoints"].is_array()) {
                        for (const auto& p : s["blendPoints"]) {
                            st.blendPoints.push_back({ p.value("param", 0.0f), p.value("clipName", ""), p.value("clipIndex", 0) });
                        }
                    }
                    states.push_back(std::move(st));
                }
            }
            if (j.contains("transitions") && j["transitions"].is_array()) {
                for (const auto& t : j["transitions"]) {
                    Anim3DTransition tr{};
                    tr.id = t.value("id", nextId++);
                    nextId = std::max(nextId, tr.id + 1);
                    tr.fromStateId = t.value("from", 0u);
                    tr.toStateId   = t.value("to", 0u);
                    tr.paramName   = t.value("param", "Speed");
                    tr.op          = static_cast<TransitionOp>(t.value("op", 0));
                    tr.threshold   = t.value("threshold", 0.1f);
                    tr.blendDuration = t.value("blendDuration", 0.18f);
                    tr.useInertialization = t.value("useInertialization", true);
                    transitions.push_back(std::move(tr));
                }
            }
            if (j.contains("notifies") && j["notifies"].is_array()) {
                for (const auto& n : j["notifies"]) {
                    notifies.push_back({ n.value("stateId", 0u), n.value("timeRatio", 0.5f), n.value("eventName", "Event") });
                }
            }
            return !states.empty();
        } catch (...) {
            return false;
        }
    }
};

} // namespace StrataEngine::Anim
