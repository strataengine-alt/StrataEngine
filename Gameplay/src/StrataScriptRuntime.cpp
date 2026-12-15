#include "Gameplay/StrataScriptRuntime.hpp"
#include "Gameplay/NodeCodeCompiler.hpp"
#include "Core/PathResolver.hpp"
#include "Physics/JoltPhysicsBackend.hpp"

#include <Windows.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>

namespace StrataEngine::Gameplay {

namespace {

entt::entity ResolveTargetEntity(const StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue& arg) noexcept {
    if (arg.tag == StrataGraph::ValueTag::Entity && arg.entity != entt::null &&
        ctx.registry && ctx.registry->valid(arg.entity)) {
        return arg.entity;
    }
    return ctx.selfEntity;
}

std::string ResolveString(const StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue& arg) {
    if (arg.tag == StrataGraph::ValueTag::String && ctx.stringTable && arg.strIdx < ctx.stringTable->size()) {
        return (*ctx.stringTable)[arg.strIdx];
    }
    if (arg.tag == StrataGraph::ValueTag::Float) return std::to_string(arg.f);
    if (arg.tag == StrataGraph::ValueTag::Int)   return std::to_string(arg.i);
    if (arg.tag == StrataGraph::ValueTag::Bool)  return arg.b ? "true" : "false";
    if (arg.tag == StrataGraph::ValueTag::Vec3) {
        return "(" + std::to_string(arg.v3.x) + ", " + std::to_string(arg.v3.y) + ", " + std::to_string(arg.v3.z) + ")";
    }
    return {};
}

} // namespace

StrataScriptRuntime::StrataScriptRuntime() {
    RegisterHostFunctions();
}

void StrataScriptRuntime::EmitSignal(const std::string& signalName) {
    if (!signalName.empty()) {
        pendingSignals_.push_back(signalName);
    }
}

void StrataScriptRuntime::Reset() noexcept {
    vm_.ClearFibers();
    entityStates_.clear();
    chunkCache_.clear();
    pendingSignals_.clear();
    telemetry_.Clear();
}

void StrataScriptRuntime::RegisterHostFunctions() {
    vm_.RegisterHostFunction(HostFnId::kPrintString,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            const std::string msg = ResolveString(ctx, args[0]);
            if (auto* self = static_cast<StrataScriptRuntime*>(ctx.userData); self && self->logCallback_) {
                self->logCallback_("[StrataVM] " + msg);
            } else {
                OutputDebugStringA(("[StrataVM] " + msg + "\n").c_str());
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kEmitSignal,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            if (auto* self = static_cast<StrataScriptRuntime*>(ctx.userData)) {
                self->EmitSignal(ResolveString(ctx, args[0]));
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kGetSelf,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue*) -> StrataGraph::VMValue {
            return StrataGraph::VMValue::FromEntity(ctx.selfEntity);
        });

    vm_.RegisterHostFunction(HostFnId::kFindEntityByName,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            if (!ctx.registry) return StrataGraph::VMValue::FromEntity(entt::null);
            const std::string target = ResolveString(ctx, args[0]);
            for (auto [e, tag] : ctx.registry->view<TagComponent>().each()) {
                if (tag.name == target) return StrataGraph::VMValue::FromEntity(e);
            }
            return StrataGraph::VMValue::FromEntity(entt::null);
        });

    vm_.RegisterHostFunction(HostFnId::kFindEntityByTag,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            if (!ctx.registry) return StrataGraph::VMValue::FromEntity(entt::null);
            const std::string target = ResolveString(ctx, args[0]);
            for (auto [e, tag] : ctx.registry->view<TagComponent>().each()) {
                if (tag.tag == target) return StrataGraph::VMValue::FromEntity(e);
            }
            return StrataGraph::VMValue::FromEntity(entt::null);
        });

