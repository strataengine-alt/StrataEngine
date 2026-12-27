#pragma once

#include "Core/Types.hpp"
#include "Editor/EditorContext.hpp"

#include <imgui.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef PlaySound
#undef PlaySound
#endif

namespace StrataEngine::LogicGraph {

struct PlaySessionConfig {
    bool runNodeCodeEvents = true;

    static PlaySessionConfig& Get() noexcept {
        static PlaySessionConfig instance;
        return instance;
    }
};

struct ActiveGraphRequest {
    std::string pendingOpenPath;
    bool        openAsMission = false;

    static ActiveGraphRequest& Get() noexcept {
        static ActiveGraphRequest instance;
        return instance;
    }
};

// Bus global de señales desacopladas (Object Graph <-> Mission Graph)
class SignalBus {
public:
    static SignalBus& Get() noexcept {
        static SignalBus instance;
        return instance;
    }

    void Emit(const std::string& signalName) {
        if (!signalName.empty()) pendingSignals_.push_back(signalName);
    }

    std::vector<std::string> ConsumeAll() {
        std::vector<std::string> out;
        out.swap(pendingSignals_);
        return out;
    }

    void Clear() noexcept { pendingSignals_.clear(); }

private:
    SignalBus() = default;
    std::vector<std::string> pendingSignals_;
};

struct ScreenMessage {
    std::string text;
    Vec3        color     = Vec3(0.20f, 0.85f, 1.0f);
    f32         duration  = 3.0f;
    f32         remaining = 3.0f;
};

class ScreenMessageOverlay {
public:
    static ScreenMessageOverlay& Get() noexcept {
        static ScreenMessageOverlay instance;
        return instance;
    }

    void Push(const std::string& text, const Vec3& color, f32 durationSec) {
        ScreenMessage m{};
        m.text      = text;
        m.color     = color;
        m.duration  = std::max(0.1f, durationSec);
        m.remaining = m.duration;
        messages_.push_back(std::move(m));
        if (messages_.size() > 24) messages_.erase(messages_.begin());
    }

    void Update(f32 dt) noexcept {
        for (auto it = messages_.begin(); it != messages_.end(); ) {
            it->remaining -= dt;
            if (it->remaining <= 0.0f) it = messages_.erase(it);
            else ++it;
        }
    }

    void Clear() noexcept { messages_.clear(); }

    void RenderOnViewport() noexcept {
        if (!EditorContext::IsPlaying() || messages_.empty()) return;
        if (ImGui::Begin("Viewport")) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 winPos = ImGui::GetWindowPos();
            const f32 startX = winPos.x + 18.0f;
            f32 y = winPos.y + 58.0f;

            for (const auto& msg : messages_) {
                const f32 fadeWindow = std::min(msg.duration, 0.35f);
                const f32 alpha = Clamp(msg.remaining / std::max(fadeWindow, 0.01f), 0.0f, 1.0f);
                const int a255  = static_cast<int>(alpha * 255.0f);

                const ImU32 shadowCol = IM_COL32(0, 0, 0, static_cast<int>(alpha * 210.0f));
                const ImU32 textCol   = IM_COL32(
                    static_cast<int>(Clamp(msg.color.x, 0.0f, 1.0f) * 255.0f),
                    static_cast<int>(Clamp(msg.color.y, 0.0f, 1.0f) * 255.0f),
                    static_cast<int>(Clamp(msg.color.z, 0.0f, 1.0f) * 255.0f),
                    a255
                );

                dl->AddText(ImVec2(startX + 1.5f, y + 1.5f), shadowCol, msg.text.c_str());
                dl->AddText(ImVec2(startX, y), textCol, msg.text.c_str());
                y += ImGui::GetTextLineHeightWithSpacing() + 2.0f;
            }
        }
        ImGui::End();
    }

private:
    ScreenMessageOverlay() = default;
    std::vector<ScreenMessage> messages_;
};

enum class BpPinType : u8 {
    Exec   = 0,
    Bool   = 1,
    Int    = 2,
    Float  = 3,
    Vec3   = 4,
    String = 5,
    Entity = 6,
    Array  = 7,
    Set    = 8,
    Map    = 9
};

enum class BpNodeKind : u8 {
    // 1. Events
    EventBeginPlay = 0,
    EventTick,
    EventEndPlay,
    EventActorBeginOverlap,
    EventActorEndOverlap,
    EventHit,
    EventDamage,
    CustomEvent,

    // 2. Flow Control
    Branch,
    Sequence,
    FlipFlop,
    DoOnce,
    DoN,
    Gate,
    MultiGate,
    ForLoop,
    ForLoopWithBreak,
    ForEachLoop,
    WhileLoop,
    SwitchOnInt,
    SwitchOnString,
    Select,

    // 3. Time & Delays (BP3)
    Delay,
    RetriggerableDelay,
    DelayUntilNextTick,
    Timeline,
    SetTimerByEvent,
    ClearTimerByHandle,

    // 4. Variables & Structs (BP2)
    GetVariable,
    SetVariable,
    IsValid,
    MakeVec3,
    BreakVec3,

    // 5. Collections: Array, Set & Map (BP4)
    MakeArray,
    ArrayGet,
    ArrayAdd,
    ArrayRemoveIndex,
    ArrayLength,
    ArrayClear,
    ArrayContains,
    ArrayFind,
    MakeSet,
    SetAdd,
    SetRemove,
    SetContains,
    SetLength,
    MakeMap,
    MapAdd,
    MapFind,
    MapRemove,
    MapLength,

    // 6. Math & Logic (BP2)
    MathAdd,
    MathSubtract,
    MathMultiply,
    MathDivide,
    CompareEqual,
    CompareNotEqual,
    CompareGreater,
    CompareLess,
    LogicAnd,
    LogicOr,
    LogicNot,
    LogicXor,
    MathClamp,
    MathLerp,
    MapRangeClamped,
    RandomFloatInRange,
    RandomIntInRange,
    VectorLength,
    VectorDistance,
    VectorNormalize,
    DotProduct,
    CrossProduct,
    FindLookAtRotation,

    // 7. Strings, Debug & Organization
    StringAppend,
    FormatText,
    PrintString,
    Comment,
    Reroute,

    // 8. Gameplay ECS: Transform, Material, Audio & Lifecycle (BP5 Parte 1)
    GetActorLocation,
    SetActorLocation,
    AddActorWorldOffset,
    GetActorRotation,
    SetActorRotation,
    AddActorLocalRotation,
    GetActorScale,
    SetActorScale,
    SetMaterialColor,
    SetMaterialScalar,
    PlaySound,
    StopSound,
    SpawnPrefab,
    DestroyActor,

    // 9. Strata Flow: Scene References & Signal Bus
    GetSelf,
    FindEntityByName,
    FindEntityByTag,
    OnSignal,
    EmitSignal,

    // 10. Physics Jolt (BP5 Parte 2)
    AddImpulse,
    AddForce,
    SetSimulatePhysics,
    LineTrace,

    // 11. Local Functions / Subgraphs (BP6)
    FunctionEntry,
    FunctionReturn,
    CallFunction
};

struct BpPinDef {
    const char* name = "";
    BpPinType   type = BpPinType::Exec;
};

struct BpValue {
    bool         b      = false;
    i32          i      = 0;
    f32          f      = 0.0f;
    Vec3         v      = Vec3::Zero();
    entt::entity entity = entt::null;
    std::string  s;
    std::vector<std::string> arr;
    std::vector<std::string> set;
    std::unordered_map<std::string, std::string> map;

