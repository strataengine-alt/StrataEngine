#pragma once

#include "Core/ECS.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "StrataGraph/StrataGameplayVM.hpp"

#include <imgui.h>
#include <string>

namespace StrataEngine {

class StrataGraphPanel {
public:
    StrataGraphPanel() {
        RegisterDefaultHostFunctions();
        BuildRecipeImpulse();
    }

    void Render() noexcept {
        auto* reg = EditorContext::GetRegistry();
        f32 dt = ImGui::GetIO().DeltaTime;
        if (reg && dt > 0.0f && vm_.GetActiveFiberCount() > 0) {
            vm_.TickLatentFibers(dt, *reg, liveWireEnabled_, &telemetry_);
        }

        if (!ImGui::Begin("Script VM Debugger")) {
            ImGui::End();
            return;
        }

        ImGui::TextUnformatted("Smart Recipes (Modo Creador):");
        if (ImGui::Button("1. Impulso +Y")) {
            selectedRecipe_ = 0;
            BuildRecipeImpulse();
        }
        ImGui::SameLine();
        if (ImGui::Button("2. Pulso Emisivo (Delay)")) {
            selectedRecipe_ = 1;
            BuildRecipeLatentGlow();
        }
        ImGui::SameLine();
        if (ImGui::Button("3. Test Watchdog (Loop)")) {
            selectedRecipe_ = 2;
            BuildRecipeWatchdogTest();
        }

        ImGui::Separator();
        ImGui::Checkbox("Live Wire Debugger", &liveWireEnabled_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110.0f);
        ImGui::DragFloat("Param (Fuerza/Delay)", &recipeParam_, 0.1f, 0.1f, 20.0f);
        ImGui::SameLine();

        if (ImGui::Button("Run on Selected")) {
            ExecuteActiveChunk();
        }

        ImGui::TextDisabled("Active Latent Fibers: %zu | Instructions: %zu",
                            vm_.GetActiveFiberCount(), activeChunk_.code.size());

        if (telemetry_.haltedByWatchdog) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.35f, 0.30f, 1.0f));
            ImGui::TextWrapped("[WATCHDOG] %s (Nodo #%llu)",
                               telemetry_.humanDiagnostic.c_str(),
                               static_cast<unsigned long long>(telemetry_.offendingNodeId));
            ImGui::PopStyleColor();
        }

        ImGui::Separator();
        if (ImGui::BeginChild("GraphNodesView", ImVec2(0, 140), true)) {
            ImGui::Text("Grafo activo: %s", activeGraph_.name.c_str());
            for (const auto& node : activeGraph_.nodes) {
                bool isOffending = telemetry_.haltedByWatchdog && (node.nodeId == telemetry_.offendingNodeId);
                if (isOffending) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.3f, 0.25f, 1.0f));
                ImGui::BulletText("[Node #%llu] %s (%s)",
                                  static_cast<unsigned long long>(node.nodeId),
                                  node.title.c_str(),
                                  node.typeKey.c_str());
                if (isOffending) ImGui::PopStyleColor();
            }
        }
        ImGui::EndChild();

        if (liveWireEnabled_ && !telemetry_.pulses.empty()) {
            ImGui::TextUnformatted("Live Wire Telemetry:");
            if (ImGui::BeginChild("LiveWireLog", ImVec2(0, 90), true)) {
                for (const auto& p : telemetry_.pulses) {
                    if (p.observedValue.tag == StrataGraph::ValueTag::Float) {
                        ImGui::Text("Cycle %u | Node #%llu -> Link #%llu | Float = %.2f",
                                    p.cycleAtPulse,
                                    static_cast<unsigned long long>(p.nodeId),
                                    static_cast<unsigned long long>(p.linkId),
                                    p.observedValue.f);
                    } else {
                        ImGui::Text("Cycle %u | Node #%llu -> Link #%llu",
                                    p.cycleAtPulse,
                                    static_cast<unsigned long long>(p.nodeId),
                                    static_cast<unsigned long long>(p.linkId));
                    }
                }
            }
            ImGui::EndChild();
        }

        ImGui::End();
    }

