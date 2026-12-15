#include "Gameplay/NodeCodeCompiler.hpp"
#include "Core/ConstructAsset.hpp"
#include "Core/PathResolver.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace StrataEngine::Gameplay {

namespace {

// Mirror of NodeCode BpNodeKind numeric values so StrataGameplay has zero dependency on EditorUI/ImGui
enum class NodeKind : u32 {
    EventBeginPlay         = 0,
    EventTick              = 1,
    EventEndPlay           = 2,
    EventActorBeginOverlap = 3,
    EventActorEndOverlap   = 4,
    EventHit               = 5,
    EventDamage            = 6,
    CustomEvent            = 7,

    Branch                 = 8,
    Sequence               = 9,

    Delay                  = 22,
    RetriggerableDelay     = 23,
    DelayUntilNextTick     = 24,

    GetVariable            = 28,
    SetVariable            = 29,
    MakeVec3               = 31,

    MathAdd                = 52,
    MathSubtract           = 53,
    MathMultiply           = 54,
    MathDivide             = 55,
    CompareEqual           = 56,
    CompareNotEqual        = 57,
    CompareGreater         = 58,
    CompareLess            = 59,
    LogicAnd               = 60,
    LogicOr                = 61,
    LogicNot               = 62,

    PrintString            = 77,

    GetActorLocation       = 80,
    SetActorLocation       = 81,
    AddActorWorldOffset    = 82,
    GetActorRotation       = 83,
    SetActorRotation       = 84,
    AddActorLocalRotation  = 85,
    GetActorScale          = 86,
    SetActorScale          = 87,
    SetMaterialColor       = 88,
    SetMaterialScalar      = 89,
    DestroyActor           = 93,

    GetSelf                = 94,
    FindEntityByName       = 95,
    FindEntityByTag        = 96,
    OnSignal               = 97,
    EmitSignal             = 98,

    AddImpulse             = 99,
    AddForce               = 100,
    SetSimulatePhysics     = 101
};

struct RawNode {
    u32 id = 0;
    u32 kind = 0;
    bool boolVal = true;
    i32 intA = 0;
    f32 floatVal = 1.0f;
    f32 floatValB = 1.0f;
    f32 durationVal = 3.0f;
    Vec3 vecVal = Vec3::Zero();
    Vec3 colorVal = Vec3(0.20f, 0.85f, 1.0f);
    std::string strVal;
    std::string strValB;
    std::string varName;
    bool flagA = false;
    bool flagB = true;
};

struct RawLink {
    u32 id = 0;
    u32 fromNode = 0;
    u32 fromPin = 0;
    u32 toNode = 0;
    u32 toPin = 0;
};

struct CompilerState {
    StrataGraph::BytecodeChunk chunk;
    std::unordered_map<u32, RawNode> nodes;
    std::vector<RawLink> links;
    std::unordered_map<std::string, u16> varIndexByName;
    u8 nextTempReg = 8; // Registers 0..7 reserved for event args

    u8 AllocReg() noexcept {
        if (nextTempReg >= 60) nextTempReg = 8;
        return nextTempReg++;
    }

    u8 AllocContiguousRegs(u8 count) noexcept {
        if (static_cast<u32>(nextTempReg) + count >= 60u) nextTempReg = 8;
        u8 base = nextTempReg;
        nextTempReg = static_cast<u8>(nextTempReg + count);
        return base;
    }

    u16 AddConst(StrataGraph::VMValue val) {
        u16 idx = static_cast<u16>(chunk.constants.size());
        chunk.constants.push_back(val);
        return idx;
    }

    u32 AddString(const std::string& s) {
        for (size_t i = 0; i < chunk.stringTable.size(); ++i) {
            if (chunk.stringTable[i] == s) return static_cast<u32>(i);
        }
        u32 idx = static_cast<u32>(chunk.stringTable.size());
        chunk.stringTable.push_back(s);
        return idx;
    }

    u16 GetOrCreateVar(const std::string& name, StrataGraph::VMValue defaultVal = {}) {
        auto it = varIndexByName.find(name);
        if (it != varIndexByName.end()) return it->second;
        u16 idx = static_cast<u16>(chunk.variableNames.size());
        chunk.variableNames.push_back(name);
        chunk.defaultVariables.push_back(defaultVal);
        varIndexByName[name] = idx;
        return idx;
    }