    bool AsBool() const noexcept { return b || i != 0 || std::abs(f) > 1e-5f || entity != entt::null || (!s.empty() && s != "0" && s != "false"); }
    i32  AsInt()  const noexcept { return i != 0 ? i : static_cast<i32>(std::round(f)); }
    f32  AsFloat() const noexcept { return std::abs(f) > 1e-6f ? f : static_cast<f32>(i); }
    Vec3 AsVec3() const noexcept {
        if ((v.x * v.x + v.y * v.y + v.z * v.z) > 1e-8f) return v;
        f32 val = AsFloat();
        return Vec3(val, val, val);
    }
    std::string AsString() const {
        if (!s.empty()) return s;
        if (entity != entt::null) return "Entity#" + std::to_string(static_cast<u32>(entity));
        if (!arr.empty()) return "[Array:" + std::to_string(arr.size()) + "]";
        if (!set.empty()) return "{Set:" + std::to_string(set.size()) + "}";
        if (!map.empty()) return "{Map:" + std::to_string(map.size()) + "}";
        if ((v.x * v.x + v.y * v.y + v.z * v.z) > 1e-8f) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "(%.2f, %.2f, %.2f)", v.x, v.y, v.z);
            return std::string(buf);
        }
        if (std::abs(f) > 1e-6f) {
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%.2f", f);
            return std::string(buf);
        }
        if (i != 0) return std::to_string(i);
        return b ? "true" : "false";
    }
};

struct BpVariable {
    std::string name = "MyVar";
    BpPinType   type = BpPinType::Float;
    BpValue     defaultValue{};
};

struct BpNode {
    u32         id    = 0;
    BpNodeKind  kind  = BpNodeKind::PrintString;
    std::string title;
    ImVec2      pos   = ImVec2(0.0f, 0.0f);
    ImVec2      size  = ImVec2(190.0f, 100.0f);

    bool        boolVal     = true;
    i32         intA        = 0;
    i32         intB        = 3;
    f32         floatVal    = 1.0f;
    f32         floatValB   = 1.0f;
    f32         durationVal = 3.0f;
    Vec3        vecVal      = Vec3::Zero();
    Vec3        colorVal    = Vec3(0.20f, 0.85f, 1.0f);
    std::string strVal      = "Hello Strata!";
    std::string strValB     = " World";
    std::string varName;
    bool        flagA       = false;
    bool        flagB       = true;
};

struct BpLink {
    u32 id       = 0;
    u32 fromNode = 0;
    u32 fromPin  = 0;
    u32 toNode   = 0;
    u32 toPin    = 0;
};

struct BpGraphData {
    std::vector<BpNode>     nodes;
    std::vector<BpLink>     links;
    std::vector<BpVariable> variables;
    u32 nextNodeId = 1;
    u32 nextLinkId = 1;

