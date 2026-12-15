#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "StrataGraph/StrataGameplayVM.hpp"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Gameplay {

class StrataScriptRuntime {
public:
    using LogCallback = std::function<void(const std::string&)>;
    using BytecodeLoader = std::function<bool(const std::string& path, std::vector<u8>& outBytes)>;

    StrataScriptRuntime();

    void SetLogCallback(LogCallback cb) { logCallback_ = std::move(cb); }
    void SetBytecodeLoader(BytecodeLoader loader) { bytecodeLoader_ = std::move(loader); }

    void EmitSignal(const std::string& signalName);
    void Reset() noexcept;

    // Runs BeginPlay, Tick, Jolt contact events, signals, and latent Delay fibers via StrataGameplayVM
    void Tick(entt::registry* registry, f32 dt, bool enableLiveWire = false);

    const StrataGraph::LiveWireFrameTelemetry& GetTelemetry() const noexcept { return telemetry_; }
    size_t GetActiveFiberCount() const noexcept { return vm_.GetActiveFiberCount(); }
    size_t GetLoadedScriptCount() const noexcept { return chunkCache_.size(); }

private:
    struct EntityVMState {
        std::string loadedPath;
        std::shared_ptr<const StrataGraph::BytecodeChunk> chunk;
        std::vector<StrataGraph::VMValue> variables;
        bool started = false;
    };

    void RegisterHostFunctions();
    std::shared_ptr<const StrataGraph::BytecodeChunk> LoadOrCompileChunk(const std::string& path);
    void ApplyOverrides(EntityVMState& st, const NodeCodeComponent& nc);

    StrataGraph::StrataGameplayVM vm_;
    StrataGraph::LiveWireFrameTelemetry telemetry_;
    std::unordered_map<std::string, std::shared_ptr<const StrataGraph::BytecodeChunk>> chunkCache_;
    std::unordered_map<entt::entity, EntityVMState> entityStates_;
    std::vector<std::string> pendingSignals_;
    LogCallback logCallback_;
    BytecodeLoader bytecodeLoader_;
};

} // namespace StrataEngine::Gameplay