    u32 Emit(StrataGraph::Instruction ins, u64 nodeId, u64 linkId = 0, u8 watchedReg = 255) {
        u32 ip = static_cast<u32>(chunk.code.size());
        chunk.code.push_back(ins);
        chunk.debugSymbols.push_back(StrataGraph::InstructionDebugInfo{ nodeId, linkId, watchedReg });
        return ip;
    }

    const RawLink* FindInputLink(u32 toNode, u32 toPin) const noexcept {
        for (const auto& l : links) {
            if (l.toNode == toNode && l.toPin == toPin) return &l;
        }
        return nullptr;
    }

    const RawLink* FindExecLink(u32 fromNode, u32 fromPin) const noexcept {
        for (const auto& l : links) {
            if (l.fromNode == fromNode && l.fromPin == fromPin) return &l;
        }
        return nullptr;
    }

    u8 EmitLoadConst(StrataGraph::VMValue v, u64 nodeId) {
        u8 reg = AllocReg();
        u16 cIdx = AddConst(v);
        Emit(StrataGraph::Instruction::MakeABx(StrataGraph::OpCode::LOAD_CONST, reg, cIdx), nodeId, 0, reg);
        return reg;
    }

    u8 EvalInputPin(u32 nodeId, u32 pinIndex, StrataGraph::VMValue fallback, u32 depth = 0) {
        if (depth > 32) return EmitLoadConst(fallback, nodeId);
        const RawLink* link = FindInputLink(nodeId, pinIndex);
        if (!link) return EmitLoadConst(fallback, nodeId);

        auto it = nodes.find(link->fromNode);
        if (it == nodes.end()) return EmitLoadConst(fallback, nodeId);
        const RawNode& src = it->second;
        const auto kind = static_cast<NodeKind>(src.kind);

        switch (kind) {
            case NodeKind::EventTick:
                // DeltaTime is passed in R[0]
                return 0;

            case NodeKind::EventActorBeginOverlap:
            case NodeKind::EventActorEndOverlap:
            case NodeKind::EventHit:
                // OtherActor in R[0], HitLocation in R[1]
                return (link->fromPin <= 1) ? 0 : 1;

            case NodeKind::GetVariable: {
                u16 varIdx = GetOrCreateVar(src.varName);
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABx(StrataGraph::OpCode::LOAD_VAR, dst, varIdx), src.id, link->id, dst);
                return dst;
            }

            case NodeKind::GetSelf: {
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kGetSelf, 0), src.id, link->id, dst);
                return dst;
            }

