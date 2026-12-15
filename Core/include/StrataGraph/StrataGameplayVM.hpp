#pragma once

#include "Core/ECS.hpp"
#include "StrataGraph/StrataGraphCore.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::StrataGraph {

inline constexpr u64 HashEventName(std::string_view name) noexcept {
    u64 h = 14695981039346656037ull;
    for (unsigned char c : name) {
        h ^= static_cast<u64>(c);
        h *= 1099511628211ull;
    }
    return h;
}

namespace EventIds {
inline constexpr u64 kBeginPlay    = HashEventName("EventBeginPlay");
inline constexpr u64 kTick         = HashEventName("EventTick");
inline constexpr u64 kEndPlay      = HashEventName("EventEndPlay");
inline constexpr u64 kBeginOverlap = HashEventName("EventActorBeginOverlap");
inline constexpr u64 kEndOverlap   = HashEventName("EventActorEndOverlap");
inline constexpr u64 kHit          = HashEventName("EventHit");
inline constexpr u64 kDamage       = HashEventName("EventDamage");
inline u64 Signal(std::string_view signalName) noexcept {
    u64 h = HashEventName("Signal:");
    for (unsigned char c : signalName) {
        h ^= static_cast<u64>(c);
        h *= 1099511628211ull;
    }
    return h;
}
} // namespace EventIds

enum class OpCode : u8 {
    NOP = 0,
    LOAD_CONST,     // ABx: R[A] = Constants[Bx]
    MOV,            // ABC: R[A] = R[B]
    ADD_F,          // ABC: R[A].f = R[B].f + R[C].f
    SUB_F,          // ABC: R[A].f = R[B].f - R[C].f
    MUL_F,          // ABC: R[A].f = R[B].f * R[C].f
    CMP_GT_F,       // ABC: R[A].b = (R[B].f > R[C].f)
    CMP_LT_I,       // ABC: R[A].b = (R[B].i < R[C].i)
    ADD_I,          // ABC: R[A].i = R[B].i + R[C].i
    JMP,            // sJx: ip += signed(sJx)
    JMP_IF_FALSE,   // ABx: if (!R[A].b) ip += int16_t(Bx)
    CALL_HOST,      // ABC: R[A] = HostTable[B](ctx, &R[C])
    YIELD_DELAY,    // ABx: Suspende el fiber durante R[A].f segundos
    HALT,           // Termina la ejecución del evento
    DIV_F,          // ABC: R[A].f = safe_div(R[B].f, R[C].f)
    CMP_LT_F,       // ABC: R[A].b = (R[B].f < R[C].f)
    CMP_EQ_F,       // ABC: R[A].b = (|R[B].f - R[C].f| < 1e-4f)
    CMP_NEQ_F,      // ABC: R[A].b = (|R[B].f - R[C].f| >= 1e-4f)
    LOGIC_AND,      // ABC: R[A].b = R[B].AsBool() && R[C].AsBool()
    LOGIC_OR,       // ABC: R[A].b = R[B].AsBool() || R[C].AsBool()
    LOGIC_NOT,      // ABC: R[A].b = !R[B].AsBool()
    LOAD_VAR,       // ABx: R[A] = ctx.variables[Bx]
    STORE_VAR,      // ABx: ctx.variables[Bx] = R[A]
    MAKE_VEC3,      // ABC: R[A].v3 = Vec3(R[B].f, R[B+1].f, R[C].f)
    ADD_V3,         // ABC: R[A].v3 = R[B].v3 + R[C].v3
    SUB_V3,         // ABC: R[A].v3 = R[B].v3 - R[C].v3
    MUL_V3_F        // ABC: R[A].v3 = R[B].v3 * R[C].f
};

struct Instruction {
    u32 raw = 0;

    static constexpr Instruction MakeABC(OpCode op, u8 a, u8 b, u8 c) noexcept {
        return { (u32(op) << 24) | (u32(a) << 16) | (u32(b) << 8) | u32(c) };
    }
    static constexpr Instruction MakeABx(OpCode op, u8 a, u16 bx) noexcept {
        return { (u32(op) << 24) | (u32(a) << 16) | u32(bx) };
    }
    static constexpr Instruction MakeJump(OpCode op, i32 offset24) noexcept {
        return { (u32(op) << 24) | (u32(offset24) & 0x00FFFFFFu) };
    }

