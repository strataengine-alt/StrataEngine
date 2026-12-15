#pragma once

#include "Core/ECS.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "EditorUI/panels/nodecode/NodeCodeTypes.hpp"
#include "Physics/JoltPhysicsBackend.hpp"

#include <entt/entt.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::LogicGraph {

struct BpNodeRuntimeState {
    bool        flipFlopIsA    = true;
    bool        doOnceFired    = false;
    i32         doNCounter     = 0;
    bool        gateOpen       = true;
    i32         multiGateIdx   = 0;
    i32         loopIndex      = 0;
    std::string loopElement;
    bool        breakRequested = false;

    bool        tlPlaying      = false;
    bool        tlReverse      = false;
    f32         tlTime         = 0.0f;
    f32         tlAlpha        = 0.0f;
    i32         lastTimerHandle = 0;

    BpValue     collectionVal{};
    i32         lastArrayIndex = -1;

    // BP5 Parte 2: Line Trace result cache
    bool         lastRayHit       = false;
    Vec3         lastRayHitPos    = Vec3::Zero();
    entt::entity lastRayHitEntity = entt::null;

    // BP6: Local Function return cache
    BpValue      lastCallReturnVal{};
};

struct FunctionCallFrame {
    std::string funcName;
    BpValue     arg0{};
    BpValue     arg1{};
    BpValue     returnVal{};
    bool        hasReturned = false;
};

struct PendingDelay {
    u32  nodeId    = 0;
    f32  remaining = 0.0f;
    bool nextTick  = false;
};

struct ActiveTimer {
    i32         handle    = 0;
    std::string eventName;
    f32         interval  = 1.0f;
    f32         remaining = 1.0f;
    bool        looping   = false;
};

class NodeCodeVM {
public:
    static constexpr u32 kWatchdogMaxSteps = 512u;
    static constexpr size_t kMaxCallDepth  = 16u;

    entt::entity boundEntity = entt::null;

    void Reset(bool clearScreenMessages = true) noexcept {
        nodeStates_.clear();
        runtimeVars_.clear();
        pendingOverrides_.clear();
        callStack_.clear();
        pendingDelays_.clear();
        activeTimers_.clear();
        activeLinkTimers_.clear();
        activeNodeTimers_.clear();
        nextTimerHandle_ = 1;
        lastWatchdogTripped_ = false;
        lastEventOtherEntity_ = entt::null;
        lastEventHitPos_ = Vec3::Zero();
        if (clearScreenMessages) ScreenMessageOverlay::Get().Clear();
    }

    static BpValue ParseOverrideValue(const std::string& raw) {
        BpValue val{};
        val.s = raw;
        val.b = (raw == "1" || raw == "true" || raw == "True" || raw == "TRUE");

        f32 vx = 0.0f, vy = 0.0f, vz = 0.0f;
        if (std::sscanf(raw.c_str(), "%f,%f,%f", &vx, &vy, &vz) == 3) {
            val.v = Vec3(vx, vy, vz);
            val.f = vx;
            val.i = static_cast<i32>(vx);
            return val;
        }

        try {
            val.f = std::stof(raw);
            val.i = static_cast<i32>(val.f);
            if (!val.b && std::abs(val.f) > 1e-5f) val.b = true;
        } catch (...) {
            val.f = 0.0f;
            val.i = 0;
        }
        return val;
    }

    void SetVariableOverrides(const std::unordered_map<std::string, std::string>& overrides) {
        pendingOverrides_ = overrides;
        for (const auto& [k, v] : pendingOverrides_) {
            runtimeVars_[k] = ParseOverrideValue(v);
        }
    }

    void InitVariables(const BpGraphData& g) {
        runtimeVars_.clear();
        for (const auto& v : g.variables) runtimeVars_[v.name] = v.defaultValue;
        for (const auto& [k, v] : pendingOverrides_) {
            runtimeVars_[k] = ParseOverrideValue(v);
        }
    }

    void UpdateTimers(f32 dt) noexcept {
        for (auto it = activeLinkTimers_.begin(); it != activeLinkTimers_.end(); ) {
            it->second -= dt;
            if (it->second <= 0.0f) it = activeLinkTimers_.erase(it);
            else ++it;
        }
        for (auto it = activeNodeTimers_.begin(); it != activeNodeTimers_.end(); ) {
            it->second -= dt;
            if (it->second <= 0.0f) it = activeNodeTimers_.erase(it);
            else ++it;
        }
    }