            case NodeKind::FindEntityByName: {
                u8 arg = EvalInputPin(src.id, 0, StrataGraph::VMValue::FromStringId(AddString(src.strVal)), depth + 1);
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kFindEntityByName, arg), src.id, link->id, dst);
                return dst;
            }

            case NodeKind::FindEntityByTag: {
                u8 arg = EvalInputPin(src.id, 0, StrataGraph::VMValue::FromStringId(AddString(src.strVal)), depth + 1);
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kFindEntityByTag, arg), src.id, link->id, dst);
                return dst;
            }

            case NodeKind::GetActorLocation: {
                u8 arg = EvalInputPin(src.id, 0, StrataGraph::VMValue::FromEntity(entt::null), depth + 1);
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kGetActorLocation, arg), src.id, link->id, dst);
                return dst;
            }

            case NodeKind::GetActorRotation: {
                u8 arg = EvalInputPin(src.id, 0, StrataGraph::VMValue::FromEntity(entt::null), depth + 1);
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kGetActorRotation, arg), src.id, link->id, dst);
                return dst;
            }

            case NodeKind::GetActorScale: {
                u8 arg = EvalInputPin(src.id, 0, StrataGraph::VMValue::FromEntity(entt::null), depth + 1);
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kGetActorScale, arg), src.id, link->id, dst);
                return dst;
            }

            case NodeKind::MakeVec3: {
                u8 rX = EvalInputPin(src.id, 0, StrataGraph::VMValue::FromFloat(src.vecVal.x), depth + 1);
                u8 rY = EvalInputPin(src.id, 1, StrataGraph::VMValue::FromFloat(src.vecVal.y), depth + 1);
                u8 rZ = EvalInputPin(src.id, 2, StrataGraph::VMValue::FromFloat(src.vecVal.z), depth + 1);
                u8 pair = AllocContiguousRegs(2);
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MOV, pair, rX, 0), src.id);
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MOV, static_cast<u8>(pair + 1), rY, 0), src.id);
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MAKE_VEC3, dst, pair, rZ), src.id, link->id, dst);
                return dst;
            }

            case NodeKind::MathAdd:
            case NodeKind::MathSubtract:
            case NodeKind::MathMultiply:
            case NodeKind::MathDivide:
            case NodeKind::CompareEqual:
            case NodeKind::CompareNotEqual:
            case NodeKind::CompareGreater:
            case NodeKind::CompareLess:
            case NodeKind::LogicAnd:
            case NodeKind::LogicOr: {
                u8 rA = EvalInputPin(src.id, 0, StrataGraph::VMValue::FromFloat(src.floatVal), depth + 1);
                u8 rB = EvalInputPin(src.id, 1, StrataGraph::VMValue::FromFloat(src.floatValB), depth + 1);
                u8 dst = AllocReg();
                StrataGraph::OpCode op = StrataGraph::OpCode::ADD_F;
                if (kind == NodeKind::MathSubtract)    op = StrataGraph::OpCode::SUB_F;
                if (kind == NodeKind::MathMultiply)    op = StrataGraph::OpCode::MUL_F;
                if (kind == NodeKind::MathDivide)      op = StrataGraph::OpCode::DIV_F;
                if (kind == NodeKind::CompareEqual)    op = StrataGraph::OpCode::CMP_EQ_F;
                if (kind == NodeKind::CompareNotEqual) op = StrataGraph::OpCode::CMP_NEQ_F;
                if (kind == NodeKind::CompareGreater)  op = StrataGraph::OpCode::CMP_GT_F;
                if (kind == NodeKind::CompareLess)     op = StrataGraph::OpCode::CMP_LT_F;
                if (kind == NodeKind::LogicAnd)        op = StrataGraph::OpCode::LOGIC_AND;
                if (kind == NodeKind::LogicOr)         op = StrataGraph::OpCode::LOGIC_OR;
                Emit(StrataGraph::Instruction::MakeABC(op, dst, rA, rB), src.id, link->id, dst);
                return dst;
            }

            case NodeKind::LogicNot: {
                u8 rA = EvalInputPin(src.id, 0, StrataGraph::VMValue::FromBool(src.boolVal), depth + 1);
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::LOGIC_NOT, dst, rA, 0), src.id, link->id, dst);
                return dst;
            }

            default:
                return EmitLoadConst(fallback, src.id);
        }
    }

    void CompileExecChain(u32 nodeId, u64 incomingLinkId, u32 depth = 0) {
        if (depth > 64) return;
        auto it = nodes.find(nodeId);
        if (it == nodes.end()) return;
        const RawNode& node = it->second;
        const auto kind = static_cast<NodeKind>(node.kind);

        auto followOut = [&](u32 outExecPin) {
            if (const RawLink* next = FindExecLink(node.id, outExecPin)) {
                CompileExecChain(next->toNode, next->id, depth + 1);
            }
        };

        switch (kind) {
            case NodeKind::Branch: {
                u8 condReg = EvalInputPin(node.id, 1, StrataGraph::VMValue::FromBool(node.boolVal));
                const u32 jmpFalseIp = Emit(StrataGraph::Instruction::MakeABx(StrataGraph::OpCode::JMP_IF_FALSE, condReg, 0), node.id, incomingLinkId, condReg);
                followOut(0); // True branch
                const u32 jmpEndIp = Emit(StrataGraph::Instruction::MakeJump(StrataGraph::OpCode::JMP, 0), node.id);

                const i16 falseOff = static_cast<i16>(static_cast<i32>(chunk.code.size()) - static_cast<i32>(jmpFalseIp + 1));
                chunk.code[jmpFalseIp] = StrataGraph::Instruction::MakeABx(StrataGraph::OpCode::JMP_IF_FALSE, condReg, static_cast<u16>(falseOff));

                followOut(1); // False branch
                const i32 endOff = static_cast<i32>(chunk.code.size()) - static_cast<i32>(jmpEndIp + 1);
                chunk.code[jmpEndIp] = StrataGraph::Instruction::MakeJump(StrataGraph::OpCode::JMP, endOff);
                return;
            }

            case NodeKind::Sequence: {
                followOut(0);
                followOut(1);
                followOut(2);
                return;
            }

            case NodeKind::Delay:
            case NodeKind::RetriggerableDelay:
            case NodeKind::DelayUntilNextTick: {
                const f32 dur = (kind == NodeKind::DelayUntilNextTick) ? 0.001f : node.durationVal;
                u8 durReg = EvalInputPin(node.id, 1, StrataGraph::VMValue::FromFloat(dur));
                Emit(StrataGraph::Instruction::MakeABx(StrataGraph::OpCode::YIELD_DELAY, durReg, 0), node.id, incomingLinkId, durReg);
                followOut(0);
                return;
            }

            case NodeKind::SetVariable: {
                u16 varIdx = GetOrCreateVar(node.varName);
                u8 valReg = EvalInputPin(node.id, 1, StrataGraph::VMValue::FromFloat(node.floatVal));
                Emit(StrataGraph::Instruction::MakeABx(StrataGraph::OpCode::STORE_VAR, valReg, varIdx), node.id, incomingLinkId, valReg);
                followOut(0);
                return;
            }

            case NodeKind::PrintString: {
                u8 msgReg = EvalInputPin(node.id, 1, StrataGraph::VMValue::FromStringId(AddString(node.strVal)));
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kPrintString, msgReg), node.id, incomingLinkId, msgReg);
                followOut(0);
                return;
            }

            case NodeKind::EmitSignal: {
                u8 sigReg = EvalInputPin(node.id, 1, StrataGraph::VMValue::FromStringId(AddString(node.strVal)));
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kEmitSignal, sigReg), node.id, incomingLinkId, sigReg);
                followOut(0);
                return;
            }

            case NodeKind::SetActorLocation:
            case NodeKind::AddActorWorldOffset:
            case NodeKind::SetActorRotation:
            case NodeKind::AddActorLocalRotation:
            case NodeKind::SetActorScale:
            case NodeKind::AddImpulse:
            case NodeKind::AddForce: {
                u8 targetReg = EvalInputPin(node.id, 1, StrataGraph::VMValue::FromEntity(entt::null));
                u8 vecReg    = EvalInputPin(node.id, 2, StrataGraph::VMValue::FromVec3(node.vecVal));
                u8 args = AllocContiguousRegs(2);
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MOV, args, targetReg, 0), node.id);
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MOV, static_cast<u8>(args + 1), vecReg, 0), node.id);

                u8 hostId = HostFnId::kSetActorLocation;
                if (kind == NodeKind::AddActorWorldOffset)   hostId = HostFnId::kAddActorWorldOffset;
                if (kind == NodeKind::SetActorRotation)      hostId = HostFnId::kSetActorRotation;
                if (kind == NodeKind::AddActorLocalRotation) hostId = HostFnId::kAddActorLocalRot;
                if (kind == NodeKind::SetActorScale)         hostId = HostFnId::kSetActorScale;
                if (kind == NodeKind::AddImpulse)            hostId = HostFnId::kAddImpulse;
                if (kind == NodeKind::AddForce)              hostId = HostFnId::kAddForce;

                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, hostId, args), node.id, incomingLinkId, vecReg);
                followOut(0);
                return;
            }

            case NodeKind::SetMaterialColor: {
                u8 targetReg = EvalInputPin(node.id, 1, StrataGraph::VMValue::FromEntity(entt::null));
                u8 colReg    = EvalInputPin(node.id, 2, StrataGraph::VMValue::FromVec3(node.colorVal));
                u8 args = AllocContiguousRegs(2);
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MOV, args, targetReg, 0), node.id);
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MOV, static_cast<u8>(args + 1), colReg, 0), node.id);
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kSetMaterialColor, args), node.id, incomingLinkId, colReg);
                followOut(0);
                return;
            }

            case NodeKind::SetMaterialScalar: {
                u8 targetReg = EvalInputPin(node.id, 1, StrataGraph::VMValue::FromEntity(entt::null));
                u8 propReg   = EvalInputPin(node.id, 2, StrataGraph::VMValue::FromStringId(AddString(node.strVal)));
                u8 valReg    = EvalInputPin(node.id, 3, StrataGraph::VMValue::FromFloat(node.floatVal));
                u8 args = AllocContiguousRegs(3);
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MOV, args, targetReg, 0), node.id);
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MOV, static_cast<u8>(args + 1), propReg, 0), node.id);
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MOV, static_cast<u8>(args + 2), valReg, 0), node.id);
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kSetMaterialScalar, args), node.id, incomingLinkId, valReg);
                followOut(0);
                return;
            }

            case NodeKind::SetSimulatePhysics: {
                u8 targetReg = EvalInputPin(node.id, 1, StrataGraph::VMValue::FromEntity(entt::null));
                u8 simReg    = EvalInputPin(node.id, 2, StrataGraph::VMValue::FromBool(node.boolVal));
                u8 args = AllocContiguousRegs(2);
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MOV, args, targetReg, 0), node.id);
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::MOV, static_cast<u8>(args + 1), simReg, 0), node.id);
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kSetSimulatePhysics, args), node.id, incomingLinkId, simReg);
                followOut(0);
                return;
            }

            case NodeKind::DestroyActor: {
                u8 targetReg = EvalInputPin(node.id, 1, StrataGraph::VMValue::FromEntity(entt::null));
                u8 dst = AllocReg();
                Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, dst, HostFnId::kDestroyActor, targetReg), node.id, incomingLinkId, targetReg);
                followOut(0);
                return;
            }

            default:
                followOut(0);
                return;
        }
    }
};

} // namespace