    constexpr OpCode Op()  const noexcept { return static_cast<OpCode>(raw >> 24); }
    constexpr u8     A()   const noexcept { return static_cast<u8>((raw >> 16) & 0xFFu); }
    constexpr u8     B()   const noexcept { return static_cast<u8>((raw >> 8) & 0xFFu); }
    constexpr u8     C()   const noexcept { return static_cast<u8>(raw & 0xFFu); }
    constexpr u16    Bx()  const noexcept { return static_cast<u16>(raw & 0xFFFFu); }
    constexpr i16    sBx() const noexcept { return static_cast<i16>(raw & 0xFFFFu); }
    constexpr i32    sJx() const noexcept {
        i32 v = static_cast<i32>(raw & 0x00FFFFFFu);
        return (v & 0x00800000) ? (v | ~0x00FFFFFF) : v;
    }
};

enum class ValueTag : u8 { Empty = 0, Bool, Int, Float, Vec3, Entity, String };

struct alignas(16) VMValue {
    union {
        bool         b;
        i32          i;
        f32          f;
        Vec3         v3;
        entt::entity entity;
        u32          strIdx;
    };
    ValueTag tag = ValueTag::Empty;

    constexpr VMValue() noexcept : i(0), tag(ValueTag::Empty) {}

    static constexpr VMValue FromBool(bool v) noexcept           { VMValue r{}; r.b = v; r.tag = ValueTag::Bool; return r; }
    static constexpr VMValue FromInt(i32 v) noexcept             { VMValue r{}; r.i = v; r.tag = ValueTag::Int; return r; }
    static constexpr VMValue FromFloat(f32 v) noexcept           { VMValue r{}; r.f = v; r.tag = ValueTag::Float; return r; }
    static constexpr VMValue FromVec3(Vec3 v) noexcept           { VMValue r{}; r.v3 = v; r.tag = ValueTag::Vec3; return r; }
    static constexpr VMValue FromEntity(entt::entity e) noexcept { VMValue r{}; r.entity = e; r.tag = ValueTag::Entity; return r; }
    static constexpr VMValue FromStringId(u32 idx) noexcept      { VMValue r{}; r.strIdx = idx; r.tag = ValueTag::String; return r; }

    f32 AsFloat() const noexcept {
        if (tag == ValueTag::Float) return f;
        if (tag == ValueTag::Int)   return static_cast<f32>(i);
        if (tag == ValueTag::Bool)  return b ? 1.0f : 0.0f;
        return 0.0f;
    }

    bool AsBool() const noexcept {
        if (tag == ValueTag::Bool)   return b;
        if (tag == ValueTag::Int)    return i != 0;
        if (tag == ValueTag::Float)  return std::abs(f) > 1e-5f;
        if (tag == ValueTag::Entity) return entity != entt::null;
        return false;
    }
};
static_assert(sizeof(VMValue) == 16, "VMValue debe medir exactamente 16 bytes.");

struct InstructionDebugInfo {
    u64 nodeId = 0;
    u64 activeLinkId = 0;
    u8  watchedReg = 255;
};

struct BytecodeChunk {
    std::string name;
    std::vector<Instruction>          code;
    std::vector<VMValue>              constants;
    std::vector<std::string>          stringTable;
    std::vector<std::string>          variableNames;
    std::vector<VMValue>              defaultVariables;
    std::unordered_map<u64, u32>      eventEntryPoints;
    std::vector<InstructionDebugInfo> debugSymbols;
};

inline bool SerializeBytecodeChunk(const BytecodeChunk& chunk, std::vector<u8>& outBytes) {
    outBytes.clear();
    auto writeRaw = [&](const void* ptr, size_t sz) {
        const u8* p = static_cast<const u8*>(ptr);
        outBytes.insert(outBytes.end(), p, p + sz);
    };
    auto writeU32 = [&](u32 v) { writeRaw(&v, sizeof(u32)); };
    auto writeU64 = [&](u64 v) { writeRaw(&v, sizeof(u64)); };
    auto writeStr = [&](const std::string& s) {
        writeU32(static_cast<u32>(s.size()));
        if (!s.empty()) writeRaw(s.data(), s.size());
    };

    const u8 magic[4] = { 'S', 'B', 'C', '1' };
    writeRaw(magic, 4);
    writeU32(1u); // version
    writeStr(chunk.name);

    writeU32(static_cast<u32>(chunk.code.size()));
    for (const auto& ins : chunk.code) writeU32(ins.raw);

    writeU32(static_cast<u32>(chunk.constants.size()));
    for (const auto& c : chunk.constants) writeRaw(&c, sizeof(VMValue));

    writeU32(static_cast<u32>(chunk.stringTable.size()));
    for (const auto& s : chunk.stringTable) writeStr(s);

    writeU32(static_cast<u32>(chunk.variableNames.size()));
    for (const auto& vn : chunk.variableNames) writeStr(vn);

    writeU32(static_cast<u32>(chunk.defaultVariables.size()));
    for (const auto& dv : chunk.defaultVariables) writeRaw(&dv, sizeof(VMValue));

    writeU32(static_cast<u32>(chunk.eventEntryPoints.size()));
    for (const auto& [hash, ip] : chunk.eventEntryPoints) {
        writeU64(hash);
        writeU32(ip);
    }

    writeU32(static_cast<u32>(chunk.debugSymbols.size()));
    for (const auto& dbg : chunk.debugSymbols) {
        writeU64(dbg.nodeId);
        writeU64(dbg.activeLinkId);
        writeRaw(&dbg.watchedReg, sizeof(u8));
    }
    return true;
}