private:
    static constexpr u64 kEventTrigger = 0x1001u;
    static constexpr u8  kHostApplyImpulseY    = 1;
    static constexpr u8  kHostSetEmissivePower = 2;

    void RegisterDefaultHostFunctions() {
        vm_.RegisterHostFunction(kHostApplyImpulseY,
            [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
                if (!ctx.registry || !ctx.registry->valid(ctx.selfEntity)) return {};
                f32 strength = args[0].f;
                if (auto* rb = ctx.registry->try_get<RigidBodyComponent>(ctx.selfEntity)) {
                    rb->velocity.y += strength;
                } else if (auto* tr = ctx.registry->try_get<TransformComponent>(ctx.selfEntity)) {
                    tr->position.y += strength * 0.2f;
                    tr->shadowCacheDirty = true;
                }
                ConsolePanel::LogInfo("[StrataGraph] ApplyImpulseY(" + std::to_string(strength) + ")");
                return StrataGraph::VMValue::FromFloat(strength);
            });

        vm_.RegisterHostFunction(kHostSetEmissivePower,
            [](StrataGraph::VMHostContext& ctx, const StrataGraph::VMValue* args) -> StrataGraph::VMValue {
                if (!ctx.registry || !ctx.registry->valid(ctx.selfEntity)) return {};
                f32 power = args[0].f;
                auto& mat = ctx.registry->get_or_emplace<MaterialComponent>(ctx.selfEntity);
                mat.emissive = Vec3(0.25f, 0.85f, 1.0f);
                mat.emissiveIntensity = power;
                ConsolePanel::LogInfo("[StrataGraph] SetEmissiveIntensity(" + std::to_string(power) + ")");
                return StrataGraph::VMValue::FromFloat(power);
            });
    }

    void BuildRecipeImpulse() {
        activeGraph_ = {};
        activeGraph_.name = "SmartRecipe_ApplyImpulseY";
        activeGraph_.nodes = {
            { 1, "Event.OnTrigger", "Al Activar", {}, {} },
            { 2, "Physics.ApplyImpulseY", "Impulso Vertical (+Y)", {}, {} }
        };

        activeChunk_ = {};
        activeChunk_.name = activeGraph_.name;
        activeChunk_.constants = { StrataGraph::VMValue::FromFloat(recipeParam_) };
        activeChunk_.eventEntryPoints[kEventTrigger] = 0;
        activeChunk_.code = {
            StrataGraph::Instruction::MakeABx(StrataGraph::OpCode::LOAD_CONST, 0, 0),
            StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, 1, kHostApplyImpulseY, 0),
            StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::HALT, 0, 0, 0)
        };
        activeChunk_.debugSymbols = {
            { 1, 10, 0 },
            { 2, 20, 1 },
            { 2, 0, 255 }
        };
    }

    void BuildRecipeLatentGlow() {
        activeGraph_ = {};
        activeGraph_.name = "SmartRecipe_LatentGlowDelay";
        activeGraph_.nodes = {
            { 1, "Event.OnTrigger", "Al Activar", {}, {} },
            { 2, "Material.SetEmissive", "Encender Emisivo (2.5)", {}, {} },
            { 3, "Flow.Delay", "Esperar (YIELD_DELAY)", {}, {} },
            { 4, "Material.SetEmissive", "Apagar Emisivo (0.0)", {}, {} }
        };

        activeChunk_ = {};
        activeChunk_.name = activeGraph_.name;
        activeChunk_.constants = {
            StrataGraph::VMValue::FromFloat(2.5f),
            StrataGraph::VMValue::FromFloat(std::max(0.2f, recipeParam_ * 0.25f)),
            StrataGraph::VMValue::FromFloat(0.0f)
        };
        activeChunk_.eventEntryPoints[kEventTrigger] = 0;
        activeChunk_.code = {
            StrataGraph::Instruction::MakeABx(StrataGraph::OpCode::LOAD_CONST, 0, 0),
            StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, 1, kHostSetEmissivePower, 0),
            StrataGraph::Instruction::MakeABx(StrataGraph::OpCode::LOAD_CONST, 2, 1),
            StrataGraph::Instruction::MakeABx(StrataGraph::OpCode::YIELD_DELAY, 2, 0),
            StrataGraph::Instruction::MakeABx(StrataGraph::OpCode::LOAD_CONST, 0, 2),
            StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::CALL_HOST, 1, kHostSetEmissivePower, 0),
            StrataGraph::Instruction::MakeABC(StrataGraph::OpCode::HALT, 0, 0, 0)
        };
        activeChunk_.debugSymbols = {
            { 1, 10, 0 }, { 2, 20, 1 }, { 3, 30, 2 }, { 3, 31, 2 },
            { 4, 40, 0 }, { 4, 41, 1 }, { 4, 0, 255 }
        };
    }

    void BuildRecipeWatchdogTest() {
        activeGraph_ = {};
        activeGraph_.name = "Test_WatchdogInfiniteLoop";
        activeGraph_.nodes = {
            { 1, "Event.OnTrigger", "Al Activar", {}, {} },
            { 99, "Flow.InfiniteLoop", "Bucle Infinito (Culpa)", {}, {} }
        };

        activeChunk_ = {};
        activeChunk_.name = activeGraph_.name;
        activeChunk_.eventEntryPoints[kEventTrigger] = 0;
        activeChunk_.code = {
            StrataGraph::Instruction::MakeJump(StrataGraph::OpCode::JMP, -1) // Salta a sí mismo
        };
        activeChunk_.debugSymbols = {
            { 99, 990, 255 }
        };
    }

    void ExecuteActiveChunk() {
        auto* reg = EditorContext::GetRegistry();
        entt::entity sel = EditorContext::GetSelectedEntity();
        if (!reg || sel == entt::null || !reg->valid(sel)) {
            ConsolePanel::LogWarning("[StrataGraph] Selecciona una entidad primero.");
            return;
        }

        if (selectedRecipe_ == 0) BuildRecipeImpulse();
        else if (selectedRecipe_ == 1) BuildRecipeLatentGlow();
        else BuildRecipeWatchdogTest();

        telemetry_.Clear();
        StrataGraph::VMHostContext ctx{ reg, sel };
        auto status = vm_.DispatchEvent(activeChunk_, kEventTrigger, ctx, {}, liveWireEnabled_, &telemetry_, 2000);
        if (status == StrataGraph::VMExecStatus::WatchdogTripped) {
            ConsolePanel::LogError("[StrataGraph] " + telemetry_.humanDiagnostic);
        }
    }

    StrataGraph::StrataGameplayVM vm_;
    StrataGraph::GraphAsset activeGraph_;
    StrataGraph::BytecodeChunk activeChunk_;
    StrataGraph::LiveWireFrameTelemetry telemetry_;
    bool liveWireEnabled_ = true;
    int  selectedRecipe_  = 0;
    f32  recipeParam_     = 6.0f;
};

} // namespace StrataEngine