NodeCodeCompileResult NodeCodeCompiler::CompileFromJson(const nlohmann::json& graphJson, const std::string& graphName) {
    NodeCodeCompileResult result{};
    if (!graphJson.is_object() || !graphJson.contains("nodes") || !graphJson["nodes"].is_array()) {
        result.errorMessage = "JSON de NodeCode invalido (falta array 'nodes').";
        return result;
    }

    CompilerState st{};
    st.chunk.name = graphName;

    if (graphJson.contains("variables") && graphJson["variables"].is_array()) {
        for (const auto& vj : graphJson["variables"]) {
            const std::string name = vj.value("name", "Var");
            const u32 type = vj.value("type", 3u);
            StrataGraph::VMValue defVal{};
            if (type == 1u)      defVal = StrataGraph::VMValue::FromBool(vj.value("b", false));
            else if (type == 2u) defVal = StrataGraph::VMValue::FromInt(vj.value("i", 0));
            else if (type == 3u) defVal = StrataGraph::VMValue::FromFloat(vj.value("f", 0.0f));
            else if (type == 4u && vj.contains("v") && vj["v"].size() == 3)
                defVal = StrataGraph::VMValue::FromVec3(Vec3(vj["v"][0], vj["v"][1], vj["v"][2]));
            else if (type == 5u) defVal = StrataGraph::VMValue::FromStringId(st.AddString(vj.value("s", "")));
            else                 defVal = StrataGraph::VMValue::FromFloat(vj.value("f", 0.0f));
            st.GetOrCreateVar(name, defVal);
        }
    }

    std::vector<u32> eventNodeIds;
    for (const auto& nj : graphJson["nodes"]) {
        RawNode n{};
        n.id          = nj.value("id", 0u);
        n.kind        = nj.value("kind", 0u);
        n.boolVal     = nj.value("boolVal", true);
        n.intA        = nj.value("intA", 0);
        n.floatVal    = nj.value("floatVal", 1.0f);
        n.floatValB   = nj.value("floatValB", 1.0f);
        n.durationVal = nj.value("durationVal", 3.0f);
        if (nj.contains("vecVal") && nj["vecVal"].size() == 3)
            n.vecVal = Vec3(nj["vecVal"][0], nj["vecVal"][1], nj["vecVal"][2]);
        if (nj.contains("colorVal") && nj["colorVal"].size() == 3)
            n.colorVal = Vec3(nj["colorVal"][0], nj["colorVal"][1], nj["colorVal"][2]);
        n.strVal  = nj.value("strVal", "");
        n.strValB = nj.value("strValB", "");
        n.varName = nj.value("varName", "");
        n.flagA   = nj.value("flagA", false);
        n.flagB   = nj.value("flagB", true);

        const auto k = static_cast<NodeKind>(n.kind);
        if (k == NodeKind::EventBeginPlay || k == NodeKind::EventTick || k == NodeKind::EventEndPlay ||
            k == NodeKind::EventActorBeginOverlap || k == NodeKind::EventActorEndOverlap ||
            k == NodeKind::EventHit || k == NodeKind::EventDamage || k == NodeKind::CustomEvent ||
            k == NodeKind::OnSignal) {
            eventNodeIds.push_back(n.id);
        }
        st.nodes[n.id] = std::move(n);
    }

    if (graphJson.contains("links") && graphJson["links"].is_array()) {
        for (const auto& lj : graphJson["links"]) {
            RawLink l{};
            l.id       = lj.value("id", 0u);
            l.fromNode = lj.value("fromNode", 0u);
            l.fromPin  = lj.value("fromPin", 0u);
            l.toNode   = lj.value("toNode", 0u);
            l.toPin    = lj.value("toPin", 0u);
            st.links.push_back(l);
        }
    }

    for (u32 evId : eventNodeIds) {
        const auto& evNode = st.nodes[evId];
        const auto k = static_cast<NodeKind>(evNode.kind);
        u64 eventHash = 0;
        switch (k) {
            case NodeKind::EventBeginPlay:         eventHash = StrataGraph::EventIds::kBeginPlay;    break;
            case NodeKind::EventTick:              eventHash = StrataGraph::EventIds::kTick;         break;
            case NodeKind::EventEndPlay:           eventHash = StrataGraph::EventIds::kEndPlay;      break;
            case NodeKind::EventActorBeginOverlap: eventHash = StrataGraph::EventIds::kBeginOverlap; break;
            case NodeKind::EventActorEndOverlap:   eventHash = StrataGraph::EventIds::kEndOverlap;   break;
            case NodeKind::EventHit:               eventHash = StrataGraph::EventIds::kHit;          break;
            case NodeKind::EventDamage:            eventHash = StrataGraph::EventIds::kDamage;       break;
            case NodeKind::OnSignal:               eventHash = StrataGraph::EventIds::Signal(evNode.strVal); break;
            case NodeKind::CustomEvent:            eventHash = StrataGraph::HashEventName(evNode.strVal);    break;
            default: continue;
        }

        const u32 entryIp = static_cast<u32>(st.chunk.code.size());
        st.chunk.eventEntryPoints[eventHash] = entryIp;
        st.nextTempReg = 8;

        if (const RawLink* firstExec = st.FindExecLink(evNode.id, 0)) {
            st.CompileExecChain(firstExec->toNode, firstExec->id, 0);
        }
        st.Emit(StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::HALT, 0, 0, 0), evNode.id);
        result.compiledEvents++;
    }

    result.compiledInstructions = static_cast<u32>(st.chunk.code.size());
    result.chunk = std::make_shared<StrataGraph::BytecodeChunk>(std::move(st.chunk));
    return result;
}