inline bool DeserializeBytecodeChunk(const u8* data, size_t size, BytecodeChunk& outChunk) {
    if (!data || size < 8) return false;
    size_t cursor = 0;
    auto readRaw = [&](void* dst, size_t sz) -> bool {
        if (cursor + sz > size) return false;
        std::memcpy(dst, data + cursor, sz);
        cursor += sz;
        return true;
    };
    auto readU32 = [&](u32& v) -> bool { return readRaw(&v, sizeof(u32)); };
    auto readU64 = [&](u64& v) -> bool { return readRaw(&v, sizeof(u64)); };
    auto readStr = [&](std::string& s) -> bool {
        u32 len = 0;
        if (!readU32(len) || cursor + len > size) return false;
        s.assign(reinterpret_cast<const char*>(data + cursor), len);
        cursor += len;
        return true;
    };

    u8 magic[4]{};
    u32 version = 0;
    if (!readRaw(magic, 4) || magic[0] != 'S' || magic[1] != 'B' || magic[2] != 'C' || magic[3] != '1') return false;
    if (!readU32(version) || version != 1u) return false;

    BytecodeChunk c{};
    if (!readStr(c.name)) return false;

    u32 count = 0;
    if (!readU32(count)) return false;
    c.code.resize(count);
    for (u32 i = 0; i < count; ++i) {
        if (!readU32(c.code[i].raw)) return false;
    }

    if (!readU32(count)) return false;
    c.constants.resize(count);
    for (u32 i = 0; i < count; ++i) {
        if (!readRaw(&c.constants[i], sizeof(VMValue))) return false;
    }

    if (!readU32(count)) return false;
    c.stringTable.resize(count);
    for (u32 i = 0; i < count; ++i) {
        if (!readStr(c.stringTable[i])) return false;
    }

    if (!readU32(count)) return false;
    c.variableNames.resize(count);
    for (u32 i = 0; i < count; ++i) {
        if (!readStr(c.variableNames[i])) return false;
    }

    if (!readU32(count)) return false;
    c.defaultVariables.resize(count);
    for (u32 i = 0; i < count; ++i) {
        if (!readRaw(&c.defaultVariables[i], sizeof(VMValue))) return false;
    }

    if (!readU32(count)) return false;
    for (u32 i = 0; i < count; ++i) {
        u64 h = 0; u32 ip = 0;
        if (!readU64(h) || !readU32(ip)) return false;
        c.eventEntryPoints[h] = ip;
    }

    if (!readU32(count)) return false;
    c.debugSymbols.resize(count);
    for (u32 i = 0; i < count; ++i) {
        if (!readU64(c.debugSymbols[i].nodeId) ||
            !readU64(c.debugSymbols[i].activeLinkId) ||
            !readRaw(&c.debugSymbols[i].watchedReg, sizeof(u8))) {
            return false;
        }
    }

    outChunk = std::move(c);
    return true;
}

inline bool SaveBytecodeChunkToFile(const BytecodeChunk& chunk, const std::string& path) {
    std::vector<u8> bytes;
    if (!SerializeBytecodeChunk(chunk, bytes)) return false;
    std::ofstream out(path, std::ios::binary);
    if (!out.is_open()) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

inline bool LoadBytecodeChunkFromFile(const std::string& path, BytecodeChunk& outChunk) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return false;
    const auto sz = in.tellg();
    if (sz <= 0) return false;
    std::vector<u8> bytes(static_cast<size_t>(sz));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), sz)) return false;
    return DeserializeBytecodeChunk(bytes.data(), bytes.size(), outChunk);
}