    vm_.RegisterHostFunction(HostFnId::kGetActorLocation,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (ctx.registry && ctx.registry->valid(e)) {
                if (const auto* tr = ctx.registry->try_get<TransformComponent>(e)) {
                    return StrataGraph::VMValue::FromVec3(tr->position);
                }
            }
            return StrataGraph::VMValue::FromVec3(Vec3::Zero());
        });

    vm_.RegisterHostFunction(HostFnId::kSetActorLocation,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (ctx.registry && ctx.registry->valid(e)) {
                if (auto* tr = ctx.registry->try_get<TransformComponent>(e)) {
                    tr->position = args[1].v3;
                    tr->shadowCacheDirty = true;
                }
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kAddActorWorldOffset,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (ctx.registry && ctx.registry->valid(e)) {
                if (auto* tr = ctx.registry->try_get<TransformComponent>(e)) {
                    tr->position += args[1].v3;
                    tr->shadowCacheDirty = true;
                }
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kGetActorRotation,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (ctx.registry && ctx.registry->valid(e)) {
                if (const auto* tr = ctx.registry->try_get<TransformComponent>(e)) {
                    return StrataGraph::VMValue::FromVec3(tr->rotation);
                }
            }
            return StrataGraph::VMValue::FromVec3(Vec3::Zero());
        });

    vm_.RegisterHostFunction(HostFnId::kSetActorRotation,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (ctx.registry && ctx.registry->valid(e)) {
                if (auto* tr = ctx.registry->try_get<TransformComponent>(e)) {
                    tr->rotation = args[1].v3;
                    tr->shadowCacheDirty = true;
                }
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kAddActorLocalRot,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (ctx.registry && ctx.registry->valid(e)) {
                if (auto* tr = ctx.registry->try_get<TransformComponent>(e)) {
                    tr->rotation += args[1].v3;
                    tr->shadowCacheDirty = true;
                }
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kGetActorScale,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (ctx.registry && ctx.registry->valid(e)) {
                if (const auto* tr = ctx.registry->try_get<TransformComponent>(e)) {
                    return StrataGraph::VMValue::FromVec3(tr->scale);
                }
            }
            return StrataGraph::VMValue::FromVec3(Vec3::One());
        });

    vm_.RegisterHostFunction(HostFnId::kSetActorScale,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (ctx.registry && ctx.registry->valid(e)) {
                if (auto* tr = ctx.registry->try_get<TransformComponent>(e)) {
                    tr->scale = args[1].v3;
                    tr->shadowCacheDirty = true;
                }
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kSetMaterialColor,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (ctx.registry && ctx.registry->valid(e)) {
                if (auto* mat = ctx.registry->try_get<MaterialComponent>(e)) {
                    mat->albedo = args[1].v3;
                }
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kSetMaterialScalar,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (ctx.registry && ctx.registry->valid(e)) {
                if (auto* mat = ctx.registry->try_get<MaterialComponent>(e)) {
                    const std::string prop = ResolveString(ctx, args[1]);
                    const f32 val = args[2].AsFloat();
                    if (prop == "metallic")               mat->metallic = val;
                    else if (prop == "roughness")         mat->roughness = val;
                    else if (prop == "emissiveIntensity") mat->emissiveIntensity = val;
                    else if (prop == "clearcoatWeight")   mat->clearcoatWeight = val;
                }
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kAddImpulse,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (auto* phys = Physics::JoltPhysicsBackend::GetActive()) {
                phys->AddImpulse(e, args[1].v3);
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kAddForce,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (auto* phys = Physics::JoltPhysicsBackend::GetActive()) {
                phys->AddForce(e, args[1].v3);
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kSetSimulatePhysics,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (auto* phys = Physics::JoltPhysicsBackend::GetActive()) {
                phys->SetSimulatePhysics(e, args[1].AsBool());
            }
            return {};
        });

    vm_.RegisterHostFunction(HostFnId::kDestroyActor,
        [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
            entt::entity e = ResolveTargetEntity(ctx, args[0]);
            if (ctx.registry && ctx.registry->valid(e)) {
                ctx.registry->destroy(e);
            }
            return {};
        });
}

std::shared_ptr<const StrataGraph::BytecodeChunk> StrataScriptRuntime::LoadOrCompileChunk(const std::string& path) {
    if (path.empty()) return nullptr;
    auto it = chunkCache_.find(path);
    if (it != chunkCache_.end()) return it->second;

    // 1. Try precompiled .sbc from custom loader (e.g., StrataPak archive in standalone .exe)
    if (bytecodeLoader_) {
        std::vector<u8> bytes;
        if (bytecodeLoader_(path, bytes) && !bytes.empty()) {
            auto chunk = std::make_shared<StrataGraph::BytecodeChunk>();
            if (StrataGraph::DeserializeBytecodeChunk(bytes.data(), bytes.size(), *chunk)) {
                chunkCache_[path] = chunk;
                return chunk;
            }
        }
    }

    // 2. Try loading precompiled .sbc directly from disk
    const std::string resolvedPath = std::filesystem::exists(path)
        ? path
        : Core::PathResolver::Resolve(path);

    if (resolvedPath.size() >= 4 && resolvedPath.compare(resolvedPath.size() - 4, 4, ".sbc") == 0) {
        auto chunk = std::make_shared<StrataGraph::BytecodeChunk>();
        if (StrataGraph::LoadBytecodeChunkFromFile(resolvedPath, *chunk)) {
            chunkCache_[path] = chunk;
            return chunk;
        }
        return nullptr;
    }

    // 3. Compile .ncode.json or .scon.json on the fly into StrataGameplayVM bytecode
    auto compiled = NodeCodeCompiler::CompileFromFile(resolvedPath);
    if (compiled.Valid()) {
        chunkCache_[path] = compiled.chunk;
        return compiled.chunk;
    }
    return nullptr;
}

void StrataScriptRuntime::ApplyOverrides(EntityVMState& st, const NodeCodeComponent& nc) {
    if (!st.chunk) return;
    st.variables = st.chunk->defaultVariables;
    for (size_t i = 0; i < st.chunk->variableNames.size(); ++i) {
        auto it = nc.varOverrides.find(st.chunk->variableNames[i]);
        if (it == nc.varOverrides.end()) continue;
        if (i >= st.variables.size()) st.variables.resize(i + 1u);
        auto& v = st.variables[i];
        const std::string& raw = it->second;
        if (v.tag == StrataGraph::ValueTag::Bool) {
            v = StrataGraph::VMValue::FromBool(raw == "true" || raw == "1");
        } else if (v.tag == StrataGraph::ValueTag::Int) {
            v = StrataGraph::VMValue::FromInt(std::atoi(raw.c_str()));
        } else {
            v = StrataGraph::VMValue::FromFloat(static_cast<f32>(std::atof(raw.c_str())));
        }
    }
}

void StrataScriptRuntime::Tick(entt::registry* registry, f32 dt, bool enableLiveWire) {
    if (!registry) return;
    telemetry_.Clear();

    // Clean up states for destroyed entities
    for (auto it = entityStates_.begin(); it != entityStates_.end(); ) {
        if (!registry->valid(it->first) || !registry->all_of<NodeCodeComponent>(it->first)) {
            it = entityStates_.erase(it);
        } else {
            ++it;
        }
    }

    // Load/compile & run BeginPlay + Tick
    std::vector<entt::entity> entities;
    for (auto e : registry->view<NodeCodeComponent>()) {
        entities.push_back(e);
    }

    for (auto entity : entities) {
        if (!registry->valid(entity)) continue;
        auto* nc = registry->try_get<NodeCodeComponent>(entity);
        if (!nc || !nc->enabled || nc->graphPath.empty()) continue;

        auto& st = entityStates_[entity];
        if (st.loadedPath != nc->graphPath || !st.chunk) {
            st.loadedPath = nc->graphPath;
            st.chunk = LoadOrCompileChunk(nc->graphPath);
            st.started = false;
            ApplyOverrides(st, *nc);
        }
        if (!st.chunk) continue;

        StrataGraph::VMHostContext ctx{ registry, entity, &st.variables, &st.chunk->stringTable, this };
        if (!st.started && nc->autoStart) {
            st.started = true;
            vm_.DispatchEvent(st.chunk, StrataGraph::EventIds::kBeginPlay, ctx, {}, enableLiveWire, &telemetry_);
            if (!registry->valid(entity)) continue;
        }

        const StrataGraph::VMValue dtArg = StrataGraph::VMValue::FromFloat(dt);
        vm_.DispatchEvent(st.chunk, StrataGraph::EventIds::kTick, ctx, std::span<const StrataGraph::VMValue>(&dtArg, 1), enableLiveWire, &telemetry_);
    }

    // Dispatch Jolt physics contact events to bytecode scripts
    if (auto* phys = Physics::JoltPhysicsBackend::GetActive()) {
        const auto events = phys->ConsumeContactEvents();
        for (const auto& ev : events) {
            u64 evHash = StrataGraph::EventIds::kHit;
            if (ev.type == Physics::ContactEventType::BeginOverlap) evHash = StrataGraph::EventIds::kBeginOverlap;
            if (ev.type == Physics::ContactEventType::EndOverlap)   evHash = StrataGraph::EventIds::kEndOverlap;

            auto dispatchOne = [&](entt::entity target, entt::entity other) {
                auto it = entityStates_.find(target);
                if (it == entityStates_.end() || !it->second.chunk || !registry->valid(target)) return;
                StrataGraph::VMHostContext ctx{ registry, target, &it->second.variables, &it->second.chunk->stringTable, this };
                const StrataGraph::VMValue args[2] = {
                    StrataGraph::VMValue::FromEntity(other),
                    StrataGraph::VMValue::FromVec3(ev.hitPosition)
                };
                vm_.DispatchEvent(it->second.chunk, evHash, ctx, args, enableLiveWire, &telemetry_);
            };
            dispatchOne(ev.entityA, ev.entityB);
            dispatchOne(ev.entityB, ev.entityA);
        }
    }

    // Dispatch signals emitted during this frame
    if (!pendingSignals_.empty()) {
        std::vector<std::string> signals;
        signals.swap(pendingSignals_);
        for (const auto& sig : signals) {
            const u64 sigHash = StrataGraph::EventIds::Signal(sig);
            for (auto& [entity, st] : entityStates_) {
                if (!st.chunk || !registry->valid(entity)) continue;
                StrataGraph::VMHostContext ctx{ registry, entity, &st.variables, &st.chunk->stringTable, this };
                vm_.DispatchEvent(st.chunk, sigHash, ctx, {}, enableLiveWire, &telemetry_);
            }
        }
    }

    // Tick suspended latent Delay fibers
    vm_.TickLatentFibers(dt, *registry, enableLiveWire, &telemetry_);
}

} // namespace StrataEngine::Gameplay