    void TickLatentActions(const BpGraphData& g, f32 dt) {
        std::vector<u32> finishedDelays;
        for (auto it = pendingDelays_.begin(); it != pendingDelays_.end(); ) {
            if (it->nextTick) {
                finishedDelays.push_back(it->nodeId);
                it = pendingDelays_.erase(it);
            } else {
                it->remaining -= dt;
                if (it->remaining <= 0.0f) {
                    finishedDelays.push_back(it->nodeId);
                    it = pendingDelays_.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (u32 nid : finishedDelays) {
            u32 steps = 0;
            activeNodeTimers_[nid] = 0.45f;
            FollowExec(g, nid, 0u, dt, steps);
        }

        std::vector<std::string> eventsToFire;
        for (auto it = activeTimers_.begin(); it != activeTimers_.end(); ) {
            it->remaining -= dt;
            if (it->remaining <= 0.0f) {
                eventsToFire.push_back(it->eventName);
                if (it->looping) {
                    it->remaining = std::max(0.05f, it->interval);
                    ++it;
                } else {
                    it = activeTimers_.erase(it);
                }
            } else {
                ++it;
            }
        }
        for (const auto& ev : eventsToFire) {
            TriggerEvent(g, BpNodeKind::CustomEvent, dt, ev);
        }

        for (const auto& n : g.nodes) {
            if (n.kind != BpNodeKind::Timeline) continue;
            auto& st = nodeStates_[n.id];
            if (!st.tlPlaying) continue;

            const f32 dur = std::max(0.05f, n.floatVal);
            st.tlTime += st.tlReverse ? -dt : dt;
            bool finished = false;
            if (st.tlTime >= dur) { st.tlTime = dur; finished = true; }
            if (st.tlTime <= 0.0f) { st.tlTime = 0.0f; finished = true; }
            st.tlAlpha = Clamp(st.tlTime / dur, 0.0f, 1.0f);

            u32 steps = 0;
            activeNodeTimers_[n.id] = 0.30f;
            FollowExec(g, n.id, 0u, dt, steps);
            if (finished) {
                st.tlPlaying = false;
                FollowExec(g, n.id, 1u, dt, steps);
            }
        }
    }

    bool IsLinkActive(u32 linkId) const noexcept {
        auto it = activeLinkTimers_.find(linkId);
        return it != activeLinkTimers_.end() && it->second > 0.0f;
    }

    bool IsNodeActive(u32 nodeId) const noexcept {
        auto it = activeNodeTimers_.find(nodeId);
        return it != activeNodeTimers_.end() && it->second > 0.0f;
    }

    void TriggerSignal(const BpGraphData& g, const std::string& signalName, f32 deltaSec = 0.016f) {
        if (signalName.empty()) return;
        lastWatchdogTripped_ = false;
        u32 stepCount = 0;
        for (const auto& n : g.nodes) {
            if (n.kind != BpNodeKind::OnSignal || n.strVal != signalName) continue;
            activeNodeTimers_[n.id] = 0.45f;
            if (const auto* l = g.FindExecOutputLink(n.id, 0)) {
                activeLinkTimers_[l->id] = 0.45f;
                ExecuteNode(g, l->toNode, l->toPin, deltaSec, stepCount);
            }
        }
    }

    void TriggerPhysicsEvent(const BpGraphData& g, BpNodeKind eventKind, entt::entity otherEntity,
                             const Vec3& hitPos, f32 deltaSec = 0.016f) {
        lastEventOtherEntity_ = otherEntity;
        lastEventHitPos_      = hitPos;
        TriggerEvent(g, eventKind, deltaSec);
    }

    void TriggerEvent(const BpGraphData& g, BpNodeKind eventKind, f32 deltaSec = 0.016f, const std::string& customName = {}) {
        if (eventKind == BpNodeKind::EventBeginPlay || runtimeVars_.empty()) InitVariables(g);
        lastWatchdogTripped_ = false;
        u32 stepCount = 0;
        for (const auto& n : g.nodes) {
            if (n.kind != eventKind) continue;
            if (eventKind == BpNodeKind::CustomEvent && !customName.empty() && n.strVal != customName) continue;

            activeNodeTimers_[n.id] = 0.45f;
            if (const auto* l = g.FindExecOutputLink(n.id, 0)) {
                activeLinkTimers_[l->id] = 0.45f;
                ExecuteNode(g, l->toNode, l->toPin, deltaSec, stepCount);
            }
        }
    }

private:
    entt::entity ResolveDefaultEntity() const noexcept {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return entt::null;
        if (boundEntity != entt::null && reg->valid(boundEntity)) return boundEntity;
        entt::entity sel = EditorContext::GetSelectedEntity();
        if (sel != entt::null && reg->valid(sel)) return sel;
        return entt::null;
    }

    entt::entity ResolveTargetPin(const BpGraphData& g, u32 nodeId, u32 targetPinIdx, f32 deltaSec, u32 depth = 0) {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return entt::null;
        if (g.FindInputLink(nodeId, targetPinIdx)) {
            BpValue def{};
            entt::entity linked = EvalInput(g, nodeId, targetPinIdx, deltaSec, def, depth).entity;
            if (linked != entt::null && reg->valid(linked)) return linked;
            return entt::null;
        }
        return ResolveDefaultEntity();
    }

    static std::vector<std::string> SplitCsv(const std::string& csv) {
        std::vector<std::string> out;
        std::stringstream ss(csv);
        std::string item;
        while (std::getline(ss, item, ',')) if (!item.empty()) out.push_back(item);
        return out;
    }

    static std::unordered_map<std::string, std::string> ParseKvCsv(const std::string& csv) {
        std::unordered_map<std::string, std::string> out;
        for (const auto& pairStr : SplitCsv(csv)) {
            size_t sep = pairStr.find(':');
            if (sep != std::string::npos && sep > 0) {
                out[pairStr.substr(0, sep)] = pairStr.substr(sep + 1);
            } else {
                out[pairStr] = "";
            }
        }
        return out;
    }

    static std::string ReplacePlaceholder(std::string tpl, const std::string& token, const std::string& val) {
        size_t pos = 0;
        while ((pos = tpl.find(token, pos)) != std::string::npos) {
            tpl.replace(pos, token.size(), val);
            pos += val.size();
        }
        return tpl;
    }

    BpValue EvalInput(const BpGraphData& g, u32 nodeId, u32 inPinIdx, f32 deltaSec, const BpValue& fallback, u32 depth = 0) {
        if (depth > 32) return fallback;
        const auto* link = g.FindInputLink(nodeId, inPinIdx);
        if (!link) return fallback;
        return EvalOutput(g, link->fromNode, link->fromPin, deltaSec, depth + 1);
    }

    BpValue EvalOutput(const BpGraphData& g, u32 nodeId, u32 outPinIdx, f32 deltaSec, u32 depth = 0) {
        BpValue v{};
        if (depth > 32) return v;
        const auto* n = g.FindNode(nodeId);
        if (!n) return v;

        auto inF   = [&](u32 pin, f32 def) -> f32 { BpValue d{}; d.f = def; return EvalInput(g, nodeId, pin, deltaSec, d, depth).AsFloat(); };
        auto inI   = [&](u32 pin, i32 def) -> i32 { BpValue d{}; d.i = def; return EvalInput(g, nodeId, pin, deltaSec, d, depth).AsInt(); };
        auto inB   = [&](u32 pin, bool def) -> bool { BpValue d{}; d.b = def; return EvalInput(g, nodeId, pin, deltaSec, d, depth).AsBool(); };
        auto inV   = [&](u32 pin, const Vec3& def) -> Vec3 { BpValue d{}; d.v = def; return EvalInput(g, nodeId, pin, deltaSec, d, depth).AsVec3(); };
        auto inS   = [&](u32 pin, const std::string& def) -> std::string { BpValue d{}; d.s = def; return EvalInput(g, nodeId, pin, deltaSec, d, depth).AsString(); };
        auto inArr = [&](u32 pin, const std::string& defCsv) -> std::vector<std::string> {
            BpValue d{}; d.arr = SplitCsv(defCsv);
            return EvalInput(g, nodeId, pin, deltaSec, d, depth).arr;
        };
        auto inSet = [&](u32 pin, const std::string& defCsv) -> std::vector<std::string> {
            BpValue d{};
            for (const auto& it : SplitCsv(defCsv)) {
                if (std::find(d.set.begin(), d.set.end(), it) == d.set.end()) d.set.push_back(it);
            }
            return EvalInput(g, nodeId, pin, deltaSec, d, depth).set;
        };
        auto inMap = [&](u32 pin, const std::string& defCsv) -> std::unordered_map<std::string, std::string> {
            BpValue d{}; d.map = ParseKvCsv(defCsv);
            return EvalInput(g, nodeId, pin, deltaSec, d, depth).map;
        };

        const auto& st = nodeStates_[nodeId];
        switch (n->kind) {
            case BpNodeKind::FunctionEntry:
                if (!callStack_.empty()) {
                    if (outPinIdx == 1) v = callStack_.back().arg0;
                    else if (outPinIdx == 2) v = callStack_.back().arg1;
                }
                break;
            case BpNodeKind::CallFunction:
                if (outPinIdx == 1) v = st.lastCallReturnVal;
                break;
            case BpNodeKind::EventTick:          if (outPinIdx == 1) v.f = deltaSec; break;
            case BpNodeKind::EventDamage:        if (outPinIdx == 1) v.f = 25.0f; break;
            case BpNodeKind::EventActorBeginOverlap:
            case BpNodeKind::EventActorEndOverlap:
                if (outPinIdx == 1) v.entity = lastEventOtherEntity_;
                break;
            case BpNodeKind::EventHit:
                if (outPinIdx == 1) v.v = lastEventHitPos_;
                else if (outPinIdx == 2) v.entity = lastEventOtherEntity_;
                break;
            case BpNodeKind::LineTrace:
                if (outPinIdx == 1) v.b = st.lastRayHit;
                else if (outPinIdx == 2) v.v = st.lastRayHitPos;
                else if (outPinIdx == 3) v.entity = st.lastRayHitEntity;
                break;
            case BpNodeKind::FlipFlop:           if (outPinIdx == 2) v.b = st.flipFlopIsA; break;
            case BpNodeKind::DoN:                if (outPinIdx == 1) v.i = st.doNCounter; break;
            case BpNodeKind::Timeline:           if (outPinIdx == 2) v.f = st.tlAlpha; break;
            case BpNodeKind::SetTimerByEvent:    if (outPinIdx == 1) v.i = st.lastTimerHandle; break;
            case BpNodeKind::ForLoop:
            case BpNodeKind::ForLoopWithBreak:   if (outPinIdx == 1) v.i = st.loopIndex; break;
            case BpNodeKind::ForEachLoop:
                if (outPinIdx == 1) v.s = st.loopElement;
                if (outPinIdx == 2) v.i = st.loopIndex;
                break;

            // Strata Flow: Scene Entity References
            case BpNodeKind::GetSelf:
                v.entity = ResolveDefaultEntity();
                break;
            case BpNodeKind::FindEntityByName: {
                auto* reg = EditorContext::GetRegistry();
                std::string targetName = inS(0, n->strVal);
                if (reg && !targetName.empty()) {
                    for (auto [e, tag] : reg->view<TagComponent>().each()) {
                        if (tag.name == targetName) { v.entity = e; break; }
                    }
                }
                break;
            }
            case BpNodeKind::FindEntityByTag: {
                auto* reg = EditorContext::GetRegistry();
                std::string targetTag = inS(0, n->strVal);
                if (reg && !targetTag.empty()) {
                    for (auto [e, tag] : reg->view<TagComponent>().each()) {
                        if (tag.tag == targetTag) { v.entity = e; break; }
                    }
                }
                break;
            }

            // Gameplay ECS Getters (Target pin 0)
            case BpNodeKind::GetActorLocation: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 0u, deltaSec, depth);
                if (reg && e != entt::null) {
                    if (const auto* tr = reg->try_get<TransformComponent>(e)) v.v = tr->position;
                }
                break;
            }
            case BpNodeKind::GetActorRotation: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 0u, deltaSec, depth);
                if (reg && e != entt::null) {
                    if (const auto* tr = reg->try_get<TransformComponent>(e)) {
                        v.v = Vec3(RadToDeg(tr->rotation.x), RadToDeg(tr->rotation.y), RadToDeg(tr->rotation.z));
                    }
                }
                break;
            }
            case BpNodeKind::GetActorScale: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 0u, deltaSec, depth);
                if (reg && e != entt::null) {
                    if (const auto* tr = reg->try_get<TransformComponent>(e)) v.v = tr->scale;
                }
                break;
            }

            // Collections
            case BpNodeKind::MakeArray: {
                if (g.FindInputLink(nodeId, 0) || g.FindInputLink(nodeId, 1) || g.FindInputLink(nodeId, 2)) {
                    for (u32 p = 0; p < 3; ++p) if (g.FindInputLink(nodeId, p)) v.arr.push_back(inS(p, ""));
                } else v.arr = SplitCsv(n->strVal);
                break;
            }
            case BpNodeKind::ArrayGet: {
                auto arr = inArr(0, n->strVal);
                i32 idx  = inI(1, n->intA);
                if (idx >= 0 && static_cast<size_t>(idx) < arr.size()) v.s = arr[static_cast<size_t>(idx)];
                break;
            }
            case BpNodeKind::ArrayAdd:
                if (outPinIdx == 1) v = st.collectionVal;
                else if (outPinIdx == 2) v.i = st.lastArrayIndex;
                break;
            case BpNodeKind::ArrayRemoveIndex:
            case BpNodeKind::ArrayClear:
                if (outPinIdx == 1) v = st.collectionVal;
                break;
            case BpNodeKind::ArrayLength:
                v.i = static_cast<i32>(inArr(0, n->strVal).size());
                break;
            case BpNodeKind::ArrayContains: {
                auto arr = inArr(0, n->strVal);
                std::string target = inS(1, n->strValB);
                v.b = (std::find(arr.begin(), arr.end(), target) != arr.end());
                break;
            }
            case BpNodeKind::ArrayFind: {
                auto arr = inArr(0, n->strVal);
                std::string target = inS(1, n->strValB);
                auto it = std::find(arr.begin(), arr.end(), target);
                v.i = (it != arr.end()) ? static_cast<i32>(std::distance(arr.begin(), it)) : -1;
                break;
            }
            case BpNodeKind::MakeSet: {
                if (g.FindInputLink(nodeId, 0) || g.FindInputLink(nodeId, 1) || g.FindInputLink(nodeId, 2)) {
                    for (u32 p = 0; p < 3; ++p) {
                        if (!g.FindInputLink(nodeId, p)) continue;
                        std::string item = inS(p, "");
                        if (std::find(v.set.begin(), v.set.end(), item) == v.set.end()) v.set.push_back(std::move(item));
                    }
                } else {
                    for (const auto& item : SplitCsv(n->strVal)) {
                        if (std::find(v.set.begin(), v.set.end(), item) == v.set.end()) v.set.push_back(item);
                    }
                }
                break;
            }
            case BpNodeKind::SetAdd:
            case BpNodeKind::SetRemove:
                if (outPinIdx == 1) v = st.collectionVal;
                break;
            case BpNodeKind::SetContains: {
                auto s = inSet(0, n->strVal);
                std::string target = inS(1, n->strValB);
                v.b = (std::find(s.begin(), s.end(), target) != s.end());
                break;
            }
            case BpNodeKind::SetLength:
                v.i = static_cast<i32>(inSet(0, n->strVal).size());
                break;
            case BpNodeKind::MakeMap: {
                v.map = ParseKvCsv(n->strVal);
                if (g.FindInputLink(nodeId, 0) || g.FindInputLink(nodeId, 1)) v.map[inS(0, n->strVal)] = inS(1, n->strValB);
                break;
            }
            case BpNodeKind::MapAdd:
            case BpNodeKind::MapRemove:
                if (outPinIdx == 1) v = st.collectionVal;
                break;
            case BpNodeKind::MapFind: {
                auto m = inMap(0, n->strVal);
                std::string key = inS(1, n->strValB);
                auto it = m.find(key);
                if (outPinIdx == 0) v.b = (it != m.end());
                else if (outPinIdx == 1 && it != m.end()) v.s = it->second;
                break;
            }
            case BpNodeKind::MapLength:
                v.i = static_cast<i32>(inMap(0, n->strVal).size());
                break;

            case BpNodeKind::Select: {
                bool cond = inB(0, n->boolVal);
                BpValue defA{}; defA.s = n->strVal;
                BpValue defB{}; defB.s = n->strValB;
                v = cond ? EvalInput(g, nodeId, 1, deltaSec, defA, depth) : EvalInput(g, nodeId, 2, deltaSec, defB, depth);
                break;
            }
            case BpNodeKind::StringAppend:
                v.s = inS(0, n->strVal) + inS(1, n->strValB);
                break;
            case BpNodeKind::FormatText: {
                std::string tpl = inS(0, n->strVal);
                std::string arg = inS(1, n->strValB);
                tpl = ReplacePlaceholder(tpl, "{0}", arg);
                tpl = ReplacePlaceholder(tpl, "{Val}", arg);
                v.s = std::move(tpl);
                break;
            }
            case BpNodeKind::GetVariable:
            case BpNodeKind::SetVariable: {
                auto it = runtimeVars_.find(n->varName);
                if (it != runtimeVars_.end()) v = it->second;
                break;
            }
            case BpNodeKind::IsValid:
                v.b = (ResolveTargetPin(g, nodeId, 0u, deltaSec, depth) != entt::null);
                break;
            case BpNodeKind::MakeVec3:
                v.v = Vec3(inF(0, n->vecVal.x), inF(1, n->vecVal.y), inF(2, n->vecVal.z));
                break;
            case BpNodeKind::BreakVec3: {
                Vec3 vec = inV(0, n->vecVal);
                if (outPinIdx == 0) v.f = vec.x;
                else if (outPinIdx == 1) v.f = vec.y;
                else v.f = vec.z;
                break;
            }
            case BpNodeKind::MathAdd:      v.f = inF(0, n->floatVal) + inF(1, n->floatValB); break;
            case BpNodeKind::MathSubtract: v.f = inF(0, n->floatVal) - inF(1, n->floatValB); break;
            case BpNodeKind::MathMultiply: v.f = inF(0, n->floatVal) * inF(1, n->floatValB); break;
            case BpNodeKind::MathDivide: {
                f32 denom = inF(1, n->floatValB);
                v.f = inF(0, n->floatVal) / (std::abs(denom) > 1e-5f ? denom : 1e-5f);
                break;
            }
            case BpNodeKind::CompareEqual:    v.b = std::abs(inF(0, n->floatVal) - inF(1, n->floatValB)) < 1e-4f; break;
            case BpNodeKind::CompareNotEqual: v.b = std::abs(inF(0, n->floatVal) - inF(1, n->floatValB)) >= 1e-4f; break;
            case BpNodeKind::CompareGreater:  v.b = inF(0, n->floatVal) > inF(1, n->floatValB); break;
            case BpNodeKind::CompareLess:     v.b = inF(0, n->floatVal) < inF(1, n->floatValB); break;
            case BpNodeKind::LogicAnd:        v.b = inB(0, n->boolVal) && inB(1, true); break;
            case BpNodeKind::LogicOr:         v.b = inB(0, n->boolVal) || inB(1, false); break;
            case BpNodeKind::LogicNot:        v.b = !inB(0, n->boolVal); break;
            case BpNodeKind::LogicXor:        v.b = (inB(0, n->boolVal) != inB(1, false)); break;
            case BpNodeKind::MathClamp:       v.f = Clamp(inF(0, n->floatVal), inF(1, 0.0f), inF(2, 1.0f)); break;
            case BpNodeKind::MathLerp:        v.f = Lerp(inF(0, n->floatVal), inF(1, n->floatValB), Clamp(inF(2, 0.5f), 0.0f, 1.0f)); break;
            case BpNodeKind::MapRangeClamped: {
                f32 val = inF(0, 0.5f), rangeInA = inF(1, 0.0f), rangeInB = inF(2, 1.0f), outA = inF(3, 0.0f), outB = inF(4, 100.0f);
                f32 t = (std::abs(rangeInB - rangeInA) > 1e-5f) ? Clamp((val - rangeInA) / (rangeInB - rangeInA), 0.0f, 1.0f) : 0.0f;
                v.f = Lerp(outA, outB, t);
                break;
            }
            case BpNodeKind::RandomFloatInRange: {
                f32 lo = inF(0, n->floatVal), hi = inF(1, n->floatValB);
                v.f = Lerp(lo, hi, static_cast<f32>(std::rand()) / static_cast<f32>(RAND_MAX));
                break;
            }
            case BpNodeKind::RandomIntInRange: {
                i32 lo = inI(0, n->intA), hi = inI(1, n->intB);
                if (hi < lo) std::swap(lo, hi);
                v.i = lo + (std::rand() % std::max(1, hi - lo + 1));
                break;
            }
            case BpNodeKind::VectorLength:    v.f = inV(0, n->vecVal).Length(); break;
            case BpNodeKind::VectorDistance:  v.f = (inV(0, Vec3::Zero()) - inV(1, n->vecVal)).Length(); break;
            case BpNodeKind::VectorNormalize: v.v = inV(0, Vec3::Up()).Normalized(); break;
            case BpNodeKind::DotProduct:      v.f = inV(0, Vec3::Up()).Dot(inV(1, Vec3::Up())); break;
            case BpNodeKind::CrossProduct:    v.v = inV(0, Vec3::Right()).Cross(inV(1, Vec3::Up())); break;
            case BpNodeKind::FindLookAtRotation: {
                Vec3 d = (inV(1, Vec3(0, 0, -1)) - inV(0, Vec3::Zero())).Normalized();
                v.v = Vec3(RadToDeg(std::asin(Clamp(d.y, -1.0f, 1.0f))), RadToDeg(std::atan2(-d.x, -d.z)), 0.0f);
                break;
            }
            default:
                break;
        }
        return v;
    }

    void FollowExec(const BpGraphData& g, u32 fromNode, u32 fromPin, f32 deltaSec, u32& stepCount) {
        if (const auto* l = g.FindExecOutputLink(fromNode, fromPin)) {
            activeLinkTimers_[l->id] = 0.45f;
            ExecuteNode(g, l->toNode, l->toPin, deltaSec, stepCount);
        }
    }

    void ExecuteNode(const BpGraphData& g, u32 nodeId, u32 inPinIdx, f32 deltaSec, u32& stepCount) {
        if (++stepCount > kWatchdogMaxSteps) {
            if (!lastWatchdogTripped_) {
                lastWatchdogTripped_ = true;
                ConsolePanel::LogWarning("[NodeCode VM] Watchdog detuvo un bucle infinito (>512 pasos) en Nodo #" + std::to_string(nodeId));
            }
            return;
        }

        const auto* n = g.FindNode(nodeId);
        if (!n) return;

        activeNodeTimers_[nodeId] = 0.45f;
        auto& st = nodeStates_[nodeId];

        switch (n->kind) {
            // BP6: Local Functions
            case BpNodeKind::CallFunction: {
                if (callStack_.size() >= kMaxCallDepth) {
                    ConsolePanel::LogWarning("[NodeCode VM] Max recursion depth reached calling function '" + n->strVal + "'");
                    FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                    break;
                }
                BpValue defA{}; defA.f = n->floatVal;
                BpValue defB{}; defB.f = n->floatValB;
                BpValue arg0 = EvalInput(g, nodeId, 1, deltaSec, defA);
                BpValue arg1 = EvalInput(g, nodeId, 2, deltaSec, defB);

                st.lastCallReturnVal = BpValue{};
                for (const auto& fn : g.nodes) {
                    if (fn.kind == BpNodeKind::FunctionEntry && fn.strVal == n->strVal) {
                        FunctionCallFrame frame{};
                        frame.funcName = n->strVal;
                        frame.arg0     = std::move(arg0);
                        frame.arg1     = std::move(arg1);
                        callStack_.push_back(std::move(frame));

                        activeNodeTimers_[fn.id] = 0.45f;
                        FollowExec(g, fn.id, 0u, deltaSec, stepCount);

                        if (!callStack_.empty()) {
                            st.lastCallReturnVal = callStack_.back().returnVal;
                            callStack_.pop_back();
                        }
                        break;
                    }
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::FunctionReturn: {
                if (!callStack_.empty()) {
                    BpValue defRet{}; defRet.f = n->floatVal;
                    callStack_.back().returnVal   = EvalInput(g, nodeId, 1, deltaSec, defRet);
                    callStack_.back().hasReturned = true;
                }
                break;
            }

            // BP5 Parte 2: Physics Jolt Actions
            case BpNodeKind::AddImpulse: {
                entt::entity e = ResolveTargetPin(g, nodeId, 2u, deltaSec);
                if (auto* phys = Physics::JoltPhysicsBackend::GetActive(); phys && e != entt::null) {
                    BpValue defV{}; defV.v = n->vecVal;
                    phys->AddImpulse(e, EvalInput(g, nodeId, 1, deltaSec, defV).AsVec3());
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::AddForce: {
                entt::entity e = ResolveTargetPin(g, nodeId, 2u, deltaSec);
                if (auto* phys = Physics::JoltPhysicsBackend::GetActive(); phys && e != entt::null) {
                    BpValue defV{}; defV.v = n->vecVal;
                    phys->AddForce(e, EvalInput(g, nodeId, 1, deltaSec, defV).AsVec3());
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::SetSimulatePhysics: {
                entt::entity e = ResolveTargetPin(g, nodeId, 2u, deltaSec);
                if (auto* phys = Physics::JoltPhysicsBackend::GetActive(); phys && e != entt::null) {
                    BpValue defB{}; defB.b = n->boolVal;
                    phys->SetSimulatePhysics(e, EvalInput(g, nodeId, 1, deltaSec, defB).AsBool());
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::LineTrace: {
                st.lastRayHit       = false;
                st.lastRayHitPos    = Vec3::Zero();
                st.lastRayHitEntity = entt::null;

                if (auto* phys = Physics::JoltPhysicsBackend::GetActive()) {
                    Vec3 defOrigin = Vec3::Zero();
                    entt::entity selfEnt = ResolveDefaultEntity();
                    if (auto* reg = EditorContext::GetRegistry(); reg && selfEnt != entt::null) {
                        if (const auto* tr = reg->try_get<TransformComponent>(selfEnt)) defOrigin = tr->position;
                    }
                    BpValue dOrg{}; dOrg.v = defOrigin;
                    BpValue dDir{}; dDir.v = n->vecVal;
                    BpValue dLen{}; dLen.f = n->floatVal;

                    Vec3 origin = EvalInput(g, nodeId, 1, deltaSec, dOrg).AsVec3();
                    Vec3 dir    = EvalInput(g, nodeId, 2, deltaSec, dDir).AsVec3();
                    f32  maxLen = std::max(0.05f, EvalInput(g, nodeId, 3, deltaSec, dLen).AsFloat());

                    auto hit = phys->Raycast(origin, dir, maxLen, n->flagA, n->flagB ? selfEnt : entt::null);
                    st.lastRayHit       = hit.hit;
                    st.lastRayHitPos    = hit.hitPosition;
                    st.lastRayHitEntity = hit.hitEntity;
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }

            // Strata Flow: Emit Signal
            case BpNodeKind::EmitSignal: {
                BpValue defS{}; defS.s = n->strVal;
                SignalBus::Get().Emit(EvalInput(g, nodeId, 1, deltaSec, defS).AsString());
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }

            // Gameplay ECS Actions (con soporte de pin Target opcional)
            case BpNodeKind::SetActorLocation: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 2u, deltaSec);
                if (reg && e != entt::null) {
                    if (auto* tr = reg->try_get<TransformComponent>(e)) {
                        BpValue defV{}; defV.v = n->vecVal;
                        tr->position = EvalInput(g, nodeId, 1, deltaSec, defV).AsVec3();
                        tr->shadowCacheDirty = true;
                    }
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::AddActorWorldOffset: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 2u, deltaSec);
                if (reg && e != entt::null) {
                    if (auto* tr = reg->try_get<TransformComponent>(e)) {
                        BpValue defV{}; defV.v = n->vecVal;
                        Vec3 delta = EvalInput(g, nodeId, 1, deltaSec, defV).AsVec3();
                        tr->position += delta * (n->flagA ? deltaSec : 1.0f);
                        tr->shadowCacheDirty = true;
                    }
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::SetActorRotation: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 2u, deltaSec);
                if (reg && e != entt::null) {
                    if (auto* tr = reg->try_get<TransformComponent>(e)) {
                        BpValue defV{}; defV.v = n->vecVal;
                        Vec3 deg = EvalInput(g, nodeId, 1, deltaSec, defV).AsVec3();
                        tr->rotation = Vec3(DegToRad(deg.x), DegToRad(deg.y), DegToRad(deg.z));
                        tr->shadowCacheDirty = true;
                    }
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::AddActorLocalRotation: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 2u, deltaSec);
                if (reg && e != entt::null) {
                    if (auto* tr = reg->try_get<TransformComponent>(e)) {
                        BpValue defV{}; defV.v = n->vecVal;
                        Vec3 deg = EvalInput(g, nodeId, 1, deltaSec, defV).AsVec3();
                        const f32 scaleDt = n->flagA ? deltaSec : 1.0f;
                        tr->rotation += Vec3(DegToRad(deg.x), DegToRad(deg.y), DegToRad(deg.z)) * scaleDt;
                        tr->shadowCacheDirty = true;
                    }
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::SetActorScale: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 2u, deltaSec);
                if (reg && e != entt::null) {
                    if (auto* tr = reg->try_get<TransformComponent>(e)) {
                        BpValue defV{}; defV.v = n->vecVal;
                        tr->scale = EvalInput(g, nodeId, 1, deltaSec, defV).AsVec3();
                        tr->shadowCacheDirty = true;
                    }
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::SetMaterialColor: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 2u, deltaSec);
                if (reg && e != entt::null) {
                    auto& mat = reg->get_or_emplace<MaterialComponent>(e);
                    BpValue defC{}; defC.v = n->colorVal;
                    mat.albedo = EvalInput(g, nodeId, 1, deltaSec, defC).AsVec3();
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::SetMaterialScalar: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 2u, deltaSec);
                if (reg && e != entt::null) {
                    auto& mat = reg->get_or_emplace<MaterialComponent>(e);
                    BpValue defF{}; defF.f = n->floatVal;
                    f32 val = EvalInput(g, nodeId, 1, deltaSec, defF).AsFloat();
                    if (n->intA == 0)      mat.metallic = Clamp(val, 0.0f, 1.0f);
                    else if (n->intA == 1) mat.roughness = Clamp(val, 0.05f, 1.0f);
                    else                   mat.emissiveIntensity = std::max(0.0f, val);
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::PlaySound: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 3u, deltaSec);
                if (reg && e != entt::null) {
                    auto& aud = reg->get_or_emplace<AudioSourceComponent>(e);
                    BpValue dVol{}; dVol.f = n->floatVal;
                    BpValue dPit{}; dPit.f = n->floatValB;
                    aud.volume = Clamp(EvalInput(g, nodeId, 1, deltaSec, dVol).AsFloat(), 0.0f, 2.0f);
                    aud.pitch  = Clamp(EvalInput(g, nodeId, 2, deltaSec, dPit).AsFloat(), 0.25f, 2.0f);
                    aud.playRequested = true;
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::StopSound: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 1u, deltaSec);
                if (reg && e != entt::null) {
                    if (auto* aud = reg->try_get<AudioSourceComponent>(e)) aud->stopRequested = true;
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::SpawnPrefab: {
                BpValue defP{}; defP.s = n->strVal;
                BpValue defL{}; defL.v = n->vecVal;
                std::string path = EvalInput(g, nodeId, 1, deltaSec, defP).AsString();
                Vec3 loc = EvalInput(g, nodeId, 2, deltaSec, defL).AsVec3();
                if (!path.empty()) {
                    entt::entity spawned = EditorContext::SpawnPrefab(path);
                    auto* reg = EditorContext::GetRegistry();
                    if (reg && spawned != entt::null && reg->valid(spawned)) {
                        if (auto* tr = reg->try_get<TransformComponent>(spawned)) {
                            tr->position = loc;
                            tr->shadowCacheDirty = true;
                        }
                    }
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::DestroyActor: {
                auto* reg = EditorContext::GetRegistry();
                entt::entity e = ResolveTargetPin(g, nodeId, 1u, deltaSec);
                if (reg && e != entt::null && reg->valid(e)) {
                    bool locked = false;
                    if (const auto* tag = reg->try_get<TagComponent>(e)) locked = tag->locked;
                    if (!locked) {
                        reg->destroy(e);
                        if (boundEntity == e) boundEntity = entt::null;
                    }
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }

            // Collections
            case BpNodeKind::ArrayAdd: {
                BpValue defArr{}; defArr.arr = SplitCsv(n->strVal);
                BpValue defItem{}; defItem.s = n->strValB;
                st.collectionVal.arr = EvalInput(g, nodeId, 1, deltaSec, defArr).arr;
                st.collectionVal.arr.push_back(EvalInput(g, nodeId, 2, deltaSec, defItem).AsString());
                st.lastArrayIndex = static_cast<i32>(st.collectionVal.arr.size()) - 1;
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::ArrayRemoveIndex: {
                BpValue defArr{}; defArr.arr = SplitCsv(n->strVal);
                BpValue defIdx{}; defIdx.i = n->intA;
                st.collectionVal.arr = EvalInput(g, nodeId, 1, deltaSec, defArr).arr;
                i32 idx = EvalInput(g, nodeId, 2, deltaSec, defIdx).AsInt();
                if (idx >= 0 && static_cast<size_t>(idx) < st.collectionVal.arr.size()) {
                    st.collectionVal.arr.erase(st.collectionVal.arr.begin() + idx);
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::ArrayClear: {
                st.collectionVal.arr.clear();
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::SetAdd: {
                BpValue defSet{};
                for (const auto& it : SplitCsv(n->strVal)) {
                    if (std::find(defSet.set.begin(), defSet.set.end(), it) == defSet.set.end()) defSet.set.push_back(it);
                }
                BpValue defItem{}; defItem.s = n->strValB;
                st.collectionVal.set = EvalInput(g, nodeId, 1, deltaSec, defSet).set;
                std::string item = EvalInput(g, nodeId, 2, deltaSec, defItem).AsString();
                if (std::find(st.collectionVal.set.begin(), st.collectionVal.set.end(), item) == st.collectionVal.set.end()) {
                    st.collectionVal.set.push_back(std::move(item));
                }
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::SetRemove: {
                BpValue defSet{};
                for (const auto& it : SplitCsv(n->strVal)) {
                    if (std::find(defSet.set.begin(), defSet.set.end(), it) == defSet.set.end()) defSet.set.push_back(it);
                }
                BpValue defItem{}; defItem.s = n->strValB;
                st.collectionVal.set = EvalInput(g, nodeId, 1, deltaSec, defSet).set;
                std::string item = EvalInput(g, nodeId, 2, deltaSec, defItem).AsString();
                st.collectionVal.set.erase(std::remove(st.collectionVal.set.begin(), st.collectionVal.set.end(), item), st.collectionVal.set.end());
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::MapAdd: {
                BpValue defMap{}; defMap.map = ParseKvCsv(n->strVal);
                BpValue defKey{}; defKey.s = n->strVal;
                BpValue defVal{}; defVal.s = n->strValB;
                st.collectionVal.map = EvalInput(g, nodeId, 1, deltaSec, defMap).map;
                std::string k = EvalInput(g, nodeId, 2, deltaSec, defKey).AsString();
                std::string val = EvalInput(g, nodeId, 3, deltaSec, defVal).AsString();
                st.collectionVal.map[k] = val;
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::MapRemove: {
                BpValue defMap{}; defMap.map = ParseKvCsv(n->strVal);
                BpValue defKey{}; defKey.s = n->strValB;
                st.collectionVal.map = EvalInput(g, nodeId, 1, deltaSec, defMap).map;
                st.collectionVal.map.erase(EvalInput(g, nodeId, 2, deltaSec, defKey).AsString());
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }

            case BpNodeKind::Delay: {
                BpValue d{}; d.f = n->floatVal;
                f32 dur = std::max(0.01f, EvalInput(g, nodeId, 1, deltaSec, d).AsFloat());
                bool alreadyPending = false;
                for (const auto& pd : pendingDelays_) if (pd.nodeId == nodeId) { alreadyPending = true; break; }
                if (!alreadyPending) pendingDelays_.push_back({ nodeId, dur, false });
                break;
            }
            case BpNodeKind::RetriggerableDelay: {
                BpValue d{}; d.f = n->floatVal;
                f32 dur = std::max(0.01f, EvalInput(g, nodeId, 1, deltaSec, d).AsFloat());
                bool found = false;
                for (auto& pd : pendingDelays_) {
                    if (pd.nodeId == nodeId) { pd.remaining = dur; found = true; break; }
                }
                if (!found) pendingDelays_.push_back({ nodeId, dur, false });
                break;
            }
            case BpNodeKind::DelayUntilNextTick:
                pendingDelays_.push_back({ nodeId, 0.0f, true });
                break;
            case BpNodeKind::Timeline:
                if (inPinIdx == 0u)      { st.tlPlaying = true;  st.tlReverse = false; }
                else if (inPinIdx == 1u) { st.tlPlaying = false; }
                else if (inPinIdx == 2u) { st.tlPlaying = true;  st.tlReverse = true; }
                break;
            case BpNodeKind::SetTimerByEvent: {
                BpValue dTime{}; dTime.f = n->floatVal;
                BpValue dLoop{}; dLoop.b = n->flagA;
                f32 interval = std::max(0.05f, EvalInput(g, nodeId, 1, deltaSec, dTime).AsFloat());
                bool looping = EvalInput(g, nodeId, 2, deltaSec, dLoop).AsBool();
                i32 handle   = nextTimerHandle_++;
                st.lastTimerHandle = handle;
                activeTimers_.push_back({ handle, n->strVal, interval, interval, looping });
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::ClearTimerByHandle: {
                BpValue dH{}; dH.i = n->intA;
                i32 h = EvalInput(g, nodeId, 1, deltaSec, dH).AsInt();
                activeTimers_.erase(std::remove_if(activeTimers_.begin(), activeTimers_.end(),
                    [&](const ActiveTimer& t) { return t.handle == h; }), activeTimers_.end());
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::SetVariable: {
                BpValue def{}; def.f = n->floatVal; def.i = n->intA; def.b = n->boolVal; def.s = n->strVal; def.v = n->vecVal;
                runtimeVars_[n->varName] = EvalInput(g, nodeId, 1, deltaSec, def);
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::Branch: {
                BpValue def{}; def.b = n->boolVal;
                FollowExec(g, nodeId, EvalInput(g, nodeId, 1, deltaSec, def).AsBool() ? 0u : 1u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::Sequence:
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                FollowExec(g, nodeId, 1u, deltaSec, stepCount);
                FollowExec(g, nodeId, 2u, deltaSec, stepCount);
                break;
            case BpNodeKind::FlipFlop: {
                bool runA = st.flipFlopIsA; st.flipFlopIsA = !st.flipFlopIsA;
                FollowExec(g, nodeId, runA ? 0u : 1u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::DoOnce:
                if (inPinIdx == 1u) st.doOnceFired = false;
                else if (!st.doOnceFired) { st.doOnceFired = true; FollowExec(g, nodeId, 0u, deltaSec, stepCount); }
                break;
            case BpNodeKind::DoN:
                if (inPinIdx == 2u) st.doNCounter = 0;
                else {
                    BpValue defN{}; defN.i = n->intA;
                    if (st.doNCounter < std::max(0, EvalInput(g, nodeId, 1, deltaSec, defN).AsInt())) {
                        st.doNCounter++; FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                    }
                }
                break;
            case BpNodeKind::Gate:
                if (inPinIdx == 1u) st.gateOpen = true;
                else if (inPinIdx == 2u) st.gateOpen = false;
                else if (inPinIdx == 3u) st.gateOpen = !st.gateOpen;
                else if (inPinIdx == 0u && st.gateOpen) FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            case BpNodeKind::MultiGate:
                if (inPinIdx == 1u) st.multiGateIdx = 0;
                else if (st.multiGateIdx < 3) {
                    u32 outPin = n->flagA ? static_cast<u32>(std::rand() % 3) : static_cast<u32>(st.multiGateIdx);
                    st.multiGateIdx++;
                    if (st.multiGateIdx >= 3 && n->flagB) st.multiGateIdx = 0;
                    FollowExec(g, nodeId, outPin, deltaSec, stepCount);
                }
                break;
            case BpNodeKind::ForLoop:
            case BpNodeKind::ForLoopWithBreak: {
                if (n->kind == BpNodeKind::ForLoopWithBreak && inPinIdx == 3u) { st.breakRequested = true; break; }
                st.breakRequested = false;
                BpValue defF{}; defF.i = n->intA; BpValue defL{}; defL.i = n->intB;
                i32 first = EvalInput(g, nodeId, 1, deltaSec, defF).AsInt();
                i32 last  = EvalInput(g, nodeId, 2, deltaSec, defL).AsInt();
                for (i32 idx = first; idx <= last && !st.breakRequested && !lastWatchdogTripped_; ++idx) {
                    st.loopIndex = idx; FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                }
                FollowExec(g, nodeId, 2u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::ForEachLoop: {
                BpValue defArr{}; defArr.arr = SplitCsv(n->strVal);
                const auto items = EvalInput(g, nodeId, 1, deltaSec, defArr).arr;
                for (size_t idx = 0; idx < items.size() && !lastWatchdogTripped_; ++idx) {
                    st.loopIndex = static_cast<i32>(idx); st.loopElement = items[idx];
                    FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                }
                FollowExec(g, nodeId, 3u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::WhileLoop: {
                BpValue def{}; def.b = n->boolVal;
                while (EvalInput(g, nodeId, 1, deltaSec, def).AsBool() && !lastWatchdogTripped_) {
                    FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                    if (stepCount > kWatchdogMaxSteps) break;
                }
                FollowExec(g, nodeId, 1u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::SwitchOnInt: {
                BpValue def{}; def.i = n->intA;
                i32 sel = EvalInput(g, nodeId, 1, deltaSec, def).AsInt();
                FollowExec(g, nodeId, (sel >= 0 && sel <= 2) ? static_cast<u32>(sel + 1) : 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::SwitchOnString: {
                BpValue def{}; def.s = n->strVal;
                std::string sel = EvalInput(g, nodeId, 1, deltaSec, def).AsString();
                FollowExec(g, nodeId, sel == n->strVal ? 1u : (sel == n->strValB ? 2u : 0u), deltaSec, stepCount);
                break;
            }
            case BpNodeKind::PrintString: {
                BpValue defStr{}; defStr.s = n->strVal;
                BpValue defCol{}; defCol.v = n->colorVal;
                BpValue defDur{}; defDur.f = n->durationVal;
                std::string msg = EvalInput(g, nodeId, 1, deltaSec, defStr).AsString();
                Vec3 col        = EvalInput(g, nodeId, 2, deltaSec, defCol).AsVec3();
                f32  dur        = std::max(0.1f, EvalInput(g, nodeId, 3, deltaSec, defDur).AsFloat());
                ConsolePanel::LogInfo("[NodeCode] " + msg);
                ScreenMessageOverlay::Get().Push(msg, col, dur);
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            }
            case BpNodeKind::Reroute:
                FollowExec(g, nodeId, 0u, deltaSec, stepCount);
                break;
            default:
                break;
        }
    }

    std::unordered_map<u32, BpNodeRuntimeState>  nodeStates_;
    std::unordered_map<std::string, BpValue>     runtimeVars_;
    std::unordered_map<std::string, std::string> pendingOverrides_;
    std::vector<FunctionCallFrame>               callStack_;
    std::vector<PendingDelay>                    pendingDelays_;
    std::vector<ActiveTimer>                     activeTimers_;
    std::unordered_map<u32, f32>                 activeLinkTimers_;
    std::unordered_map<u32, f32>                 activeNodeTimers_;
    i32                                          nextTimerHandle_      = 1;
    bool                                         lastWatchdogTripped_  = false;
    entt::entity                                 lastEventOtherEntity_ = entt::null;
    Vec3                                         lastEventHitPos_      = Vec3::Zero();
};

// NodeCodeVM primary class

} // namespace StrataEngine::LogicGraph