struct LiveWirePulse {
    u64     nodeId = 0;
    u64     linkId = 0;
    VMValue observedValue{};
    u32     cycleAtPulse = 0;
};

struct LiveWireFrameTelemetry {
    std::vector<LiveWirePulse> pulses;
    bool        haltedByWatchdog = false;
    u64         offendingNodeId  = 0;
    std::string humanDiagnostic;

    void Clear() {
        pulses.clear();
        haltedByWatchdog = false;
        offendingNodeId  = 0;
        humanDiagnostic.clear();
    }
};

struct VMHostContext {
    entt::registry*                registry    = nullptr;
    entt::entity                   selfEntity  = entt::null;
    std::vector<VMValue>*          variables   = nullptr;
    const std::vector<std::string>* stringTable = nullptr;
    void*                          userData    = nullptr;
};

using HostNativeFn = VMValue(*)(VMHostContext& ctx, const VMValue* args);

enum class VMExecStatus : u8 {
    Completed,
    YieldedLatent,
    WatchdogTripped,
    InvalidEntry
};

struct SuspendedFiber {
    std::shared_ptr<const BytecodeChunk> chunk;
    entt::entity                         owner = entt::null;
    u32                                  resumeIp = 0;
    f32                                  remainingSeconds = 0.0f;
    std::vector<VMValue>*                variables = nullptr;
    void*                                userData  = nullptr;
    std::array<VMValue, 64>              savedRegs{};
};

class StrataGameplayVM {
public:
    static constexpr u32 kMaxRegisters       = 64;
    static constexpr u32 kDefaultCycleBudget = 10000;
    static constexpr u32 kMaxLiveWirePulses  = 256;

    void RegisterHostFunction(u8 index, HostNativeFn fn) { m_hostTable[index] = fn; }

    VMExecStatus DispatchEvent(
        const std::shared_ptr<const BytecodeChunk>& chunk,
        u64 eventHash,
        VMHostContext& ctx,
        std::span<const VMValue> eventArgs,
        bool enableLiveWire,
        LiveWireFrameTelemetry* outTelemetry = nullptr,
        u32 maxCycles = kDefaultCycleBudget)
    {
        if (!chunk) return VMExecStatus::InvalidEntry;
        auto it = chunk->eventEntryPoints.find(eventHash);
        if (it == chunk->eventEntryPoints.end()) return VMExecStatus::InvalidEntry;

        std::array<VMValue, kMaxRegisters> regs{};
        const size_t copyCount = std::min(eventArgs.size(), static_cast<size_t>(8));
        for (size_t i = 0; i < copyCount; ++i) regs[i] = eventArgs[i];

        return enableLiveWire
            ? ExecuteLoop<true>(*chunk, chunk, it->second, regs, ctx, maxCycles, outTelemetry)
            : ExecuteLoop<false>(*chunk, chunk, it->second, regs, ctx, maxCycles, nullptr);
    }

    VMExecStatus DispatchEvent(
        const BytecodeChunk& chunk,
        u64 eventHash,
        VMHostContext& ctx,
        std::span<const VMValue> eventArgs,
        bool enableLiveWire,
        LiveWireFrameTelemetry* outTelemetry = nullptr,
        u32 maxCycles = kDefaultCycleBudget)
    {
        auto it = chunk.eventEntryPoints.find(eventHash);
        if (it == chunk.eventEntryPoints.end()) return VMExecStatus::InvalidEntry;

        std::array<VMValue, kMaxRegisters> regs{};
        const size_t copyCount = std::min(eventArgs.size(), static_cast<size_t>(8));
        for (size_t i = 0; i < copyCount; ++i) regs[i] = eventArgs[i];

        std::shared_ptr<const BytecodeChunk> emptyOwner;
        return enableLiveWire
            ? ExecuteLoop<true>(chunk, emptyOwner, it->second, regs, ctx, maxCycles, outTelemetry)
            : ExecuteLoop<false>(chunk, emptyOwner, it->second, regs, ctx, maxCycles, nullptr);
    }