    BpNode* FindNode(u32 id) noexcept {
        for (auto& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }

    const BpNode* FindNode(u32 id) const noexcept {
        for (const auto& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }

    const BpLink* FindInputLink(u32 toNode, u32 toPin) const noexcept {
        for (const auto& l : links) if (l.toNode == toNode && l.toPin == toPin) return &l;
        return nullptr;
    }

    const BpLink* FindExecOutputLink(u32 fromNode, u32 fromPin) const noexcept {
        for (const auto& l : links) if (l.fromNode == fromNode && l.fromPin == fromPin) return &l;
        return nullptr;
    }
};

inline const char* GetDefaultTitle(BpNodeKind k) noexcept {
    switch (k) {
        case BpNodeKind::EventBeginPlay:         return "Event BeginPlay";
        case BpNodeKind::EventTick:              return "Event Tick";
        case BpNodeKind::EventEndPlay:           return "Event EndPlay";
        case BpNodeKind::EventActorBeginOverlap: return "Event ActorBeginOverlap";
        case BpNodeKind::EventActorEndOverlap:   return "Event ActorEndOverlap";
        case BpNodeKind::EventHit:               return "Event Hit";
        case BpNodeKind::EventDamage:            return "Event AnyDamage";
        case BpNodeKind::CustomEvent:            return "Custom Event";
        case BpNodeKind::Branch:                 return "Branch";
        case BpNodeKind::Sequence:               return "Sequence";
        case BpNodeKind::FlipFlop:               return "Flip Flop";
        case BpNodeKind::DoOnce:                 return "Do Once";
        case BpNodeKind::DoN:                    return "Do N";
        case BpNodeKind::Gate:                   return "Gate";
        case BpNodeKind::MultiGate:              return "MultiGate";
        case BpNodeKind::ForLoop:                return "For Loop";
        case BpNodeKind::ForLoopWithBreak:       return "For Loop with Break";
        case BpNodeKind::ForEachLoop:            return "For Each Loop";
        case BpNodeKind::WhileLoop:              return "While Loop";
        case BpNodeKind::SwitchOnInt:            return "Switch on Int";
        case BpNodeKind::SwitchOnString:         return "Switch on String";
        case BpNodeKind::Select:                 return "Select";
        case BpNodeKind::Delay:                  return "Delay";
        case BpNodeKind::RetriggerableDelay:     return "Retriggerable Delay";
        case BpNodeKind::DelayUntilNextTick:     return "Delay Until Next Tick";
        case BpNodeKind::Timeline:               return "Timeline";
        case BpNodeKind::SetTimerByEvent:        return "Set Timer by Event";
        case BpNodeKind::ClearTimerByHandle:     return "Clear Timer";
        case BpNodeKind::GetVariable:            return "Get Variable";
        case BpNodeKind::SetVariable:            return "Set Variable";
        case BpNodeKind::IsValid:                return "Is Valid";
        case BpNodeKind::MakeVec3:               return "Make Vector";
        case BpNodeKind::BreakVec3:              return "Break Vector";
        case BpNodeKind::MakeArray:              return "Make Array";
        case BpNodeKind::ArrayGet:               return "Array Get";
        case BpNodeKind::ArrayAdd:               return "Array Add";
        case BpNodeKind::ArrayRemoveIndex:       return "Array Remove Index";
        case BpNodeKind::ArrayLength:            return "Array Length";
        case BpNodeKind::ArrayClear:             return "Array Clear";
        case BpNodeKind::ArrayContains:          return "Array Contains";
        case BpNodeKind::ArrayFind:              return "Array Find";
        case BpNodeKind::MakeSet:                return "Make Set";
        case BpNodeKind::SetAdd:                 return "Set Add";
        case BpNodeKind::SetRemove:              return "Set Remove";
        case BpNodeKind::SetContains:            return "Set Contains";
        case BpNodeKind::SetLength:              return "Set Length";
        case BpNodeKind::MakeMap:                return "Make Map";
        case BpNodeKind::MapAdd:                 return "Map Add";
        case BpNodeKind::MapFind:                return "Map Find";
        case BpNodeKind::MapRemove:              return "Map Remove";
        case BpNodeKind::MapLength:              return "Map Length";
        case BpNodeKind::MathAdd:                return "Add (+)";
        case BpNodeKind::MathSubtract:           return "Subtract (-)";
        case BpNodeKind::MathMultiply:           return "Multiply (*)";
        case BpNodeKind::MathDivide:             return "Divide (/)";
        case BpNodeKind::CompareEqual:           return "Equal (==)";
        case BpNodeKind::CompareNotEqual:        return "Not Equal (!=)";
        case BpNodeKind::CompareGreater:         return "Greater (>)";
        case BpNodeKind::CompareLess:            return "Less (<)";
        case BpNodeKind::LogicAnd:               return "AND";
        case BpNodeKind::LogicOr:                return "OR";
        case BpNodeKind::LogicNot:               return "NOT";
        case BpNodeKind::LogicXor:               return "XOR";
        case BpNodeKind::MathClamp:              return "Clamp";
        case BpNodeKind::MathLerp:               return "Lerp";
        case BpNodeKind::MapRangeClamped:        return "Map Range Clamped";
        case BpNodeKind::RandomFloatInRange:     return "Random Float";
        case BpNodeKind::RandomIntInRange:       return "Random Int";
        case BpNodeKind::VectorLength:           return "Vector Length";
        case BpNodeKind::VectorDistance:         return "Distance";
        case BpNodeKind::VectorNormalize:        return "Normalize";
        case BpNodeKind::DotProduct:             return "Dot Product";
        case BpNodeKind::CrossProduct:           return "Cross Product";
        case BpNodeKind::FindLookAtRotation:     return "Find Look At Rot";
        case BpNodeKind::StringAppend:           return "Append (String)";
        case BpNodeKind::FormatText:             return "Format Text";
        case BpNodeKind::PrintString:            return "Print String";
        case BpNodeKind::Comment:                return "Comment";
        case BpNodeKind::Reroute:                return "Reroute";
        case BpNodeKind::GetActorLocation:       return "Get Actor Location";
        case BpNodeKind::SetActorLocation:       return "Set Actor Location";
        case BpNodeKind::AddActorWorldOffset:    return "Add World Offset";
        case BpNodeKind::GetActorRotation:       return "Get Actor Rotation";
        case BpNodeKind::SetActorRotation:       return "Set Actor Rotation";
        case BpNodeKind::AddActorLocalRotation:  return "Add Local Rotation";
        case BpNodeKind::GetActorScale:          return "Get Actor Scale";
        case BpNodeKind::SetActorScale:          return "Set Actor Scale";
        case BpNodeKind::SetMaterialColor:       return "Set Material Color";
        case BpNodeKind::SetMaterialScalar:      return "Set Material Scalar";
        case BpNodeKind::PlaySound:              return "Play Sound";
        case BpNodeKind::StopSound:              return "Stop Sound";
        case BpNodeKind::SpawnPrefab:            return "Spawn Prefab";
        case BpNodeKind::DestroyActor:           return "Destroy Actor";
        case BpNodeKind::GetSelf:                return "Get Self";
        case BpNodeKind::FindEntityByName:       return "Scene Target Ref";
        case BpNodeKind::FindEntityByTag:        return "Find Entity by Tag";
        case BpNodeKind::OnSignal:               return "On Signal";
        case BpNodeKind::EmitSignal:             return "Emit Signal";
        case BpNodeKind::AddImpulse:             return "Add Impulse";
        case BpNodeKind::AddForce:               return "Add Force";
        case BpNodeKind::SetSimulatePhysics:     return "Set Simulate Physics";
        case BpNodeKind::LineTrace:              return "Line Trace (Raycast)";
        case BpNodeKind::FunctionEntry:          return "Function Entry";
        case BpNodeKind::FunctionReturn:         return "Function Return";
        case BpNodeKind::CallFunction:           return "Call Function";
        default:                                 return "Node";
    }
}

inline std::vector<BpPinDef> GetInputPins(BpNodeKind k) {
    switch (k) {
        case BpNodeKind::Branch:             return { {"Exec", BpPinType::Exec}, {"Cond", BpPinType::Bool} };
        case BpNodeKind::Sequence:           return { {"Exec", BpPinType::Exec} };
        case BpNodeKind::FlipFlop:           return { {"Exec", BpPinType::Exec} };
        case BpNodeKind::DoOnce:             return { {"Exec", BpPinType::Exec}, {"Reset", BpPinType::Exec} };
        case BpNodeKind::DoN:                return { {"Exec", BpPinType::Exec}, {"N", BpPinType::Int}, {"Reset", BpPinType::Exec} };
        case BpNodeKind::Gate:               return { {"Enter", BpPinType::Exec}, {"Open", BpPinType::Exec}, {"Close", BpPinType::Exec}, {"Toggle", BpPinType::Exec} };
        case BpNodeKind::MultiGate:          return { {"Exec", BpPinType::Exec}, {"Reset", BpPinType::Exec} };
        case BpNodeKind::ForLoop:            return { {"Exec", BpPinType::Exec}, {"First", BpPinType::Int}, {"Last", BpPinType::Int} };
        case BpNodeKind::ForLoopWithBreak:   return { {"Exec", BpPinType::Exec}, {"First", BpPinType::Int}, {"Last", BpPinType::Int}, {"Break", BpPinType::Exec} };
        case BpNodeKind::ForEachLoop:        return { {"Exec", BpPinType::Exec}, {"Array", BpPinType::Array} };
        case BpNodeKind::WhileLoop:          return { {"Exec", BpPinType::Exec}, {"Cond", BpPinType::Bool} };
        case BpNodeKind::SwitchOnInt:        return { {"Exec", BpPinType::Exec}, {"Selection", BpPinType::Int} };
        case BpNodeKind::SwitchOnString:     return { {"Exec", BpPinType::Exec}, {"Selection", BpPinType::String} };
        case BpNodeKind::Select:             return { {"Index", BpPinType::Bool}, {"Option A", BpPinType::String}, {"Option B", BpPinType::String} };
        case BpNodeKind::Delay:
        case BpNodeKind::RetriggerableDelay: return { {"Exec", BpPinType::Exec}, {"Duration", BpPinType::Float} };
        case BpNodeKind::DelayUntilNextTick: return { {"Exec", BpPinType::Exec} };
        case BpNodeKind::Timeline:           return { {"Play", BpPinType::Exec}, {"Stop", BpPinType::Exec}, {"Reverse", BpPinType::Exec} };
        case BpNodeKind::SetTimerByEvent:    return { {"Exec", BpPinType::Exec}, {"Time", BpPinType::Float}, {"Looping", BpPinType::Bool} };
        case BpNodeKind::ClearTimerByHandle: return { {"Exec", BpPinType::Exec}, {"Handle", BpPinType::Int} };
        case BpNodeKind::SetVariable:        return { {"Exec", BpPinType::Exec}, {"Value", BpPinType::Float} };
        case BpNodeKind::IsValid:            return { {"Target", BpPinType::Entity} };
        case BpNodeKind::MakeVec3:           return { {"X", BpPinType::Float}, {"Y", BpPinType::Float}, {"Z", BpPinType::Float} };
        case BpNodeKind::BreakVec3:          return { {"Vec", BpPinType::Vec3} };

        case BpNodeKind::MakeArray:          return { {"[0]", BpPinType::String}, {"[1]", BpPinType::String}, {"[2]", BpPinType::String} };
        case BpNodeKind::ArrayGet:           return { {"Array", BpPinType::Array}, {"Index", BpPinType::Int} };
        case BpNodeKind::ArrayAdd:           return { {"Exec", BpPinType::Exec}, {"Array", BpPinType::Array}, {"Item", BpPinType::String} };
        case BpNodeKind::ArrayRemoveIndex:   return { {"Exec", BpPinType::Exec}, {"Array", BpPinType::Array}, {"Index", BpPinType::Int} };
        case BpNodeKind::ArrayLength:        return { {"Array", BpPinType::Array} };
        case BpNodeKind::ArrayClear:         return { {"Exec", BpPinType::Exec}, {"Array", BpPinType::Array} };
        case BpNodeKind::ArrayContains:
        case BpNodeKind::ArrayFind:          return { {"Array", BpPinType::Array}, {"Item", BpPinType::String} };

        case BpNodeKind::MakeSet:            return { {"[0]", BpPinType::String}, {"[1]", BpPinType::String}, {"[2]", BpPinType::String} };
        case BpNodeKind::SetAdd:
        case BpNodeKind::SetRemove:          return { {"Exec", BpPinType::Exec}, {"Set", BpPinType::Set}, {"Item", BpPinType::String} };
        case BpNodeKind::SetContains:        return { {"Set", BpPinType::Set}, {"Item", BpPinType::String} };
        case BpNodeKind::SetLength:          return { {"Set", BpPinType::Set} };

        case BpNodeKind::MakeMap:            return { {"Key 0", BpPinType::String}, {"Val 0", BpPinType::String} };
        case BpNodeKind::MapAdd:             return { {"Exec", BpPinType::Exec}, {"Map", BpPinType::Map}, {"Key", BpPinType::String}, {"Value", BpPinType::String} };
        case BpNodeKind::MapFind:            return { {"Map", BpPinType::Map}, {"Key", BpPinType::String} };
        case BpNodeKind::MapRemove:          return { {"Exec", BpPinType::Exec}, {"Map", BpPinType::Map}, {"Key", BpPinType::String} };
        case BpNodeKind::MapLength:          return { {"Map", BpPinType::Map} };

        case BpNodeKind::GetActorLocation:
        case BpNodeKind::GetActorRotation:
        case BpNodeKind::GetActorScale:          return { {"Target", BpPinType::Entity} };
        case BpNodeKind::SetActorLocation:       return { {"Exec", BpPinType::Exec}, {"Location", BpPinType::Vec3},    {"Target", BpPinType::Entity} };
        case BpNodeKind::AddActorWorldOffset:    return { {"Exec", BpPinType::Exec}, {"Delta", BpPinType::Vec3},       {"Target", BpPinType::Entity} };
        case BpNodeKind::SetActorRotation:       return { {"Exec", BpPinType::Exec}, {"Rot (Deg)", BpPinType::Vec3},   {"Target", BpPinType::Entity} };
        case BpNodeKind::AddActorLocalRotation:  return { {"Exec", BpPinType::Exec}, {"Delta (Deg)", BpPinType::Vec3}, {"Target", BpPinType::Entity} };
        case BpNodeKind::SetActorScale:          return { {"Exec", BpPinType::Exec}, {"Scale", BpPinType::Vec3},       {"Target", BpPinType::Entity} };
        case BpNodeKind::SetMaterialColor:       return { {"Exec", BpPinType::Exec}, {"Color", BpPinType::Vec3},       {"Target", BpPinType::Entity} };
        case BpNodeKind::SetMaterialScalar:      return { {"Exec", BpPinType::Exec}, {"Value", BpPinType::Float},      {"Target", BpPinType::Entity} };
        case BpNodeKind::PlaySound:              return { {"Exec", BpPinType::Exec}, {"Volume", BpPinType::Float},     {"Pitch", BpPinType::Float}, {"Target", BpPinType::Entity} };
        case BpNodeKind::StopSound:              return { {"Exec", BpPinType::Exec}, {"Target", BpPinType::Entity} };
        case BpNodeKind::SpawnPrefab:            return { {"Exec", BpPinType::Exec}, {"Path", BpPinType::String},      {"Location", BpPinType::Vec3} };
        case BpNodeKind::DestroyActor:           return { {"Exec", BpPinType::Exec}, {"Target", BpPinType::Entity} };

        case BpNodeKind::FindEntityByName:       return { {"Name", BpPinType::String} };
        case BpNodeKind::FindEntityByTag:        return { {"Tag", BpPinType::String} };
        case BpNodeKind::EmitSignal:             return { {"Exec", BpPinType::Exec}, {"Signal", BpPinType::String} };

        // BP5 Parte 2: Physics Jolt
        case BpNodeKind::AddImpulse:             return { {"Exec", BpPinType::Exec}, {"Impulse", BpPinType::Vec3},  {"Target", BpPinType::Entity} };
        case BpNodeKind::AddForce:               return { {"Exec", BpPinType::Exec}, {"Force", BpPinType::Vec3},    {"Target", BpPinType::Entity} };
        case BpNodeKind::SetSimulatePhysics:     return { {"Exec", BpPinType::Exec}, {"Simulate", BpPinType::Bool}, {"Target", BpPinType::Entity} };
        case BpNodeKind::LineTrace:              return { {"Exec", BpPinType::Exec}, {"Origin", BpPinType::Vec3},   {"Direction", BpPinType::Vec3}, {"Max Dist", BpPinType::Float} };

        // BP6: Local Functions
        case BpNodeKind::FunctionReturn:         return { {"Exec", BpPinType::Exec}, {"Return Val", BpPinType::Float} };
        case BpNodeKind::CallFunction:           return { {"Exec", BpPinType::Exec}, {"Arg 0", BpPinType::Float}, {"Arg 1", BpPinType::Float} };

        case BpNodeKind::MathAdd:
        case BpNodeKind::MathSubtract:
        case BpNodeKind::MathMultiply:
        case BpNodeKind::MathDivide:
        case BpNodeKind::CompareEqual:
        case BpNodeKind::CompareNotEqual:
        case BpNodeKind::CompareGreater:
        case BpNodeKind::CompareLess:        return { {"A", BpPinType::Float}, {"B", BpPinType::Float} };
        case BpNodeKind::LogicAnd:
        case BpNodeKind::LogicOr:
        case BpNodeKind::LogicXor:           return { {"A", BpPinType::Bool}, {"B", BpPinType::Bool} };
        case BpNodeKind::LogicNot:           return { {"A", BpPinType::Bool} };
        case BpNodeKind::MathClamp:          return { {"Val", BpPinType::Float}, {"Min", BpPinType::Float}, {"Max", BpPinType::Float} };
        case BpNodeKind::MathLerp:           return { {"A", BpPinType::Float}, {"B", BpPinType::Float}, {"Alpha", BpPinType::Float} };
        case BpNodeKind::MapRangeClamped:    return { {"Val", BpPinType::Float}, {"InA", BpPinType::Float}, {"InB", BpPinType::Float}, {"OutA", BpPinType::Float}, {"OutB", BpPinType::Float} };
        case BpNodeKind::RandomFloatInRange: return { {"Min", BpPinType::Float}, {"Max", BpPinType::Float} };
        case BpNodeKind::RandomIntInRange:   return { {"Min", BpPinType::Int}, {"Max", BpPinType::Int} };
        case BpNodeKind::VectorLength:
        case BpNodeKind::VectorNormalize:    return { {"V", BpPinType::Vec3} };
        case BpNodeKind::VectorDistance:
        case BpNodeKind::DotProduct:
        case BpNodeKind::CrossProduct:
        case BpNodeKind::FindLookAtRotation: return { {"A", BpPinType::Vec3}, {"B", BpPinType::Vec3} };
        case BpNodeKind::StringAppend:       return { {"A", BpPinType::String}, {"B", BpPinType::String} };
        case BpNodeKind::FormatText:         return { {"Format", BpPinType::String}, {"Arg 0", BpPinType::String} };
        case BpNodeKind::PrintString:        return { {"Exec", BpPinType::Exec}, {"In String", BpPinType::String}, {"Color", BpPinType::Vec3}, {"Duration", BpPinType::Float} };
        case BpNodeKind::Reroute:            return { {"", BpPinType::Exec} };
        default:                             return {};
    }
}

inline std::vector<BpPinDef> GetOutputPins(BpNodeKind k) {
    switch (k) {
        case BpNodeKind::EventBeginPlay:
        case BpNodeKind::EventEndPlay:
        case BpNodeKind::CustomEvent:
        case BpNodeKind::OnSignal:               return { {"Exec", BpPinType::Exec} };
        case BpNodeKind::EmitSignal:             return { {"Exec", BpPinType::Exec} };
        case BpNodeKind::EventTick:              return { {"Exec", BpPinType::Exec}, {"Delta Sec", BpPinType::Float} };
        case BpNodeKind::EventActorBeginOverlap:
        case BpNodeKind::EventActorEndOverlap:   return { {"Exec", BpPinType::Exec}, {"Other Actor", BpPinType::Entity} };
        case BpNodeKind::EventHit:               return { {"Exec", BpPinType::Exec}, {"Hit Pos", BpPinType::Vec3}, {"Other Actor", BpPinType::Entity} };
        case BpNodeKind::EventDamage:            return { {"Exec", BpPinType::Exec}, {"Damage", BpPinType::Float} };
        case BpNodeKind::Branch:                 return { {"True", BpPinType::Exec}, {"False", BpPinType::Exec} };
        case BpNodeKind::Sequence:               return { {"Then 0", BpPinType::Exec}, {"Then 1", BpPinType::Exec}, {"Then 2", BpPinType::Exec} };
        case BpNodeKind::FlipFlop:               return { {"A", BpPinType::Exec}, {"B", BpPinType::Exec}, {"Is A", BpPinType::Bool} };
        case BpNodeKind::DoOnce:                 return { {"Completed", BpPinType::Exec} };
        case BpNodeKind::DoN:                    return { {"Exit", BpPinType::Exec}, {"Counter", BpPinType::Int} };
        case BpNodeKind::Gate:                   return { {"Exit", BpPinType::Exec} };
        case BpNodeKind::MultiGate:              return { {"Out 0", BpPinType::Exec}, {"Out 1", BpPinType::Exec}, {"Out 2", BpPinType::Exec} };
        case BpNodeKind::ForLoop:
        case BpNodeKind::ForLoopWithBreak:       return { {"Loop Body", BpPinType::Exec}, {"Index", BpPinType::Int}, {"Completed", BpPinType::Exec} };
        case BpNodeKind::ForEachLoop:            return { {"Loop Body", BpPinType::Exec}, {"Element", BpPinType::String}, {"Index", BpPinType::Int}, {"Completed", BpPinType::Exec} };
        case BpNodeKind::WhileLoop:              return { {"Loop Body", BpPinType::Exec}, {"Completed", BpPinType::Exec} };
        case BpNodeKind::SwitchOnInt:            return { {"Default", BpPinType::Exec}, {"0", BpPinType::Exec}, {"1", BpPinType::Exec}, {"2", BpPinType::Exec} };
        case BpNodeKind::SwitchOnString:         return { {"Default", BpPinType::Exec}, {"Case A", BpPinType::Exec}, {"Case B", BpPinType::Exec} };
        case BpNodeKind::Select:
        case BpNodeKind::StringAppend:
        case BpNodeKind::FormatText:             return { {"Result", BpPinType::String} };
        case BpNodeKind::Delay:
        case BpNodeKind::RetriggerableDelay:
        case BpNodeKind::DelayUntilNextTick:     return { {"Completed", BpPinType::Exec} };
        case BpNodeKind::Timeline:               return { {"Update", BpPinType::Exec}, {"Finished", BpPinType::Exec}, {"Alpha", BpPinType::Float} };
        case BpNodeKind::SetTimerByEvent:        return { {"Exec", BpPinType::Exec}, {"Handle", BpPinType::Int} };
        case BpNodeKind::ClearTimerByHandle:     return { {"Exec", BpPinType::Exec} };
        case BpNodeKind::GetVariable:            return { {"Value", BpPinType::Float} };
        case BpNodeKind::SetVariable:            return { {"Exec", BpPinType::Exec}, {"Value", BpPinType::Float} };

        case BpNodeKind::MakeArray:              return { {"Array", BpPinType::Array} };
        case BpNodeKind::ArrayGet:               return { {"Item", BpPinType::String} };
        case BpNodeKind::ArrayAdd:               return { {"Exec", BpPinType::Exec}, {"Array", BpPinType::Array}, {"Index", BpPinType::Int} };
        case BpNodeKind::ArrayRemoveIndex:
        case BpNodeKind::ArrayClear:             return { {"Exec", BpPinType::Exec}, {"Array", BpPinType::Array} };
        case BpNodeKind::ArrayLength:
        case BpNodeKind::ArrayFind:              return { {"Result", BpPinType::Int} };
        case BpNodeKind::ArrayContains:          return { {"Result", BpPinType::Bool} };

        case BpNodeKind::MakeSet:                return { {"Set", BpPinType::Set} };
        case BpNodeKind::SetAdd:
        case BpNodeKind::SetRemove:              return { {"Exec", BpPinType::Exec}, {"Set", BpPinType::Set} };
        case BpNodeKind::SetContains:            return { {"Result", BpPinType::Bool} };
        case BpNodeKind::SetLength:              return { {"Length", BpPinType::Int} };

        case BpNodeKind::MakeMap:                return { {"Map", BpPinType::Map} };
        case BpNodeKind::MapAdd:
        case BpNodeKind::MapRemove:              return { {"Exec", BpPinType::Exec}, {"Map", BpPinType::Map} };
        case BpNodeKind::MapFind:                return { {"Found", BpPinType::Bool}, {"Value", BpPinType::String} };
        case BpNodeKind::MapLength:              return { {"Length", BpPinType::Int} };

        case BpNodeKind::GetSelf:
        case BpNodeKind::FindEntityByName:
        case BpNodeKind::FindEntityByTag:        return { {"Entity", BpPinType::Entity} };
        case BpNodeKind::GetActorLocation:       return { {"Location", BpPinType::Vec3} };
        case BpNodeKind::GetActorRotation:       return { {"Rot (Deg)", BpPinType::Vec3} };
        case BpNodeKind::GetActorScale:          return { {"Scale", BpPinType::Vec3} };
        case BpNodeKind::SetActorLocation:
        case BpNodeKind::AddActorWorldOffset:
        case BpNodeKind::SetActorRotation:
        case BpNodeKind::AddActorLocalRotation:
        case BpNodeKind::SetActorScale:
        case BpNodeKind::SetMaterialColor:
        case BpNodeKind::SetMaterialScalar:
        case BpNodeKind::PlaySound:
        case BpNodeKind::StopSound:
        case BpNodeKind::SpawnPrefab:
        case BpNodeKind::DestroyActor:
        case BpNodeKind::AddImpulse:
        case BpNodeKind::AddForce:
        case BpNodeKind::SetSimulatePhysics:     return { {"Exec", BpPinType::Exec} };
        case BpNodeKind::LineTrace:              return { {"Exec", BpPinType::Exec}, {"Hit", BpPinType::Bool}, {"Hit Pos", BpPinType::Vec3}, {"Hit Entity", BpPinType::Entity} };

        // BP6: Local Functions
        case BpNodeKind::FunctionEntry:          return { {"Exec", BpPinType::Exec}, {"Arg 0", BpPinType::Float}, {"Arg 1", BpPinType::Float} };
        case BpNodeKind::CallFunction:           return { {"Exec", BpPinType::Exec}, {"Return Val", BpPinType::Float} };

        case BpNodeKind::IsValid:
        case BpNodeKind::CompareEqual:
        case BpNodeKind::CompareNotEqual:
        case BpNodeKind::CompareGreater:
        case BpNodeKind::CompareLess:
        case BpNodeKind::LogicAnd:
        case BpNodeKind::LogicOr:
        case BpNodeKind::LogicNot:
        case BpNodeKind::LogicXor:               return { {"Result", BpPinType::Bool} };
        case BpNodeKind::MakeVec3:
        case BpNodeKind::VectorNormalize:
        case BpNodeKind::CrossProduct:
        case BpNodeKind::FindLookAtRotation:     return { {"Vec", BpPinType::Vec3} };
        case BpNodeKind::BreakVec3:              return { {"X", BpPinType::Float}, {"Y", BpPinType::Float}, {"Z", BpPinType::Float} };
        case BpNodeKind::RandomIntInRange:       return { {"Int", BpPinType::Int} };
        case BpNodeKind::MathAdd:
        case BpNodeKind::MathSubtract:
        case BpNodeKind::MathMultiply:
        case BpNodeKind::MathDivide:
        case BpNodeKind::MathClamp:
        case BpNodeKind::MathLerp:
        case BpNodeKind::MapRangeClamped:
        case BpNodeKind::RandomFloatInRange:
        case BpNodeKind::VectorLength:
        case BpNodeKind::VectorDistance:
        case BpNodeKind::DotProduct:             return { {"Result", BpPinType::Float} };
        case BpNodeKind::PrintString:            return { {"Exec", BpPinType::Exec} };
        case BpNodeKind::Reroute:                return { {"", BpPinType::Exec} };
        default:                                 return {};
    }
}

inline ImU32 PinColor(BpPinType t) noexcept {
    switch (t) {
        case BpPinType::Exec:   return IM_COL32(245, 245, 250, 255);
        case BpPinType::Bool:   return IM_COL32(220,  65,  65, 255);
        case BpPinType::Int:    return IM_COL32( 55, 215, 175, 255);
        case BpPinType::Float:  return IM_COL32(130, 225,  95, 255);
        case BpPinType::Vec3:   return IM_COL32(245, 195,  60, 255);
        case BpPinType::String: return IM_COL32(235, 105, 210, 255);
        case BpPinType::Entity: return IM_COL32( 75, 165, 245, 255);
        case BpPinType::Array:  return IM_COL32(245, 145,  55, 255);
        case BpPinType::Set:    return IM_COL32(175, 225,  65, 255);
        case BpPinType::Map:    return IM_COL32(245, 115,  85, 255);
        default:                return IM_COL32(200, 200, 200, 255);
    }
}

inline ImU32 HeaderColor(BpNodeKind k) noexcept {
    switch (k) {
        case BpNodeKind::EventBeginPlay:
        case BpNodeKind::EventTick:
        case BpNodeKind::EventEndPlay:
        case BpNodeKind::EventActorBeginOverlap:
        case BpNodeKind::EventActorEndOverlap:
        case BpNodeKind::EventHit:
        case BpNodeKind::EventDamage:
        case BpNodeKind::CustomEvent:
        case BpNodeKind::OnSignal:           return IM_COL32(165,  42,  42, 255);
        case BpNodeKind::FunctionEntry:
        case BpNodeKind::FunctionReturn:
        case BpNodeKind::CallFunction:       return IM_COL32(118,  62, 168, 255);
        case BpNodeKind::EmitSignal:         return IM_COL32(150,  48, 125, 255);
        case BpNodeKind::GetSelf:
        case BpNodeKind::FindEntityByName:
        case BpNodeKind::FindEntityByTag:    return IM_COL32( 42, 138, 175, 255);
        case BpNodeKind::AddImpulse:
        case BpNodeKind::AddForce:
        case BpNodeKind::SetSimulatePhysics:
        case BpNodeKind::LineTrace:          return IM_COL32( 82,  74, 178, 255);
        case BpNodeKind::Delay:
        case BpNodeKind::RetriggerableDelay:
        case BpNodeKind::DelayUntilNextTick:
        case BpNodeKind::Timeline:
        case BpNodeKind::SetTimerByEvent:
        case BpNodeKind::ClearTimerByHandle: return IM_COL32(155, 110,  40, 255);
        case BpNodeKind::GetVariable:
        case BpNodeKind::SetVariable:        return IM_COL32( 45, 130, 115, 255);
        case BpNodeKind::GetActorLocation:
        case BpNodeKind::SetActorLocation:
        case BpNodeKind::AddActorWorldOffset:
        case BpNodeKind::GetActorRotation:
        case BpNodeKind::SetActorRotation:
        case BpNodeKind::AddActorLocalRotation:
        case BpNodeKind::GetActorScale:
        case BpNodeKind::SetActorScale:
        case BpNodeKind::SetMaterialColor:
        case BpNodeKind::SetMaterialScalar:
        case BpNodeKind::PlaySound:
        case BpNodeKind::StopSound:
        case BpNodeKind::SpawnPrefab:
        case BpNodeKind::DestroyActor:       return IM_COL32( 42, 108, 168, 255);
        case BpNodeKind::MakeArray:
        case BpNodeKind::ArrayGet:
        case BpNodeKind::ArrayAdd:
        case BpNodeKind::ArrayRemoveIndex:
        case BpNodeKind::ArrayLength:
        case BpNodeKind::ArrayClear:
        case BpNodeKind::ArrayContains:
        case BpNodeKind::ArrayFind:
        case BpNodeKind::MakeSet:
        case BpNodeKind::SetAdd:
        case BpNodeKind::SetRemove:
        case BpNodeKind::SetContains:
        case BpNodeKind::SetLength:
        case BpNodeKind::MakeMap:
        case BpNodeKind::MapAdd:
        case BpNodeKind::MapFind:
        case BpNodeKind::MapRemove:
        case BpNodeKind::MapLength:          return IM_COL32(150,  82,  38, 255);
        case BpNodeKind::PrintString:        return IM_COL32( 45,  98, 155, 255);
        case BpNodeKind::Comment:            return IM_COL32( 70,  78,  92, 200);
        case BpNodeKind::Select:
        case BpNodeKind::StringAppend:
        case BpNodeKind::FormatText:
        case BpNodeKind::IsValid:
        case BpNodeKind::MakeVec3:
        case BpNodeKind::BreakVec3:
        case BpNodeKind::MathAdd:
        case BpNodeKind::MathSubtract:
        case BpNodeKind::MathMultiply:
        case BpNodeKind::MathDivide:
        case BpNodeKind::CompareEqual:
        case BpNodeKind::CompareNotEqual:
        case BpNodeKind::CompareGreater:
        case BpNodeKind::CompareLess:
        case BpNodeKind::LogicAnd:
        case BpNodeKind::LogicOr:
        case BpNodeKind::LogicNot:
        case BpNodeKind::LogicXor:
        case BpNodeKind::MathClamp:
        case BpNodeKind::MathLerp:
        case BpNodeKind::MapRangeClamped:
        case BpNodeKind::RandomFloatInRange:
        case BpNodeKind::RandomIntInRange:
        case BpNodeKind::VectorLength:
        case BpNodeKind::VectorDistance:
        case BpNodeKind::VectorNormalize:
        case BpNodeKind::DotProduct:
        case BpNodeKind::CrossProduct:
        case BpNodeKind::FindLookAtRotation: return IM_COL32( 48, 128,  68, 255);
        default:                             return IM_COL32( 82,  88,  98, 255);
    }
}

inline ImVec2 DefaultNodeSize(BpNodeKind k) noexcept {
    switch (k) {
        case BpNodeKind::Comment:          return ImVec2(320.0f, 190.0f);
        case BpNodeKind::Reroute:          return ImVec2( 32.0f,  32.0f);
        case BpNodeKind::MapRangeClamped:  return ImVec2(205.0f, 152.0f);
        case BpNodeKind::PrintString:      return ImVec2(215.0f, 132.0f);
        case BpNodeKind::LineTrace:        return ImVec2(220.0f, 140.0f);
        case BpNodeKind::PlaySound:
        case BpNodeKind::MapAdd:           return ImVec2(205.0f, 135.0f);
        case BpNodeKind::FunctionEntry:
        case BpNodeKind::CallFunction:     return ImVec2(200.0f, 114.0f);
        case BpNodeKind::FunctionReturn:   return ImVec2(190.0f,  96.0f);
        case BpNodeKind::Timeline:
        case BpNodeKind::SetTimerByEvent:
        case BpNodeKind::MakeArray:
        case BpNodeKind::MakeSet:
        case BpNodeKind::ArrayAdd:
        case BpNodeKind::ArrayRemoveIndex:
        case BpNodeKind::SetAdd:
        case BpNodeKind::SetRemove:
        case BpNodeKind::MapRemove:
        case BpNodeKind::SetActorLocation:
        case BpNodeKind::AddActorWorldOffset:
        case BpNodeKind::SetActorRotation:
        case BpNodeKind::AddActorLocalRotation:
        case BpNodeKind::SetActorScale:
        case BpNodeKind::SetMaterialColor:
        case BpNodeKind::SetMaterialScalar:
        case BpNodeKind::SpawnPrefab:
        case BpNodeKind::AddImpulse:
        case BpNodeKind::AddForce:
        case BpNodeKind::SetSimulatePhysics:
        case BpNodeKind::EventHit:         return ImVec2(205.0f, 118.0f);
        case BpNodeKind::Gate:
        case BpNodeKind::ForLoopWithBreak:
        case BpNodeKind::ForEachLoop:
        case BpNodeKind::SwitchOnInt:      return ImVec2(205.0f, 138.0f);
        default:                           return ImVec2(190.0f, 105.0f);
    }
}

inline u32 CreateNode(BpGraphData& g, BpNodeKind kind, ImVec2 pos, const std::string& customTitle = {}) {
    BpNode n{};
    n.id    = g.nextNodeId++;
    n.kind  = kind;
    n.title = customTitle.empty() ? GetDefaultTitle(kind) : customTitle;
    n.pos   = pos;
    n.size  = DefaultNodeSize(kind);
    if (kind == BpNodeKind::CustomEvent)        n.strVal = "MyCustomEvent";
    if (kind == BpNodeKind::FunctionEntry)    { n.strVal = "MyFunction"; if (customTitle.empty()) n.title = "Fn: MyFunction"; }
    if (kind == BpNodeKind::FunctionReturn)   { n.strVal = "MyFunction"; if (customTitle.empty()) n.title = "Return: MyFunction"; n.floatVal = 0.0f; }
    if (kind == BpNodeKind::CallFunction)     { n.strVal = "MyFunction"; if (customTitle.empty()) n.title = "Call: MyFunction"; n.floatVal = 0.0f; n.floatValB = 0.0f; }
    if (kind == BpNodeKind::OnSignal || kind == BpNodeKind::EmitSignal) n.strVal = "OnMissionTrigger";
    if (kind == BpNodeKind::FindEntityByName)   n.strVal = "Cube";
    if (kind == BpNodeKind::FindEntityByTag)    n.strVal = "Player";
    if (kind == BpNodeKind::SetTimerByEvent)  { n.strVal = "MyCustomEvent"; n.floatVal = 1.5f; n.flagA = true; }
    if (kind == BpNodeKind::Delay || kind == BpNodeKind::RetriggerableDelay) n.floatVal = 1.5f;
    if (kind == BpNodeKind::Timeline)           n.floatVal = 2.0f;
    if (kind == BpNodeKind::FormatText)         n.strVal = "Value: {0}";
    if (kind == BpNodeKind::StringAppend)     { n.strVal = "Score: "; n.strValB = "100"; }
    if (kind == BpNodeKind::DoN)                n.intA = 3;
    if (kind == BpNodeKind::ForLoop || kind == BpNodeKind::ForLoopWithBreak) { n.intA = 0; n.intB = 3; }
    if (kind == BpNodeKind::ForEachLoop || kind == BpNodeKind::MakeArray || kind == BpNodeKind::MakeSet) n.strVal = "ItemA,ItemB,ItemC";
    if (kind == BpNodeKind::MakeMap)            n.strVal = "Hp:100,Mana:50";
    if (kind == BpNodeKind::ArrayAdd || kind == BpNodeKind::ArrayContains || kind == BpNodeKind::ArrayFind ||
        kind == BpNodeKind::SetAdd || kind == BpNodeKind::SetRemove || kind == BpNodeKind::SetContains) n.strValB = "ItemD";
    if (kind == BpNodeKind::MapAdd || kind == BpNodeKind::MapFind || kind == BpNodeKind::MapRemove) { n.strVal = "Hp"; n.strValB = "100"; }
    if (kind == BpNodeKind::RandomFloatInRange) { n.floatVal = 0.0f; n.floatValB = 10.0f; }
    if (kind == BpNodeKind::RandomIntInRange)   { n.intA = 1; n.intB = 100; }
    if (kind == BpNodeKind::SetActorScale)      n.vecVal = Vec3(1.0f, 1.0f, 1.0f);
    if (kind == BpNodeKind::AddActorLocalRotation) n.vecVal = Vec3(0.0f, 45.0f, 0.0f);
    if (kind == BpNodeKind::AddActorWorldOffset)   n.vecVal = Vec3(0.0f, 0.5f, 0.0f);
    if (kind == BpNodeKind::SetMaterialColor)   n.colorVal = Vec3(0.95f, 0.25f, 0.25f);
    if (kind == BpNodeKind::SetMaterialScalar)  { n.intA = 0; n.floatVal = 0.8f; }
    if (kind == BpNodeKind::PlaySound)          { n.floatVal = 1.0f; n.floatValB = 1.0f; }
    if (kind == BpNodeKind::SpawnPrefab)        n.strVal = "Content/Prefabs/Cube.prefab.json";
    if (kind == BpNodeKind::AddImpulse)         n.vecVal = Vec3(0.0f, 8.0f, 0.0f);
    if (kind == BpNodeKind::AddForce)           n.vecVal = Vec3(0.0f, 25.0f, 0.0f);
    if (kind == BpNodeKind::SetSimulatePhysics) n.boolVal = true;
    if (kind == BpNodeKind::LineTrace)        { n.vecVal = Vec3(0.0f, -1.0f, 0.0f); n.floatVal = 50.0f; n.flagA = true; n.flagB = true; }
    if (kind == BpNodeKind::GetVariable || kind == BpNodeKind::SetVariable) {
        n.varName = g.variables.empty() ? "Score" : g.variables.front().name;
        n.title   = (kind == BpNodeKind::GetVariable ? "Get " : "Set ") + n.varName;
    }
    g.nodes.push_back(std::move(n));
    return g.nodes.back().id;
}

inline void ConnectNodes(BpGraphData& g, u32 fromNode, u32 fromPin, u32 toNode, u32 toPin) {
    if (fromNode == toNode) return;
    const auto* src = g.FindNode(fromNode);
    const auto* dst = g.FindNode(toNode);
    if (!src || !dst) return;

    const auto outPins = GetOutputPins(src->kind);
    const auto inPins  = GetInputPins(dst->kind);
    if (fromPin >= outPins.size() || toPin >= inPins.size()) return;

    const bool isExec = (outPins[fromPin].type == BpPinType::Exec);
    if (isExec != (inPins[toPin].type == BpPinType::Exec)) return;

    if (isExec) {
        g.links.erase(std::remove_if(g.links.begin(), g.links.end(),
            [&](const BpLink& l) { return l.fromNode == fromNode && l.fromPin == fromPin; }), g.links.end());
    } else {
        g.links.erase(std::remove_if(g.links.begin(), g.links.end(),
            [&](const BpLink& l) { return l.toNode == toNode && l.toPin == toPin; }), g.links.end());
    }
    g.links.push_back({ g.nextLinkId++, fromNode, fromPin, toNode, toPin });
}

inline bool SaveLogicGraphToFile(const BpGraphData& g, const std::string& path) {
    if (path.empty()) return false;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);

    nlohmann::json root;
    root["nextNodeId"] = g.nextNodeId;
    root["nextLinkId"] = g.nextLinkId;
    root["variables"]  = nlohmann::json::array();
    for (const auto& v : g.variables) {
        root["variables"].push_back({
            {"name", v.name}, {"type", static_cast<u32>(v.type)},
            {"b", v.defaultValue.b}, {"i", v.defaultValue.i}, {"f", v.defaultValue.f},
            {"v", {v.defaultValue.v.x, v.defaultValue.v.y, v.defaultValue.v.z}},
            {"s", v.defaultValue.s}
        });
    }
    root["nodes"] = nlohmann::json::array();
    for (const auto& n : g.nodes) {
        root["nodes"].push_back({
            {"id", n.id}, {"kind", static_cast<u32>(n.kind)}, {"title", n.title},
            {"pos", {n.pos.x, n.pos.y}}, {"size", {n.size.x, n.size.y}},
            {"boolVal", n.boolVal}, {"intA", n.intA}, {"intB", n.intB},
            {"floatVal", n.floatVal}, {"floatValB", n.floatValB}, {"durationVal", n.durationVal},
            {"vecVal", {n.vecVal.x, n.vecVal.y, n.vecVal.z}},
            {"colorVal", {n.colorVal.x, n.colorVal.y, n.colorVal.z}},
            {"strVal", n.strVal}, {"strValB", n.strValB}, {"varName", n.varName},
            {"flagA", n.flagA}, {"flagB", n.flagB}
        });
    }
    root["links"] = nlohmann::json::array();
    for (const auto& l : g.links) {
        root["links"].push_back({
            {"id", l.id}, {"fromNode", l.fromNode}, {"fromPin", l.fromPin},
            {"toNode", l.toNode}, {"toPin", l.toPin}
        });
    }
    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << root.dump(2);
    return true;
}

inline bool LoadLogicGraphFromFile(const std::string& path, BpGraphData& out) {
    std::ifstream in(path);
    if (!in.is_open()) return false;
    try {
        nlohmann::json root;
        in >> root;
        if (!root.contains("nodes") || !root["nodes"].is_array()) return false;
        BpGraphData g{};
        g.nextNodeId = root.value("nextNodeId", 1u);
        g.nextLinkId = root.value("nextLinkId", 1u);
        if (root.contains("variables") && root["variables"].is_array()) {
            for (const auto& vj : root["variables"]) {
                BpVariable v{};
                v.name = vj.value("name", "Var");
                v.type = static_cast<BpPinType>(vj.value("type", 3u));
                v.defaultValue.b = vj.value("b", false);
                v.defaultValue.i = vj.value("i", 0);
                v.defaultValue.f = vj.value("f", 0.0f);
                if (vj.contains("v") && vj["v"].size() == 3) v.defaultValue.v = Vec3(vj["v"][0], vj["v"][1], vj["v"][2]);
                v.defaultValue.s = vj.value("s", "");
                g.variables.push_back(std::move(v));
            }
        }
        for (const auto& nj : root["nodes"]) {
            BpNode n{};
            n.id          = nj.value("id", g.nextNodeId++);
            n.kind        = static_cast<BpNodeKind>(nj.value("kind", 0u));
            n.title       = nj.value("title", std::string(GetDefaultTitle(n.kind)));
            if (nj.contains("pos") && nj["pos"].size() == 2)   n.pos  = ImVec2(nj["pos"][0], nj["pos"][1]);
            if (nj.contains("size") && nj["size"].size() == 2) n.size = ImVec2(nj["size"][0], nj["size"][1]);
            else n.size = DefaultNodeSize(n.kind);
            n.boolVal     = nj.value("boolVal", true);
            n.intA        = nj.value("intA", 0);
            n.intB        = nj.value("intB", 3);
            n.floatVal    = nj.value("floatVal", 1.0f);
            n.floatValB   = nj.value("floatValB", 1.0f);
            n.durationVal = nj.value("durationVal", 3.0f);
            if (nj.contains("vecVal") && nj["vecVal"].size() == 3)     n.vecVal   = Vec3(nj["vecVal"][0], nj["vecVal"][1], nj["vecVal"][2]);
            if (nj.contains("colorVal") && nj["colorVal"].size() == 3) n.colorVal = Vec3(nj["colorVal"][0], nj["colorVal"][1], nj["colorVal"][2]);
            n.strVal      = nj.value("strVal", "");
            n.strValB     = nj.value("strValB", "");
            n.varName     = nj.value("varName", "");
            n.flagA       = nj.value("flagA", false);
            n.flagB       = nj.value("flagB", true);
            g.nextNodeId  = std::max(g.nextNodeId, n.id + 1u);
            g.nodes.push_back(std::move(n));
        }
        if (root.contains("links") && root["links"].is_array()) {
            for (const auto& lj : root["links"]) {
                BpLink l{};
                l.id       = lj.value("id", g.nextLinkId++);
                l.fromNode = lj.value("fromNode", 0u);
                l.fromPin  = lj.value("fromPin", 0u);
                l.toNode   = lj.value("toNode", 0u);
                l.toPin    = lj.value("toPin", 0u);
                g.nextLinkId = std::max(g.nextLinkId, l.id + 1u);
                g.links.push_back(l);
            }
        }
        out = std::move(g);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace StrataEngine::LogicGraph

namespace StrataEngine::NodeCode {
using namespace StrataEngine::LogicGraph;
}