NodeCodeCompileResult NodeCodeCompiler::CompileFromFile(const std::string& filePath) {
    NodeCodeCompileResult res{};
    if (filePath.empty()) {
        res.errorMessage = "Ruta de script vacia.";
        return res;
    }

    const std::string resolvedPath = std::filesystem::exists(filePath)
        ? filePath
        : Core::PathResolver::Resolve(filePath);

    std::ifstream in(resolvedPath);
    if (!in.is_open()) {
        res.errorMessage = "No se pudo abrir archivo: " + resolvedPath;
        return res;
    }

    try {
        nlohmann::json root;
        in >> root;
        const std::string stem = std::filesystem::path(resolvedPath).stem().string();
        if (root.contains("nodeGraph") && root["nodeGraph"].is_object()) {
            return CompileFromJson(root["nodeGraph"], stem);
        }
        return CompileFromJson(root, stem);
    } catch (const std::exception& ex) {
        res.errorMessage = std::string("Error parseando JSON de NodeCode: ") + ex.what();
        return res;
    }
}

bool NodeCodeCompiler::CompileFileToSbc(const std::string& sourcePath, const std::string& outputSbcPath, std::string* outError) {
    auto res = CompileFromFile(sourcePath);
    if (!res.Valid()) {
        if (outError) *outError = res.errorMessage;
        return false;
    }
    namespace fs = std::filesystem;
    fs::path outP(outputSbcPath);
    if (outP.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(outP.parent_path(), ec);
    }
    if (!StrataGraph::SaveBytecodeChunkToFile(*res.chunk, outputSbcPath)) {
        if (outError) *outError = "No se pudo escribir archivo .sbc: " + outputSbcPath;
        return false;
    }
    return true;
}

} // namespace StrataEngine::Gameplay