    void TickLatentFibers(f32 dt, entt::registry& registry, bool enableLiveWire,
                          LiveWireFrameTelemetry* outTelemetry = nullptr)
    {
        for (size_t i = 0; i < m_fibers.size(); ) {
            m_fibers[i].remainingSeconds -= dt;
            if (m_fibers[i].remainingSeconds <= 0.0f) {
                SuspendedFiber f = std::move(m_fibers[i]);
                m_fibers[i] = std::move(m_fibers.back());
                m_fibers.pop_back();

                if (!f.chunk || !registry.valid(f.owner)) continue;
                VMHostContext ctx{ &registry, f.owner, f.variables, &f.chunk->stringTable, f.userData };
                if (enableLiveWire)
                    ExecuteLoop<true>(*f.chunk, f.chunk, f.resumeIp, f.savedRegs, ctx, kDefaultCycleBudget, outTelemetry);
                else
                    ExecuteLoop<false>(*f.chunk, f.chunk, f.resumeIp, f.savedRegs, ctx, kDefaultCycleBudget, nullptr);
            } else {
                ++i;
            }
        }
    }

    size_t GetActiveFiberCount() const noexcept { return m_fibers.size(); }
    void ClearFibers() noexcept { m_fibers.clear(); }

private:
    template <bool EnableLiveWire>
    VMExecStatus ExecuteLoop(
        const BytecodeChunk& chunk,
        const std::shared_ptr<const BytecodeChunk>& chunkOwner,
        u32 startIp,
        std::array<VMValue, kMaxRegisters>& R,
        VMHostContext& ctx,
        u32 cycleBudget,
        LiveWireFrameTelemetry* telemetry)
    {
        const Instruction* const code = chunk.code.data();
        const u32 codeSize            = static_cast<u32>(chunk.code.size());
        const VMValue* const consts   = chunk.constants.data();
        const u32 constCount          = static_cast<u32>(chunk.constants.size());
        if (!ctx.stringTable) ctx.stringTable = &chunk.stringTable;

        auto validReg = [](u8 idx) noexcept { return idx < kMaxRegisters; };

        u32 ip = startIp;
        u32 cyclesLeft = cycleBudget;

        while (ip < codeSize) {
            if (--cyclesLeft == 0) {
                if constexpr (EnableLiveWire) {
                    if (telemetry) {
                        telemetry->haltedByWatchdog = true;
                        telemetry->offendingNodeId  = (ip < chunk.debugSymbols.size()) ? chunk.debugSymbols[ip].nodeId : 0;
                        telemetry->humanDiagnostic  =
                            "Watchdog activado: se supero el limite de seguridad de ciclos "
                            "(posible bucle infinito). Revisa el nodo resaltado.";
                    }
                }
                return VMExecStatus::WatchdogTripped;
            }

            const u32 currIp = ip++;
            const Instruction ins = code[currIp];
            const u8 a = ins.A();
            const u8 b = ins.B();
            const u8 c = ins.C();

            switch (ins.Op()) {
                case OpCode::LOAD_CONST: {
                    const u16 bx = ins.Bx();
                    if (!validReg(a) || bx >= constCount) return VMExecStatus::InvalidEntry;
                    R[a] = consts[bx];
                    break;
                }
                case OpCode::MOV:
                    if (!validReg(a) || !validReg(b)) return VMExecStatus::InvalidEntry;
                    R[a] = R[b];
                    break;
                case OpCode::ADD_F:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromFloat(R[b].f + R[c].f);
                    break;
                case OpCode::SUB_F:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromFloat(R[b].f - R[c].f);
                    break;
                case OpCode::MUL_F:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromFloat(R[b].f * R[c].f);
                    break;
                case OpCode::CMP_GT_F:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromBool(R[b].f > R[c].f);
                    break;
                case OpCode::CMP_LT_I:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromBool(R[b].i < R[c].i);
                    break;
                case OpCode::ADD_I:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromInt(R[b].i + R[c].i);
                    break;
                case OpCode::JMP: {
                    const i64 nextIp = static_cast<i64>(ip) + static_cast<i64>(ins.sJx());
                    if (nextIp < 0 || nextIp > static_cast<i64>(codeSize)) return VMExecStatus::InvalidEntry;
                    ip = static_cast<u32>(nextIp);
                    break;
                }
                case OpCode::JMP_IF_FALSE: {
                    if (!validReg(a)) return VMExecStatus::InvalidEntry;
                    if (!R[a].b) {
                        const i64 nextIp = static_cast<i64>(ip) + static_cast<i64>(ins.sBx());
                        if (nextIp < 0 || nextIp > static_cast<i64>(codeSize)) return VMExecStatus::InvalidEntry;
                        ip = static_cast<u32>(nextIp);
                    }
                    break;
                }
                case OpCode::CALL_HOST:
                    if (!validReg(a) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    if (auto fn = m_hostTable[b]) R[a] = fn(ctx, &R[c]);
                    break;
                case OpCode::YIELD_DELAY: {
                    if (!validReg(a)) return VMExecStatus::InvalidEntry;
                    SuspendedFiber fiber;
                    fiber.chunk            = chunkOwner ? chunkOwner : std::make_shared<const BytecodeChunk>(chunk);
                    fiber.owner            = ctx.selfEntity;
                    fiber.resumeIp         = ip;
                    fiber.remainingSeconds = std::max(0.0f, R[a].AsFloat());
                    fiber.variables        = ctx.variables;
                    fiber.userData         = ctx.userData;
                    fiber.savedRegs        = R;
                    m_fibers.push_back(std::move(fiber));
                    return VMExecStatus::YieldedLatent;
                }
                case OpCode::HALT: return VMExecStatus::Completed;
                case OpCode::DIV_F: {
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    const f32 denom = R[c].AsFloat();
                    R[a] = VMValue::FromFloat(std::abs(denom) > 1e-6f ? (R[b].AsFloat() / denom) : 0.0f);
                    break;
                }
                case OpCode::CMP_LT_F:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromBool(R[b].AsFloat() < R[c].AsFloat());
                    break;
                case OpCode::CMP_EQ_F:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromBool(std::abs(R[b].AsFloat() - R[c].AsFloat()) < 1e-4f);
                    break;
                case OpCode::CMP_NEQ_F:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromBool(std::abs(R[b].AsFloat() - R[c].AsFloat()) >= 1e-4f);
                    break;
                case OpCode::LOGIC_AND:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromBool(R[b].AsBool() && R[c].AsBool());
                    break;
                case OpCode::LOGIC_OR:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromBool(R[b].AsBool() || R[c].AsBool());
                    break;
                case OpCode::LOGIC_NOT:
                    if (!validReg(a) || !validReg(b)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromBool(!R[b].AsBool());
                    break;
                case OpCode::LOAD_VAR: {
                    const u16 bx = ins.Bx();
                    if (!validReg(a)) return VMExecStatus::InvalidEntry;
                    if (ctx.variables && bx < ctx.variables->size()) {
                        R[a] = (*ctx.variables)[bx];
                    } else if (bx < chunk.defaultVariables.size()) {
                        R[a] = chunk.defaultVariables[bx];
                    } else {
                        R[a] = {};
                    }
                    break;
                }
                case OpCode::STORE_VAR: {
                    const u16 bx = ins.Bx();
                    if (!validReg(a)) return VMExecStatus::InvalidEntry;
                    if (ctx.variables) {
                        if (bx >= ctx.variables->size()) ctx.variables->resize(static_cast<size_t>(bx) + 1u);
                        (*ctx.variables)[bx] = R[a];
                    }
                    break;
                }
                case OpCode::MAKE_VEC3:
                    if (!validReg(a) || !validReg(b) || !validReg(static_cast<u8>(b + 1)) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromVec3(Vec3(R[b].AsFloat(), R[b + 1].AsFloat(), R[c].AsFloat()));
                    break;
                case OpCode::ADD_V3:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromVec3(R[b].v3 + R[c].v3);
                    break;
                case OpCode::SUB_V3:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromVec3(R[b].v3 - R[c].v3);
                    break;
                case OpCode::MUL_V3_F:
                    if (!validReg(a) || !validReg(b) || !validReg(c)) return VMExecStatus::InvalidEntry;
                    R[a] = VMValue::FromVec3(R[b].v3 * R[c].AsFloat());
                    break;
                default: break;
            }

            if constexpr (EnableLiveWire) {
                if (telemetry && currIp < chunk.debugSymbols.size() &&
                    telemetry->pulses.size() < kMaxLiveWirePulses)
                {
                    const auto& sym = chunk.debugSymbols[currIp];
                    if (sym.activeLinkId != 0) {
                        VMValue sample = (sym.watchedReg < kMaxRegisters) ? R[sym.watchedReg] : VMValue{};
                        telemetry->pulses.push_back({
                            sym.nodeId, sym.activeLinkId, sample, cycleBudget - cyclesLeft
                        });
                    }
                }
            }
        }
        return VMExecStatus::Completed;
    }

    std::array<HostNativeFn, 256> m_hostTable{};
    std::vector<SuspendedFiber>   m_fibers;
};

} // namespace StrataEngine::StrataGraph
