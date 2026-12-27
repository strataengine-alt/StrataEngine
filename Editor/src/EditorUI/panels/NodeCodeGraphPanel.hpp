#pragma once

#include "Editor/EditorContext.hpp"
#include "Editor/EditorHistory.hpp"
#include "EditorUI/core/EditableWidgets.hpp"
#include "EditorUI/core/SceneJsonCodec.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "EditorUI/panels/nodecode/NodeCodeTypes.hpp"
#include "EditorUI/panels/nodecode/NodeCodeVM.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <imgui.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace StrataEngine {

class NodeCodeGraphPanel {
public:
    NodeCodeGraphPanel() {
        BuildDefaultPreset();
    }

    void Render() noexcept {
        if (!LogicGraph::ActiveGraphRequest::Get().pendingOpenPath.empty()) {
            std::string reqPath = std::move(LogicGraph::ActiveGraphRequest::Get().pendingOpenPath);
            bool asMission = LogicGraph::ActiveGraphRequest::Get().openAsMission;
            LogicGraph::ActiveGraphRequest::Get().pendingOpenPath.clear();
            LogicGraph::ActiveGraphRequest::Get().openAsMission = false;
            PushUndo();
            if (LogicGraph::LoadLogicGraphFromFile(reqPath, graph_)) {
                currentFilePath_ = reqPath;
                editingMissionGraph_ = asMission;
                selectedNodes_.clear();
                primarySelectedNode_ = 0;
                vm_.Reset();
                ConsolePanel::LogInfo(std::string(asMission ? "Mission Graph abierto: " : "Object NodeCode abierto: ") +
                    std::filesystem::path(reqPath).filename().string());
            }
        }

        const f32 dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.1f);
        vm_.UpdateTimers(dt);
        LogicGraph::ScreenMessageOverlay::Get().Update(dt);

        const bool playing = EditorContext::IsPlaying();
        const bool nodeCodeEnabled = LogicGraph::PlaySessionConfig::Get().runNodeCodeEvents;
        const bool activeNodeCodeSession = playing && nodeCodeEnabled;

        if (activeNodeCodeSession && !wasNodeCodeActive_) {
            vm_.Reset();
            vm_.TriggerEvent(graph_, LogicGraph::BpNodeKind::EventBeginPlay, dt);
        } else if (!activeNodeCodeSession && wasNodeCodeActive_) {
            vm_.TriggerEvent(graph_, LogicGraph::BpNodeKind::EventEndPlay, dt);
            LogicGraph::ScreenMessageOverlay::Get().Clear();
        }
        wasNodeCodeActive_ = activeNodeCodeSession;

        if (activeNodeCodeSession && !EditorContext::IsPaused()) {
            vm_.TickLatentActions(graph_, dt);
            if (autoTickInPlay_) {
                vm_.TriggerEvent(graph_, LogicGraph::BpNodeKind::EventTick, dt);
            }
        }

        LogicGraph::ScreenMessageOverlay::Get().RenderOnViewport();

        if (ImGui::Begin("Logic Graph")) {
            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
                EditorHistoryRouter::Get().SetActivePanel(
                    "Logic Graph",
                    [this]() { PerformUndo(); },
                    [this]() { PerformRedo(); },
                    [this]() { return !undoStack_.empty(); },
                    [this]() { return !redoStack_.empty(); });
            }
            DrawContextHeader();
            DrawToolbar(dt);
            ImGui::Separator();

            const f32 propsWidth = 260.0f;
            const f32 canvasW = std::max(240.0f, ImGui::GetContentRegionAvail().x - propsWidth - 8.0f);

            if (ImGui::BeginChild("NodeCodeCanvas", ImVec2(canvasW, 0.0f), true,
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoMove)) {
                DrawCanvas();
            }
            ImGui::EndChild();

            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                    std::string dropped(static_cast<const char*>(payload->Data));
                    std::string low = ToLower(dropped);
                    const bool isSnc = low.size() >= 9 && (low.substr(low.size() - 9) == ".snc.json" || low.substr(low.size() - 9) == ".sbp.json");
                    const bool isSmg = low.size() >= 9 && low.substr(low.size() - 9) == ".smg.json";
                    if (isSnc || isSmg) {
                        PushUndo();
                        if (LogicGraph::LoadLogicGraphFromFile(dropped, graph_)) {
                            currentFilePath_ = dropped;
                            editingMissionGraph_ = isSmg;
                            if (isSmg) EditorDetail::CurrentMissionGraphPath() = dropped;
                            selectedNodes_.clear(); primarySelectedNode_ = 0; vm_.Reset();
                            ConsolePanel::LogInfo("NodeCode cargado por Drag & Drop: " + std::filesystem::path(dropped).filename().string());
                        }
                    }
                }
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ENTITY")) {
                    entt::entity dragged = *static_cast<const entt::entity*>(payload->Data);
                    HandleDroppedEntity(dragged);
                }
                ImGui::EndDragDropTarget();
            }

            ImGui::SameLine();
            if (ImGui::BeginChild("NodeCodeProperties", ImVec2(propsWidth, 0.0f), true)) {
                DrawPropertiesPanel();
                ImGui::Separator();
                DrawFunctionsPanel();
                ImGui::Separator();
                DrawVariablesPanel();
            }
            ImGui::EndChild();

            DrawGroupPopup();
        }
        ImGui::End();
    }

private:
    using BpGraphData = LogicGraph::BpGraphData;
    using BpNode      = LogicGraph::BpNode;
    using BpLink      = LogicGraph::BpLink;
    using BpNodeKind  = LogicGraph::BpNodeKind;
    using BpPinType   = LogicGraph::BpPinType;

    static std::string ToLower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    void HandleDroppedEntity(entt::entity dragged) {
        auto* reg = EditorContext::GetRegistry();
        if (!reg || !reg->valid(dragged)) return;

        std::vector<entt::entity> entitiesToSpawn;
        if (EditorContext::IsEntitySelected(dragged) && EditorContext::GetSelectedEntities().size() > 1) {
            for (auto e : EditorContext::GetSelectedEntities()) {
                if (reg->valid(e)) entitiesToSpawn.push_back(e);
            }
        } else {
            entitiesToSpawn.push_back(dragged);
        }

        if (entitiesToSpawn.empty()) return;

        PushUndo();
        ImVec2 basePos = ScreenToGraph(lastCanvasOrigin_, ImGui::GetMousePos());
        selectedNodes_.clear();

        f32 yOffset = 0.0f;
        for (auto e : entitiesToSpawn) {
            std::string entityName = "Entity";
            if (const auto* tag = reg->try_get<TagComponent>(e); tag && !tag->name.empty()) {
                entityName = tag->name;
            }
            ImVec2 spawnPos(basePos.x, basePos.y + yOffset);
            u32 id = LogicGraph::CreateNode(graph_, BpNodeKind::FindEntityByName, spawnPos, "Target: " + entityName);
            if (auto* n = graph_.FindNode(id)) {
                n->strVal = entityName;
            }
            selectedNodes_.insert(id);
            primarySelectedNode_ = id;
            yOffset += 118.0f;
        }

        ConsolePanel::LogInfo("Referencia(s) de escena agregada(s) a NodeCode: " + std::to_string(entitiesToSpawn.size()));
    }

    void DrawContextHeader() {
        const ImVec4 activeCol(0.18f, 0.48f, 0.78f, 1.0f);
        const ImVec4 idleCol(0.22f, 0.24f, 0.29f, 1.0f);

        ImGui::PushStyleColor(ImGuiCol_Button, editingMissionGraph_ ? activeCol : idleCol);
        if (ImGui::SmallButton("Mission Graph (.smg.json)")) {
            editingMissionGraph_ = true;
            const std::string& mp = EditorDetail::CurrentMissionGraphPath();
            if (!mp.empty() && mp != currentFilePath_) {
                if (LogicGraph::LoadLogicGraphFromFile(mp, graph_)) {
                    currentFilePath_ = mp;
                    selectedNodes_.clear(); primarySelectedNode_ = 0; vm_.Reset();
                }
            }
        }
        ImGui::PopStyleColor();

        ImGui::SameLine();
        std::string objLabel = "Object Graph (.snc.json)";
        if (auto* reg = EditorContext::GetRegistry()) {
            entt::entity sel = EditorContext::GetSelectedEntity();
            if (sel != entt::null && reg->valid(sel)) {
                if (const auto* tag = reg->try_get<TagComponent>(sel)) {
                    objLabel = "Object: " + tag->name;
                }
            }
        }
        ImGui::PushStyleColor(ImGuiCol_Button, !editingMissionGraph_ ? activeCol : idleCol);
        if (ImGui::SmallButton(objLabel.c_str())) {
            editingMissionGraph_ = false;
            if (auto* reg = EditorContext::GetRegistry()) {
                entt::entity sel = EditorContext::GetSelectedEntity();
                if (sel != entt::null && reg->valid(sel)) {
                    if (const auto* nc = reg->try_get<NodeCodeComponent>(sel); nc && !nc->graphPath.empty()) {
                        if (LogicGraph::LoadLogicGraphFromFile(nc->graphPath, graph_)) {
                            currentFilePath_ = nc->graphPath;
                            selectedNodes_.clear(); primarySelectedNode_ = 0; vm_.Reset();
                        }
                    }
                }
            }
        }
        ImGui::PopStyleColor();

        ImGui::SameLine();
        const std::string fileLabel = currentFilePath_.empty()
            ? "[Sin guardar]"
            : ("[" + std::filesystem::path(currentFilePath_).filename().string() + "]");
        ImGui::TextDisabled("%s", fileLabel.c_str());
    }

    void PushUndo() {
        undoStack_.push_back(graph_);
        if (undoStack_.size() > 40) undoStack_.erase(undoStack_.begin());
        redoStack_.clear();
    }

    void PerformUndo() {
        if (undoStack_.empty()) return;
        redoStack_.push_back(graph_);
        graph_ = std::move(undoStack_.back());
        undoStack_.pop_back();
        selectedNodes_.clear(); primarySelectedNode_ = 0;
    }

    void PerformRedo() {
        if (redoStack_.empty()) return;
        undoStack_.push_back(graph_);
        graph_ = std::move(redoStack_.back());
        redoStack_.pop_back();
        selectedNodes_.clear(); primarySelectedNode_ = 0;
    }

    ImVec2 GraphToScreen(ImVec2 origin, ImVec2 gp) const noexcept {
        return ImVec2(origin.x + pan_.x + gp.x * zoom_, origin.y + pan_.y + gp.y * zoom_);
    }

    ImVec2 ScreenToGraph(ImVec2 origin, ImVec2 sp) const noexcept {
        return ImVec2((sp.x - origin.x - pan_.x) / zoom_, (sp.y - origin.y - pan_.y) / zoom_);
    }

    static std::string OpenNodeCodeDialog(bool isMission) {
        char fileBuf[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize     = sizeof(OPENFILENAMEA);
        ofn.lpstrFilter     = isMission
            ? "Strata Mission Graph (*.smg.json)\0*.smg.json\0All Files (*.*)\0*.*\0"
            : "Strata NodeCode (*.snc.json;*.smg.json)\0*.snc.json;*.smg.json\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile       = fileBuf;
        ofn.nMaxFile        = MAX_PATH;
        ofn.lpstrInitialDir = "E:\\StrataEngine\\Content";
        ofn.lpstrTitle      = isMission ? "Load Mission Graph (.smg.json)" : "Load NodeCode (.snc.json)";
        ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) return std::string(fileBuf);
        return {};
    }

    static std::string SaveNodeCodeDialog(bool isMission) {
        char fileBuf[MAX_PATH] = {};
        std::strncpy(fileBuf, isMission ? "Mission_01.smg.json" : "NewNodeCode.snc.json", MAX_PATH - 1);
        OPENFILENAMEA ofn{};
        ofn.lStructSize     = sizeof(OPENFILENAMEA);
        ofn.lpstrFilter     = isMission
            ? "Strata Mission Graph (*.smg.json)\0*.smg.json\0All Files (*.*)\0*.*\0"
            : "Strata NodeCode (*.snc.json;*.smg.json)\0*.snc.json;*.smg.json\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile       = fileBuf;
        ofn.nMaxFile        = MAX_PATH;
        ofn.lpstrInitialDir = "E:\\StrataEngine\\Content";
        ofn.lpstrTitle      = isMission ? "Save Mission Graph (.smg.json)" : "Save NodeCode (.snc.json)";
        ofn.lpstrDefExt     = "json";
        ofn.Flags           = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetSaveFileNameA(&ofn)) {
            std::string res(fileBuf);
            const std::string ext = isMission ? ".smg.json" : ".snc.json";
            if (res.size() < ext.size() || res.substr(res.size() - ext.size()) != ext) res += ext;
            return res;
        }
        return {};
    }

    void SelectSingleNode(u32 id) {
        selectedNodes_.clear();
        if (id != 0) selectedNodes_.insert(id);
        primarySelectedNode_ = id;
    }

    void ToggleNodeSelection(u32 id) {
        if (selectedNodes_.count(id)) {
            selectedNodes_.erase(id);
            primarySelectedNode_ = selectedNodes_.empty() ? 0 : *selectedNodes_.begin();
        } else {
            selectedNodes_.insert(id);
            primarySelectedNode_ = id;
        }
    }

    void DeleteSelectedNodes() {
        if (selectedNodes_.empty()) return;
        PushUndo();
        graph_.links.erase(std::remove_if(graph_.links.begin(), graph_.links.end(),
            [&](const BpLink& l) { return selectedNodes_.count(l.fromNode) || selectedNodes_.count(l.toNode); }), graph_.links.end());
        graph_.nodes.erase(std::remove_if(graph_.nodes.begin(), graph_.nodes.end(),
            [&](const BpNode& n) { return selectedNodes_.count(n.id) != 0; }), graph_.nodes.end());
        selectedNodes_.clear(); primarySelectedNode_ = 0;
    }

    void CreateGroupFromSelection(const std::string& groupName) {
        if (selectedNodes_.empty()) return;
        ImVec2 minP(1e9f, 1e9f), maxP(-1e9f, -1e9f);
        bool any = false;
        for (u32 id : selectedNodes_) {
            if (const auto* n = graph_.FindNode(id); n && n->kind != BpNodeKind::Comment) {
                minP.x = std::min(minP.x, n->pos.x); minP.y = std::min(minP.y, n->pos.y);
                maxP.x = std::max(maxP.x, n->pos.x + n->size.x); maxP.y = std::max(maxP.y, n->pos.y + n->size.y);
                any = true;
            }
        }
        if (!any) return;
        PushUndo();
        const f32 pad = 24.0f, topPad = 40.0f;
        u32 gid = LogicGraph::CreateNode(graph_, BpNodeKind::Comment, ImVec2(minP.x - pad, minP.y - topPad), groupName.empty() ? "Group" : groupName);
        if (auto* gNode = graph_.FindNode(gid)) gNode->size = ImVec2((maxP.x - minP.x) + pad * 2.0f, (maxP.y - minP.y) + topPad + pad);
        SelectSingleNode(gid);
    }

    void BuildDefaultPreset() {
        graph_ = BpGraphData{};
        undoStack_.clear(); redoStack_.clear();
        selectedNodes_.clear(); primarySelectedNode_ = 0;
        vm_.Reset(); pan_ = ImVec2(30.0f, 30.0f); zoom_ = 1.0f;

        u32 evBegin = LogicGraph::CreateNode(graph_, BpNodeKind::EventBeginPlay, ImVec2(30.0f,  50.0f));
        u32 printN  = LogicGraph::CreateNode(graph_, BpNodeKind::PrintString,    ImVec2(290.0f, 40.0f));
        if (auto* n = graph_.FindNode(printN)) {
            n->strVal = "Strata Engine NodeCode LIVE!";
            n->colorVal = Vec3(0.25f, 0.95f, 0.55f);
            n->durationVal = 4.0f;
        }
        LogicGraph::ConnectNodes(graph_, evBegin, 0, printN, 0);
    }

    void BuildMissionTargetPreset() {
        PushUndo();
        graph_ = BpGraphData{};
        editingMissionGraph_ = true;
        selectedNodes_.clear(); primarySelectedNode_ = 0; vm_.Reset();
        pan_ = ImVec2(25.0f, 25.0f); zoom_ = 0.92f;

        u32 evBegin = LogicGraph::CreateNode(graph_, BpNodeKind::EventBeginPlay,        ImVec2(25.0f,  40.0f));
        u32 refCube = LogicGraph::CreateNode(graph_, BpNodeKind::FindEntityByName,      ImVec2(25.0f,  175.0f), "Target: Cube");
        u32 setCol  = LogicGraph::CreateNode(graph_, BpNodeKind::SetMaterialColor,      ImVec2(280.0f, 40.0f));
        u32 printN  = LogicGraph::CreateNode(graph_, BpNodeKind::PrintString,           ImVec2(535.0f, 40.0f));

        if (auto* n = graph_.FindNode(refCube)) n->strVal = "Cube";
        if (auto* n = graph_.FindNode(setCol))  n->colorVal = Vec3(1.0f, 0.35f, 0.15f);
        if (auto* n = graph_.FindNode(printN))  { n->strVal = "Mission Graph controlo a 'Cube'!"; n->colorVal = Vec3(1.0f, 0.85f, 0.25f); }

        LogicGraph::ConnectNodes(graph_, evBegin, 0, setCol, 0);
        LogicGraph::ConnectNodes(graph_, refCube, 0, setCol, 2);
        LogicGraph::ConnectNodes(graph_, setCol,  0, printN, 0);
    }

    void BuildSpinActorPreset() {
        PushUndo();
        graph_ = BpGraphData{};
        selectedNodes_.clear(); primarySelectedNode_ = 0; vm_.Reset();
        pan_ = ImVec2(25.0f, 25.0f); zoom_ = 0.95f;

        u32 evBegin = LogicGraph::CreateNode(graph_, BpNodeKind::EventBeginPlay,        ImVec2(25.0f,  35.0f));
        u32 setCol  = LogicGraph::CreateNode(graph_, BpNodeKind::SetMaterialColor,      ImVec2(270.0f, 35.0f));
        u32 evTick  = LogicGraph::CreateNode(graph_, BpNodeKind::EventTick,             ImVec2(25.0f,  190.0f));
        u32 addRot  = LogicGraph::CreateNode(graph_, BpNodeKind::AddActorLocalRotation, ImVec2(270.0f, 190.0f));

        if (auto* n = graph_.FindNode(setCol)) { n->colorVal = Vec3(0.20f, 0.85f, 1.0f); }
        if (auto* n = graph_.FindNode(addRot)) { n->vecVal = Vec3(0.0f, 90.0f, 0.0f); n->flagA = true; }

        LogicGraph::ConnectNodes(graph_, evBegin, 0, setCol, 0);
        LogicGraph::ConnectNodes(graph_, evTick,  0, addRot, 0);
    }

    void DrawAddNodeMenuContents(ImVec2 spawnPos) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        if (pendingAutoConnect_) {
            ImGui::TextColored(ImVec4(0.45f, 0.90f, 1.0f, 1.0f), "Context Pin-Drop: Auto-Connect");
        }
        ImGui::SetNextItemWidth(195.0f);
        ImGui::InputTextWithHint("##NcNodeSearch", "Buscar nodo NodeCode...", nodeSearchBuf_, sizeof(nodeSearchBuf_));
        ImGui::Separator();

        // Determine dragged output pin type for Blueprint-style compatibility filtering
        bool filterByPin = false;
        BpPinType draggedType = BpPinType::Exec;
        if (pendingAutoConnect_) {
            if (const auto* srcNode = graph_.FindNode(pendingFromNode_)) {
                const auto srcOuts = LogicGraph::GetOutputPins(srcNode->kind);
                if (pendingFromPin_ < srcOuts.size()) {
                    draggedType = srcOuts[pendingFromPin_].type;
                    filterByPin = true;
                }
            }
        }

        auto findCompatibleInputPin = [&](BpNodeKind k) -> i32 {
            if (!filterByPin) return -1;
            const auto ins = LogicGraph::GetInputPins(k);
            for (u32 i = 0; i < ins.size(); ++i) {
                if (ins[i].type == draggedType) return static_cast<i32>(i);
            }
            return -1;
        };

        auto matches = [&](const char* name, BpNodeKind k) {
            if (filterByPin && findCompatibleInputPin(k) < 0) return false;
            if (nodeSearchBuf_[0] == '\0') return true;
            return ToLower(name).find(ToLower(nodeSearchBuf_)) != std::string::npos;
        };
        auto item = [&](const char* label, BpNodeKind k) {
            if (matches(label, k) && ImGui::MenuItem(label)) {
                PushUndo();
                u32 id = LogicGraph::CreateNode(graph_, k, spawnPos);
                if (pendingAutoConnect_) {
                    const i32 compatIn = findCompatibleInputPin(k);
                    if (compatIn >= 0) {
                        LogicGraph::ConnectNodes(graph_, pendingFromNode_, pendingFromPin_, id, static_cast<u32>(compatIn));
                    }
                    pendingAutoConnect_ = false;
                }
                SelectSingleNode(id);
            }
        };

        if (nodeSearchBuf_[0] != '\0') {
            item("Event BeginPlay", BpNodeKind::EventBeginPlay);
            item("Event Tick", BpNodeKind::EventTick);
            item("Event Hit", BpNodeKind::EventHit);
            item("Event ActorBeginOverlap", BpNodeKind::EventActorBeginOverlap);
            item("Event ActorEndOverlap", BpNodeKind::EventActorEndOverlap);
            item("Custom Event", BpNodeKind::CustomEvent);
            item("Function Entry", BpNodeKind::FunctionEntry);
            item("Function Return", BpNodeKind::FunctionReturn);
            item("Call Function", BpNodeKind::CallFunction);
            item("On Signal (Mission/Bus)", BpNodeKind::OnSignal);
            item("Emit Signal (Mission/Bus)", BpNodeKind::EmitSignal);
            item("Get Self", BpNodeKind::GetSelf);
            item("Scene Target Ref (By Name)", BpNodeKind::FindEntityByName);
            item("Find Entity by Tag", BpNodeKind::FindEntityByTag);
            item("Add Impulse (Jolt)", BpNodeKind::AddImpulse);
            item("Add Force (Jolt)", BpNodeKind::AddForce);
            item("Set Simulate Physics", BpNodeKind::SetSimulatePhysics);
            item("Line Trace (Raycast)", BpNodeKind::LineTrace);
            item("Branch (B)", BpNodeKind::Branch);
            item("Sequence (S)", BpNodeKind::Sequence);
            item("For Each Loop", BpNodeKind::ForEachLoop);
            item("Delay (D)", BpNodeKind::Delay);
            item("Timeline", BpNodeKind::Timeline);
            item("Get Actor Location", BpNodeKind::GetActorLocation);
            item("Set Actor Location", BpNodeKind::SetActorLocation);
            item("Add World Offset", BpNodeKind::AddActorWorldOffset);
            item("Add Local Rotation", BpNodeKind::AddActorLocalRotation);
            item("Set Material Color", BpNodeKind::SetMaterialColor);
            item("Set Material Scalar", BpNodeKind::SetMaterialScalar);
            item("Play Sound", BpNodeKind::PlaySound);
            item("Spawn Prefab", BpNodeKind::SpawnPrefab);
            item("Destroy Actor", BpNodeKind::DestroyActor);
            item("Make Array", BpNodeKind::MakeArray);
            item("Array Add", BpNodeKind::ArrayAdd);
            item("Make Map", BpNodeKind::MakeMap);
            item("Print String", BpNodeKind::PrintString);
            item("Comment / Group (C)", BpNodeKind::Comment);
            return;
        }

        if (ImGui::BeginMenu("1. Events")) {
            item("Event BeginPlay", BpNodeKind::EventBeginPlay);
            item("Event Tick", BpNodeKind::EventTick);
            item("Event EndPlay", BpNodeKind::EventEndPlay);
            item("Event ActorBeginOverlap", BpNodeKind::EventActorBeginOverlap);
            item("Event ActorEndOverlap", BpNodeKind::EventActorEndOverlap);
            item("Event Hit", BpNodeKind::EventHit);
            item("Custom Event", BpNodeKind::CustomEvent);
            item("On Signal", BpNodeKind::OnSignal);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("2. Flow Control")) {
            item("Branch (B+Click)", BpNodeKind::Branch);
            item("Sequence (S+Click)", BpNodeKind::Sequence);
            item("Flip Flop", BpNodeKind::FlipFlop);
            item("Do Once (O+Click)", BpNodeKind::DoOnce);
            item("Do N (N+Click)", BpNodeKind::DoN);
            item("Gate (G+Click)", BpNodeKind::Gate);
            item("For Loop (F+Click)", BpNodeKind::ForLoop);
            item("For Each Loop", BpNodeKind::ForEachLoop);
            item("Switch on Int", BpNodeKind::SwitchOnInt);
            item("Select", BpNodeKind::Select);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("3. Time & Delays")) {
            item("Delay (D+Click)", BpNodeKind::Delay);
            item("Retriggerable Delay", BpNodeKind::RetriggerableDelay);
            item("Delay Until Next Tick", BpNodeKind::DelayUntilNextTick);
            ImGui::Separator();
            item("Timeline", BpNodeKind::Timeline);
            item("Set Timer by Event", BpNodeKind::SetTimerByEvent);
            item("Clear Timer by Handle", BpNodeKind::ClearTimerByHandle);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("4. Variables & Structs")) {
            item("Get Variable", BpNodeKind::GetVariable);
            item("Set Variable", BpNodeKind::SetVariable);
            item("Is Valid", BpNodeKind::IsValid);
            item("Make Vector (Vec3)", BpNodeKind::MakeVec3);
            item("Break Vector (Vec3)", BpNodeKind::BreakVec3);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("5. Collections (Array/Set/Map)")) {
            if (ImGui::BeginMenu("Array")) {
                item("Make Array", BpNodeKind::MakeArray);
                item("Array Get", BpNodeKind::ArrayGet);
                item("Array Add", BpNodeKind::ArrayAdd);
                item("Array Remove Index", BpNodeKind::ArrayRemoveIndex);
                item("Array Length", BpNodeKind::ArrayLength);
                item("Array Clear", BpNodeKind::ArrayClear);
                item("Array Contains", BpNodeKind::ArrayContains);
                item("Array Find", BpNodeKind::ArrayFind);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Set")) {
                item("Make Set", BpNodeKind::MakeSet);
                item("Set Add", BpNodeKind::SetAdd);
                item("Set Remove", BpNodeKind::SetRemove);
                item("Set Contains", BpNodeKind::SetContains);
                item("Set Length", BpNodeKind::SetLength);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Map")) {
                item("Make Map", BpNodeKind::MakeMap);
                item("Map Add", BpNodeKind::MapAdd);
                item("Map Find", BpNodeKind::MapFind);
                item("Map Remove", BpNodeKind::MapRemove);
                item("Map Length", BpNodeKind::MapLength);
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("6. Math & Logic")) {
            item("Add (+)", BpNodeKind::MathAdd);
            item("Subtract (-)", BpNodeKind::MathSubtract);
            item("Multiply (*)", BpNodeKind::MathMultiply);
            item("Divide (/)", BpNodeKind::MathDivide);
            item("Clamp", BpNodeKind::MathClamp);
            item("Lerp", BpNodeKind::MathLerp);
            item("Map Range Clamped", BpNodeKind::MapRangeClamped);
            item("Random Float", BpNodeKind::RandomFloatInRange);
            item("Random Int", BpNodeKind::RandomIntInRange);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("7. Strings & Debug")) {
            item("Append (String)", BpNodeKind::StringAppend);
            item("Format Text", BpNodeKind::FormatText);
            item("Print String", BpNodeKind::PrintString);
            ImGui::Separator();
            item("Comment / Group (C+Click)", BpNodeKind::Comment);
            item("Reroute Node", BpNodeKind::Reroute);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("8. Gameplay ECS (Actor/Mat/Audio)")) {
            if (ImGui::BeginMenu("Transform")) {
                item("Get Actor Location", BpNodeKind::GetActorLocation);
                item("Set Actor Location", BpNodeKind::SetActorLocation);
                item("Add World Offset", BpNodeKind::AddActorWorldOffset);
                item("Get Actor Rotation", BpNodeKind::GetActorRotation);
                item("Set Actor Rotation", BpNodeKind::SetActorRotation);
                item("Add Local Rotation", BpNodeKind::AddActorLocalRotation);
                item("Get Actor Scale", BpNodeKind::GetActorScale);
                item("Set Actor Scale", BpNodeKind::SetActorScale);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Material & Audio")) {
                item("Set Material Color", BpNodeKind::SetMaterialColor);
                item("Set Material Scalar", BpNodeKind::SetMaterialScalar);
                item("Play Sound", BpNodeKind::PlaySound);
                item("Stop Sound", BpNodeKind::StopSound);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Actor Lifecycle")) {
                item("Spawn Prefab", BpNodeKind::SpawnPrefab);
                item("Destroy Actor", BpNodeKind::DestroyActor);
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("9. Strata Flow (Refs & Signals)")) {
            item("Get Self", BpNodeKind::GetSelf);
            item("Scene Target Ref (By Name)", BpNodeKind::FindEntityByName);
            item("Find Entity by Tag", BpNodeKind::FindEntityByTag);
            ImGui::Separator();
            item("On Signal", BpNodeKind::OnSignal);
            item("Emit Signal", BpNodeKind::EmitSignal);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("10. Physics (Jolt)")) {
            item("Add Impulse", BpNodeKind::AddImpulse);
            item("Add Force", BpNodeKind::AddForce);
            item("Set Simulate Physics", BpNodeKind::SetSimulatePhysics);
            ImGui::Separator();
            item("Line Trace (Raycast)", BpNodeKind::LineTrace);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("11. Functions (Local)")) {
            item("Function Entry", BpNodeKind::FunctionEntry);
            item("Function Return", BpNodeKind::FunctionReturn);
            item("Call Function", BpNodeKind::CallFunction);
            ImGui::EndMenu();
        }
    }

    void DrawToolbar(f32 dt) {
        if (ImGui::Button("+ Add")) { nodeSearchBuf_[0] = '\0'; ImGui::OpenPopup("NcAddNodePopup"); }
        if (ImGui::BeginPopup("NcAddNodePopup")) { DrawAddNodeMenuContents(ImVec2(140.0f, 100.0f)); ImGui::EndPopup(); }

        ImGui::SameLine();
        ImGui::BeginDisabled(undoStack_.empty());
        if (ImGui::Button("Undo")) PerformUndo();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(redoStack_.empty());
        if (ImGui::Button("Redo")) PerformRedo();
        ImGui::EndDisabled();

        ImGui::SameLine();
        if (ImGui::Button("BeginPlay")) vm_.TriggerEvent(graph_, BpNodeKind::EventBeginPlay, dt);
        ImGui::SameLine();
        if (ImGui::Button("Tick")) {
            vm_.TickLatentActions(graph_, dt);
            vm_.TriggerEvent(graph_, BpNodeKind::EventTick, dt);
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset"))  vm_.Reset();

        ImGui::SameLine();
        if (ImGui::Button("Load")) {
            std::string p = OpenNodeCodeDialog(editingMissionGraph_);
            if (!p.empty()) {
                PushUndo();
                if (LogicGraph::LoadLogicGraphFromFile(p, graph_)) {
                    currentFilePath_ = p;
                    if (editingMissionGraph_) EditorDetail::CurrentMissionGraphPath() = p;
                    vm_.Reset();
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Save")) {
            std::string p = currentFilePath_.empty() ? SaveNodeCodeDialog(editingMissionGraph_) : currentFilePath_;
            if (!p.empty()) {
                LogicGraph::SaveLogicGraphToFile(graph_, p);
                currentFilePath_ = p;
                if (editingMissionGraph_) EditorDetail::CurrentMissionGraphPath() = p;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Presets")) ImGui::OpenPopup("NcPresetsPopup");
        if (ImGui::BeginPopup("NcPresetsPopup")) {
            if (ImGui::MenuItem("BeginPlay + Print Screen"))           BuildDefaultPreset();
            if (ImGui::MenuItem("Spin & Color Self Actor (BP5)"))      BuildSpinActorPreset();
            if (ImGui::MenuItem("Mission Graph -> Target Cube"))       BuildMissionTargetPreset();
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%.0f%%", zoom_ * 100.0f);
    }

    void DrawFunctionsPanel() {
        ImGui::TextColored(ImVec4(0.76f, 0.52f, 1.0f, 1.0f), "Functions");
        ImGui::SetNextItemWidth(115.0f);
        ImGui::InputTextWithHint("##NewFnName", "FuncName...", newFuncNameBuf_, sizeof(newFuncNameBuf_));
        ImGui::SameLine();
        if (ImGui::SmallButton("+ Fn") && newFuncNameBuf_[0] != '\0') {
            PushUndo();
            std::string fnName(newFuncNameBuf_);
            ImVec2 basePos(60.0f, 260.0f + static_cast<f32>(graph_.nodes.size()) * 14.0f);
            u32 entryId = LogicGraph::CreateNode(graph_, BpNodeKind::FunctionEntry, basePos, "Fn: " + fnName);
            u32 retId   = LogicGraph::CreateNode(graph_, BpNodeKind::FunctionReturn, ImVec2(basePos.x + 290.0f, basePos.y), "Return: " + fnName);
            if (auto* en = graph_.FindNode(entryId)) en->strVal = fnName;
            if (auto* rn = graph_.FindNode(retId))   rn->strVal = fnName;
            LogicGraph::ConnectNodes(graph_, entryId, 0, retId, 0);
            SelectSingleNode(entryId);
            newFuncNameBuf_[0] = '\0';
        }

        int fnIdx = 0;
        for (const auto& node : graph_.nodes) {
            if (node.kind != BpNodeKind::FunctionEntry) continue;
            ImGui::PushID(static_cast<int>(9500 + fnIdx++));
            ImGui::Text("%s", node.strVal.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Call")) {
                PushUndo();
                u32 id = LogicGraph::CreateNode(graph_, BpNodeKind::CallFunction, ImVec2(140.0f, 140.0f), "Call: " + node.strVal);
                if (auto* cn = graph_.FindNode(id)) cn->strVal = node.strVal;
                SelectSingleNode(id);
            }
            ImGui::PopID();
        }
    }

    void DrawVariablesPanel() {
        ImGui::TextColored(ImVec4(0.35f, 0.90f, 0.72f, 1.0f), "Variables");
        ImGui::SetNextItemWidth(115.0f);
        ImGui::InputTextWithHint("##NewVarName", "Nombre...", newVarNameBuf_, sizeof(newVarNameBuf_));
        ImGui::SameLine();
        if (ImGui::SmallButton("+ Var") && newVarNameBuf_[0] != '\0') {
            PushUndo();
            LogicGraph::BpVariable v{};
            v.name = newVarNameBuf_;
            v.type = BpPinType::Float;
            graph_.variables.push_back(std::move(v));
            newVarNameBuf_[0] = '\0';
        }
        for (size_t i = 0; i < graph_.variables.size(); ++i) {
            auto& v = graph_.variables[i];
            ImGui::PushID(static_cast<int>(9000 + i));
            ImGui::Text("%s", v.name.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Get")) {
                PushUndo();
                u32 id = LogicGraph::CreateNode(graph_, BpNodeKind::GetVariable, ImVec2(120.0f, 120.0f), "Get " + v.name);
                if (auto* n = graph_.FindNode(id)) n->varName = v.name;
                SelectSingleNode(id);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Set")) {
                PushUndo();
                u32 id = LogicGraph::CreateNode(graph_, BpNodeKind::SetVariable, ImVec2(140.0f, 140.0f), "Set " + v.name);
                if (auto* n = graph_.FindNode(id)) n->varName = v.name;
                SelectSingleNode(id);
            }
            ImGui::SetNextItemWidth(120.0f);
            StrataUI::DragFloat("##DefVal", &v.defaultValue.f, 0.1f, -10000.0f, 10000.0f, "Val %.2f");
            ImGui::PopID();
        }
    }

    void DrawPropertiesPanel() {
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "NodeCode Properties");
        ImGui::Separator();

        if (selectedNodes_.size() > 1) {
            ImGui::Text("Seleccionados: %zu", selectedNodes_.size());
            if (ImGui::SmallButton("Group (Ctrl+G)")) { std::strncpy(groupNameBuf_, "Logic Group", sizeof(groupNameBuf_) - 1); openGroupPopup_ = true; }
            ImGui::SameLine();
            if (ImGui::SmallButton("Delete")) DeleteSelectedNodes();
            ImGui::Separator();
        }

        BpNode* n = graph_.FindNode(primarySelectedNode_);
        if (!n) { ImGui::TextDisabled("Selecciona un nodo para editar."); return; }

        ImGui::TextDisabled("ID: #%u | %s", n->id, LogicGraph::GetDefaultTitle(n->kind));
        char titleBuf[128] = {}; std::strncpy(titleBuf, n->title.c_str(), sizeof(titleBuf) - 1);
        if (ImGui::InputText("Name", titleBuf, sizeof(titleBuf))) n->title = titleBuf;

        if (n->kind == BpNodeKind::FunctionEntry || n->kind == BpNodeKind::FunctionReturn || n->kind == BpNodeKind::CallFunction) {
            char fnBuf[128] = {}; std::strncpy(fnBuf, n->strVal.c_str(), sizeof(fnBuf) - 1);
            if (ImGui::InputText("Function Name", fnBuf, sizeof(fnBuf))) {
                n->strVal = fnBuf;
                if (n->kind == BpNodeKind::FunctionEntry)       n->title = "Fn: " + n->strVal;
                else if (n->kind == BpNodeKind::FunctionReturn) n->title = "Return: " + n->strVal;
                else                                            n->title = "Call: " + n->strVal;
            }
            if (n->kind == BpNodeKind::CallFunction) {
                StrataUI::DragFloat("Default Arg 0", &n->floatVal,  0.1f, -10000.0f, 10000.0f, "%.2f");
                StrataUI::DragFloat("Default Arg 1", &n->floatValB, 0.1f, -10000.0f, 10000.0f, "%.2f");
            } else if (n->kind == BpNodeKind::FunctionReturn) {
                StrataUI::DragFloat("Default Return", &n->floatVal, 0.1f, -10000.0f, 10000.0f, "%.2f");
            }
        } else if (n->kind == BpNodeKind::FindEntityByName) {
            if (auto* reg = EditorContext::GetRegistry()) {
                const char* preview = n->strVal.empty() ? "<Select Entity>" : n->strVal.c_str();
                if (ImGui::BeginCombo("Scene Object", preview)) {
                    for (auto [e, tag] : reg->view<TagComponent>().each()) {
                        bool isSel = (n->strVal == tag.name);
                        if (ImGui::Selectable(tag.name.c_str(), isSel)) {
                            n->strVal = tag.name;
                            n->title = "Target: " + tag.name;
                        }
                        if (isSel) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
            }
            char buf[128] = {}; std::strncpy(buf, n->strVal.c_str(), sizeof(buf) - 1);
            if (ImGui::InputText("Object Name", buf, sizeof(buf))) {
                n->strVal = buf;
                n->title = n->strVal.empty() ? "Scene Target Ref" : ("Target: " + n->strVal);
            }
        } else if (n->kind == BpNodeKind::AddImpulse || n->kind == BpNodeKind::AddForce) {
            ImGui::DragFloat3(n->kind == BpNodeKind::AddImpulse ? "Impulse" : "Force", &n->vecVal.x, 0.25f);
        } else if (n->kind == BpNodeKind::SetSimulatePhysics) {
            ImGui::Checkbox("Simulate Physics", &n->boolVal);
        } else if (n->kind == BpNodeKind::LineTrace) {
            ImGui::DragFloat3("Direction", &n->vecVal.x, 0.05f);
            StrataUI::DragFloat("Max Distance", &n->floatVal, 0.5f, 0.1f, 5000.0f, "%.1f m");
            ImGui::Checkbox("Ignore Triggers", &n->flagA);
            ImGui::Checkbox("Ignore Self", &n->flagB);
        } else if (n->kind == BpNodeKind::FindEntityByTag) {
            char buf[128] = {}; std::strncpy(buf, n->strVal.c_str(), sizeof(buf) - 1);
            if (ImGui::InputText("Tag", buf, sizeof(buf))) n->strVal = buf;
        } else if (n->kind == BpNodeKind::OnSignal || n->kind == BpNodeKind::EmitSignal) {
            char buf[128] = {}; std::strncpy(buf, n->strVal.c_str(), sizeof(buf) - 1);
            if (ImGui::InputText("Signal Name", buf, sizeof(buf))) n->strVal = buf;
        } else if (n->kind == BpNodeKind::PrintString) {
            char buf[256] = {}; std::strncpy(buf, n->strVal.c_str(), sizeof(buf) - 1);
            if (ImGui::InputText("In String", buf, sizeof(buf))) n->strVal = buf;
            ImGui::ColorEdit3("Text Color", &n->colorVal.x);
            StrataUI::DragFloat("Duration (s)", &n->durationVal, 0.1f, 0.1f, 60.0f, "%.2f s");
        } else if (n->kind == BpNodeKind::SetActorLocation || n->kind == BpNodeKind::AddActorWorldOffset ||
                   n->kind == BpNodeKind::SetActorRotation || n->kind == BpNodeKind::AddActorLocalRotation ||
                   n->kind == BpNodeKind::SetActorScale) {
            ImGui::DragFloat3("Vector", &n->vecVal.x, 0.1f);
            if (n->kind == BpNodeKind::AddActorWorldOffset || n->kind == BpNodeKind::AddActorLocalRotation) {
                ImGui::Checkbox("Scale by DeltaTime", &n->flagA);
            }
        } else if (n->kind == BpNodeKind::SetMaterialColor) {
            ImGui::ColorEdit3("Albedo", &n->colorVal.x);
        } else if (n->kind == BpNodeKind::SetMaterialScalar) {
            const char* params[] = { "Metallic", "Roughness", "Emissive Intensity" };
            ImGui::Combo("Parameter", &n->intA, params, 3);
            StrataUI::DragFloat("Value", &n->floatVal, 0.05f, 0.0f, 10.0f, "%.2f");
        } else if (n->kind == BpNodeKind::PlaySound) {
            StrataUI::DragFloat("Volume", &n->floatVal,  0.05f, 0.0f, 2.0f, "%.2f");
            StrataUI::DragFloat("Pitch",  &n->floatValB, 0.05f, 0.25f, 2.0f, "%.2f");
        } else if (n->kind == BpNodeKind::SpawnPrefab) {
            char buf[256] = {}; std::strncpy(buf, n->strVal.c_str(), sizeof(buf) - 1);
            if (ImGui::InputText("Prefab Path", buf, sizeof(buf))) n->strVal = buf;
            ImGui::DragFloat3("Spawn Loc", &n->vecVal.x, 0.1f);
        } else if (n->kind == BpNodeKind::MakeArray || n->kind == BpNodeKind::MakeSet || n->kind == BpNodeKind::ForEachLoop) {
            char buf[256] = {}; std::strncpy(buf, n->strVal.c_str(), sizeof(buf) - 1);
            if (ImGui::InputText("Items (CSV)", buf, sizeof(buf))) n->strVal = buf;
        } else if (n->kind == BpNodeKind::MakeMap) {
            char buf[256] = {}; std::strncpy(buf, n->strVal.c_str(), sizeof(buf) - 1);
            if (ImGui::InputText("Entries (k:v,...)", buf, sizeof(buf))) n->strVal = buf;
        } else if (n->kind == BpNodeKind::ArrayGet || n->kind == BpNodeKind::ArrayRemoveIndex) {
            ImGui::DragInt("Index", &n->intA, 0.25f, 0, 1024);
        } else if (n->kind == BpNodeKind::ArrayAdd || n->kind == BpNodeKind::ArrayContains || n->kind == BpNodeKind::ArrayFind ||
                   n->kind == BpNodeKind::SetAdd || n->kind == BpNodeKind::SetRemove || n->kind == BpNodeKind::SetContains) {
            char buf[256] = {}; std::strncpy(buf, n->strValB.c_str(), sizeof(buf) - 1);
            if (ImGui::InputText("Item", buf, sizeof(buf))) n->strValB = buf;
        } else if (n->kind == BpNodeKind::MapAdd || n->kind == BpNodeKind::MapFind || n->kind == BpNodeKind::MapRemove) {
            char bKey[128] = {}; std::strncpy(bKey, n->strVal.c_str(), sizeof(bKey) - 1);
            if (ImGui::InputText("Key", bKey, sizeof(bKey))) n->strVal = bKey;
            if (n->kind == BpNodeKind::MapAdd) {
                char bVal[128] = {}; std::strncpy(bVal, n->strValB.c_str(), sizeof(bVal) - 1);
                if (ImGui::InputText("Value", bVal, sizeof(bVal))) n->strValB = bVal;
            }
        } else if (n->kind == BpNodeKind::Delay || n->kind == BpNodeKind::RetriggerableDelay || n->kind == BpNodeKind::Timeline) {
            StrataUI::DragFloat("Duration (s)", &n->floatVal, 0.05f, 0.05f, 120.0f, "%.2f s");
        } else if (n->kind == BpNodeKind::SetTimerByEvent) {
            char buf[128] = {}; std::strncpy(buf, n->strVal.c_str(), sizeof(buf) - 1);
            if (ImGui::InputText("Event Name", buf, sizeof(buf))) n->strVal = buf;
            StrataUI::DragFloat("Interval (s)", &n->floatVal, 0.05f, 0.05f, 120.0f, "%.2f s");
            ImGui::Checkbox("Looping", &n->flagA);
        } else if (n->kind == BpNodeKind::StringAppend || n->kind == BpNodeKind::FormatText) {
            char b1[256] = {}; std::strncpy(b1, n->strVal.c_str(), sizeof(b1) - 1);
            char b2[256] = {}; std::strncpy(b2, n->strValB.c_str(), sizeof(b2) - 1);
            if (ImGui::InputText(n->kind == BpNodeKind::FormatText ? "Template ({0})" : "String A", b1, sizeof(b1))) n->strVal = b1;
            if (ImGui::InputText(n->kind == BpNodeKind::FormatText ? "Arg 0" : "String B", b2, sizeof(b2))) n->strValB = b2;
        } else if (n->kind == BpNodeKind::GetVariable || n->kind == BpNodeKind::SetVariable) {
            char vbuf[128] = {}; std::strncpy(vbuf, n->varName.c_str(), sizeof(vbuf) - 1);
            if (ImGui::InputText("Variable", vbuf, sizeof(vbuf))) {
                n->varName = vbuf;
                n->title = (n->kind == BpNodeKind::GetVariable ? "Get " : "Set ") + n->varName;
            }
            if (n->kind == BpNodeKind::SetVariable) StrataUI::DragFloat("Default Val", &n->floatVal, 0.1f, -10000.0f, 10000.0f, "%.2f");
        } else if (n->kind == BpNodeKind::MathAdd || n->kind == BpNodeKind::MathSubtract ||
                   n->kind == BpNodeKind::MathMultiply || n->kind == BpNodeKind::MathDivide ||
                   n->kind == BpNodeKind::MathLerp || n->kind == BpNodeKind::RandomFloatInRange) {
            StrataUI::DragFloat("A / Min", &n->floatVal,  0.1f, -10000.0f, 10000.0f, "%.2f");
            StrataUI::DragFloat("B / Max", &n->floatValB, 0.1f, -10000.0f, 10000.0f, "%.2f");
        } else if (n->kind == BpNodeKind::Branch || n->kind == BpNodeKind::WhileLoop || n->kind == BpNodeKind::Select) {
            ImGui::Checkbox("Condition", &n->boolVal);
        } else if (n->kind == BpNodeKind::CustomEvent) {
            char buf[128] = {}; std::strncpy(buf, n->strVal.c_str(), sizeof(buf) - 1);
            if (ImGui::InputText("Event Name", buf, sizeof(buf))) n->strVal = buf;
        }
    }

    void DrawGroupPopup() {
        if (openGroupPopup_) { ImGui::OpenPopup("Create NodeCode Group"); openGroupPopup_ = false; }
        if (ImGui::BeginPopupModal("Create NodeCode Group", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            bool enterPressed = ImGui::InputText("Nombre del Grupo", groupNameBuf_, sizeof(groupNameBuf_), ImGuiInputTextFlags_EnterReturnsTrue);
            if (ImGui::Button("Crear Grupo", ImVec2(110, 0)) || enterPressed) { CreateGroupFromSelection(groupNameBuf_); ImGui::CloseCurrentPopup(); }
            ImGui::SameLine();
            if (ImGui::Button("Cancelar", ImVec2(100, 0))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    void DrawMinimap(ImDrawList* dl, ImVec2 origin, ImVec2 avail) const {
        if (graph_.nodes.empty() || avail.x < 260.0f || avail.y < 180.0f) return;
        const ImVec2 mmSize(150.0f, 100.0f);
        const ImVec2 mmMin(origin.x + avail.x - mmSize.x - 10.0f, origin.y + avail.y - mmSize.y - 10.0f);
        const ImVec2 mmMax(mmMin.x + mmSize.x, mmMin.y + mmSize.y);
        dl->AddRectFilled(mmMin, mmMax, IM_COL32(16, 18, 24, 200), 4.0f);
        dl->AddRect(mmMin, mmMax, IM_COL32(95, 105, 125, 190), 4.0f);

        ImVec2 bMin(1e9f, 1e9f), bMax(-1e9f, -1e9f);
        for (const auto& n : graph_.nodes) {
            bMin.x = std::min(bMin.x, n.pos.x); bMin.y = std::min(bMin.y, n.pos.y);
            bMax.x = std::max(bMax.x, n.pos.x + n.size.x); bMax.y = std::max(bMax.y, n.pos.y + n.size.y);
        }
        const f32 pad = 120.0f;
        bMin.x -= pad; bMin.y -= pad; bMax.x += pad; bMax.y += pad;
        const f32 sc = std::min((mmSize.x - 8.0f) / std::max(bMax.x - bMin.x, 1.0f), (mmSize.y - 8.0f) / std::max(bMax.y - bMin.y, 1.0f));
        auto toMM = [&](ImVec2 gp) { return ImVec2(mmMin.x + 4.0f + (gp.x - bMin.x) * sc, mmMin.y + 4.0f + (gp.y - bMin.y) * sc); };

        for (const auto& n : graph_.nodes) {
            dl->AddRectFilled(toMM(n.pos), toMM(ImVec2(n.pos.x + n.size.x, n.pos.y + n.size.y)),
                (n.kind == BpNodeKind::Comment) ? IM_COL32(90, 100, 120, 90) : LogicGraph::HeaderColor(n.kind), 2.0f);
        }
        ImVec2 viewA = toMM(ScreenToGraph(origin, origin));
        ImVec2 viewB = toMM(ScreenToGraph(origin, ImVec2(origin.x + avail.x, origin.y + avail.y)));
        viewA.x = std::clamp(viewA.x, mmMin.x, mmMax.x); viewA.y = std::clamp(viewA.y, mmMin.y, mmMax.y);
        viewB.x = std::clamp(viewB.x, mmMin.x, mmMax.x); viewB.y = std::clamp(viewB.y, mmMin.y, mmMax.y);
        dl->AddRect(viewA, viewB, IM_COL32(120, 210, 255, 210), 1.0f);
    }

    void CopySelectedNodes() {
        clipboardNodes_.clear();
        clipboardLinks_.clear();
        pasteCount_ = 0;
        if (selectedNodes_.empty()) return;
        std::unordered_set<u32> copiedIds;
        for (const auto& n : graph_.nodes) {
            if (selectedNodes_.count(n.id)) {
                clipboardNodes_.push_back(n);
                copiedIds.insert(n.id);
            }
        }
        for (const auto& l : graph_.links) {
            if (copiedIds.count(l.fromNode) && copiedIds.count(l.toNode)) {
                clipboardLinks_.push_back(l);
            }
        }
    }

    void PasteClipboard() {
        if (clipboardNodes_.empty()) return;
        PushUndo();
        pasteCount_++;
        const f32 offset = 36.0f * static_cast<f32>(pasteCount_);
        std::unordered_map<u32, u32> idMap;
        selectedNodes_.clear();
        primarySelectedNode_ = 0;
        for (const auto& src : clipboardNodes_) {
            BpNode copy = src;
            copy.id = graph_.nextNodeId++;
            copy.pos.x += offset;
            copy.pos.y += offset;
            idMap[src.id] = copy.id;
            selectedNodes_.insert(copy.id);
            primarySelectedNode_ = copy.id;
            graph_.nodes.push_back(std::move(copy));
        }
        for (const auto& srcLink : clipboardLinks_) {
            auto itF = idMap.find(srcLink.fromNode);
            auto itT = idMap.find(srcLink.toNode);
            if (itF != idMap.end() && itT != idMap.end()) {
                LogicGraph::ConnectNodes(graph_, itF->second, srcLink.fromPin, itT->second, srcLink.toPin);
            }
        }
    }

    void DuplicateSelectedNodes() {
        CopySelectedNodes();
        PasteClipboard();
    }

    void HandleShortcuts(ImVec2 origin) {
        if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) || ImGui::GetIO().WantTextInput) return;
        const bool ctrl = ImGui::GetIO().KeyCtrl;
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) { PerformUndo(); return; }
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) { PerformRedo(); return; }
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) { CopySelectedNodes(); return; }
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) { PasteClipboard(); return; }
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) { DuplicateSelectedNodes(); return; }
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) { DeleteSelectedNodes(); return; }
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_G, false) && !selectedNodes_.empty()) {
            std::strncpy(groupNameBuf_, "Logic Group", sizeof(groupNameBuf_) - 1);
            openGroupPopup_ = true;
            return;
        }
        if (ctrl || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;
        ImVec2 spawnPos = ScreenToGraph(origin, ImGui::GetMousePos());
        auto tryKey = [&](ImGuiKey key, BpNodeKind k) -> bool {
            if (ImGui::IsKeyDown(key)) { PushUndo(); u32 id = LogicGraph::CreateNode(graph_, k, spawnPos); SelectSingleNode(id); return true; }
            return false;
        };
        if (tryKey(ImGuiKey_B, BpNodeKind::Branch)) return;
        if (tryKey(ImGuiKey_S, BpNodeKind::Sequence)) return;
        if (tryKey(ImGuiKey_D, BpNodeKind::Delay)) return;
        if (tryKey(ImGuiKey_O, BpNodeKind::DoOnce)) return;
        if (tryKey(ImGuiKey_N, BpNodeKind::DoN)) return;
        if (tryKey(ImGuiKey_G, BpNodeKind::Gate)) return;
        if (tryKey(ImGuiKey_F, BpNodeKind::ForLoop)) return;
        if (tryKey(ImGuiKey_C, BpNodeKind::Comment)) return;
    }

    void DrawCanvas() {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 avail  = ImGui::GetContentRegionAvail();
        lastCanvasOrigin_ = origin;

        dl->AddRectFilled(origin, ImVec2(origin.x + avail.x, origin.y + avail.y), IM_COL32(22, 24, 30, 255));
        const f32 gridStep = 32.0f * zoom_;
        for (f32 x = std::fmod(pan_.x, gridStep); x < avail.x; x += gridStep) dl->AddLine(ImVec2(origin.x + x, origin.y), ImVec2(origin.x + x, origin.y + avail.y), IM_COL32(38, 42, 50, 180));
        for (f32 y = std::fmod(pan_.y, gridStep); y < avail.y; y += gridStep) dl->AddLine(ImVec2(origin.x, origin.y + y), ImVec2(origin.x + avail.x, origin.y + y), IM_COL32(38, 42, 50, 180));

        if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0.0f) {
            const ImVec2 m = ImGui::GetMousePos();
            const ImVec2 before = ScreenToGraph(origin, m);
            zoom_ = std::clamp(zoom_ + ImGui::GetIO().MouseWheel * 0.1f, 0.4f, 2.0f);
            pan_.x = (m.x - origin.x) - before.x * zoom_;
            pan_.y = (m.y - origin.y) - before.y * zoom_;
        }
        if (ImGui::IsWindowHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
            ImVec2 d = ImGui::GetIO().MouseDelta; pan_.x += d.x; pan_.y += d.y;
        }

        HandleShortcuts(origin);

        if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            pendingAutoConnect_ = false;
            contextSpawnPos_ = ScreenToGraph(origin, ImGui::GetMousePos());
            nodeSearchBuf_[0] = '\0';
            ImGui::OpenPopup("NcCanvasContextMenu");
        }
        if (ImGui::BeginPopup("NcCanvasContextMenu")) { DrawAddNodeMenuContents(contextSpawnPos_); ImGui::EndPopup(); }
        else if (!draggingLink_) { pendingAutoConnect_ = false; }

        if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyAlt) {
            boxSelecting_ = true; boxStart_ = ImGui::GetMousePos();
            if (!ImGui::GetIO().KeyCtrl) { selectedNodes_.clear(); primarySelectedNode_ = 0; }
        }

        for (auto& n : graph_.nodes) {
            if (n.kind != BpNodeKind::Comment) continue;
            ImGui::PushID(static_cast<int>(n.id));
            const ImVec2 nMin = GraphToScreen(origin, n.pos);
            const ImVec2 nMax = GraphToScreen(origin, ImVec2(n.pos.x + n.size.x, n.pos.y + n.size.y));
            const bool isSel = selectedNodes_.count(n.id) != 0;
            dl->AddRectFilled(nMin, nMax, IM_COL32(55, 62, 74, 85), 6.0f);
            dl->AddRectFilled(nMin, ImVec2(nMax.x, nMin.y + 24.0f * zoom_), LogicGraph::HeaderColor(n.kind), 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(nMin, nMax, isSel ? IM_COL32(120, 200, 255, 255) : IM_COL32(120, 130, 150, 160), 6.0f, 0, isSel ? 2.0f : 1.5f);
            dl->AddText(ImVec2(nMin.x + 8.0f, nMin.y + 4.0f), IM_COL32(240, 240, 245, 255), n.title.c_str());

            ImGui::SetCursorScreenPos(nMin);
            ImGui::InvisibleButton("##CommentDrag", ImVec2(std::max(10.0f, (nMax.x - nMin.x) - 22.0f), 24.0f * zoom_));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) { if (ImGui::GetIO().KeyCtrl) ToggleNodeSelection(n.id); else SelectSingleNode(n.id); }
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                ImVec2 d = ImGui::GetIO().MouseDelta; d.x /= zoom_; d.y /= zoom_;
                const ImVec2 oldMin = n.pos, oldMax(n.pos.x + n.size.x, n.pos.y + n.size.y);
                n.pos.x += d.x; n.pos.y += d.y;
                for (auto& child : graph_.nodes) {
                    if (child.id == n.id || child.kind == BpNodeKind::Comment) continue;
                    if (child.pos.x >= oldMin.x && child.pos.y >= oldMin.y && child.pos.x <= oldMax.x && child.pos.y <= oldMax.y) { child.pos.x += d.x; child.pos.y += d.y; }
                }
            }
            ImGui::PopID();
        }

        std::unordered_map<u64, ImVec2> inputPinPos, outputPinPos;
        auto pinKey = [](u32 nodeId, u32 pinIdx) -> u64 { return (static_cast<u64>(nodeId) << 32) | static_cast<u64>(pinIdx); };

        for (const auto& n : graph_.nodes) {
            if (n.kind == BpNodeKind::Comment) continue;
            const auto inPins  = LogicGraph::GetInputPins(n.kind);
            const auto outPins = LogicGraph::GetOutputPins(n.kind);
            for (u32 i = 0; i < inPins.size(); ++i)  inputPinPos[pinKey(n.id, i)]  = GraphToScreen(origin, ImVec2(n.pos.x, n.pos.y + 34.0f + static_cast<f32>(i) * 22.0f));
            for (u32 i = 0; i < outPins.size(); ++i) outputPinPos[pinKey(n.id, i)] = GraphToScreen(origin, ImVec2(n.pos.x + n.size.x, n.pos.y + 34.0f + static_cast<f32>(i) * 22.0f));
        }

        for (const auto& l : graph_.links) {
            auto itA = outputPinPos.find(pinKey(l.fromNode, l.fromPin));
            auto itB = inputPinPos.find(pinKey(l.toNode, l.toPin));
            if (itA == outputPinPos.end() || itB == inputPinPos.end()) continue;
            ImU32 col = IM_COL32(235, 235, 245, 230);
            f32 thickness = 2.6f * zoom_;
            if (const auto* src = graph_.FindNode(l.fromNode)) {
                const auto outs = LogicGraph::GetOutputPins(src->kind);
                if (l.fromPin < outs.size()) col = LogicGraph::PinColor(outs[l.fromPin].type);
            }
            const ImVec2 cp1(itA->second.x + 55.0f * zoom_, itA->second.y);
            const ImVec2 cp2(itB->second.x - 55.0f * zoom_, itB->second.y);
            if (vm_.IsLinkActive(l.id)) {
                // Blueprint-style outer execution glow + animated traveling pulse dot
                dl->AddBezierCubic(itA->second, cp1, cp2, itB->second, IM_COL32(255, 190, 45, 75), 9.5f * zoom_);
                col = IM_COL32(255, 225, 95, 255);
                thickness = 4.2f * zoom_;
                const f32 t = std::fmod(static_cast<f32>(ImGui::GetTime()) * 2.2f, 1.0f);
                const f32 u = 1.0f - t;
                const ImVec2 pulsePt(
                    u*u*u*itA->second.x + 3*u*u*t*cp1.x + 3*u*t*t*cp2.x + t*t*t*itB->second.x,
                    u*u*u*itA->second.y + 3*u*u*t*cp1.y + 3*u*t*t*cp2.y + t*t*t*itB->second.y);
                dl->AddCircleFilled(pulsePt, 5.5f * zoom_, IM_COL32(255, 250, 185, 255));
            }
            dl->AddBezierCubic(itA->second, cp1, cp2, itB->second, col, thickness);
        }
        if (draggingLink_) {
            auto itA = outputPinPos.find(pinKey(dragFromNode_, dragFromPin_));
            if (itA != outputPinPos.end()) {
                ImVec2 p2 = ImGui::GetMousePos();
                dl->AddBezierCubic(itA->second, ImVec2(itA->second.x + 55.0f * zoom_, itA->second.y),
                                   ImVec2(p2.x - 55.0f * zoom_, p2.y), p2, IM_COL32(130, 220, 255, 255), 2.5f);
            }
        }

        const bool altHeld = ImGui::GetIO().KeyAlt;
        for (auto& n : graph_.nodes) {
            if (n.kind == BpNodeKind::Comment) continue;
            ImGui::PushID(static_cast<int>(n.id));
            const ImVec2 nMin = GraphToScreen(origin, n.pos);
            const ImVec2 nMax = GraphToScreen(origin, ImVec2(n.pos.x + n.size.x, n.pos.y + n.size.y));
            const bool isSel = selectedNodes_.count(n.id) != 0;
            const bool isActive = vm_.IsNodeActive(n.id);

            ImU32 borderCol = isActive ? IM_COL32(255, 190, 45, 255) : (isSel ? IM_COL32(120, 200, 255, 255) : IM_COL32(85, 92, 108, 220));
            dl->AddRectFilled(nMin, nMax, IM_COL32(34, 38, 46, 245), 6.0f);
            dl->AddRectFilled(nMin, ImVec2(nMax.x, nMin.y + 24.0f * zoom_), LogicGraph::HeaderColor(n.kind), 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(nMin, nMax, borderCol, 6.0f, 0, (isActive || isSel) ? 2.4f : 1.5f);
            dl->AddText(ImVec2(nMin.x + 8.0f, nMin.y + 4.0f), IM_COL32(245, 245, 250, 255), n.title.c_str());

            ImGui::SetCursorScreenPos(nMin);
            ImGui::InvisibleButton("##HeaderDrag", ImVec2(std::max(10.0f, (nMax.x - nMin.x) - 22.0f), 24.0f * zoom_));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                if (altHeld) {
                    PushUndo();
                    graph_.links.erase(std::remove_if(graph_.links.begin(), graph_.links.end(),
                        [&](const BpLink& l) { return l.fromNode == n.id || l.toNode == n.id; }), graph_.links.end());
                } else if (ImGui::GetIO().KeyCtrl) ToggleNodeSelection(n.id);
                else if (!isSel) SelectSingleNode(n.id);
            }
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && !altHeld) {
                ImVec2 d = ImGui::GetIO().MouseDelta; d.x /= zoom_; d.y /= zoom_;
                for (u32 sid : selectedNodes_) { if (auto* sn = graph_.FindNode(sid)) { sn->pos.x += d.x; sn->pos.y += d.y; } }
            }

            auto drawPin = [&](ImVec2 p, BpPinType t) {
                ImU32 c = LogicGraph::PinColor(t);
                if (t == BpPinType::Exec) dl->AddTriangleFilled(ImVec2(p.x - 5*zoom_, p.y - 5.5f*zoom_), ImVec2(p.x - 5*zoom_, p.y + 5.5f*zoom_), ImVec2(p.x + 6*zoom_, p.y), c);
                else if (t == BpPinType::Array || t == BpPinType::Set || t == BpPinType::Map) {
                    const f32 r = 4.5f * zoom_;
                    dl->AddRectFilled(ImVec2(p.x - r, p.y - r), ImVec2(p.x + r, p.y + r), c, 1.5f);
                } else dl->AddCircleFilled(p, 5.5f * zoom_, c);
            };

            const auto inPins = LogicGraph::GetInputPins(n.kind);
            for (u32 i = 0; i < inPins.size(); ++i) {
                const ImVec2 p = inputPinPos[pinKey(n.id, i)];
                drawPin(p, inPins[i].type);
                if (zoom_ >= 0.65f) dl->AddText(ImVec2(p.x + 9.0f, p.y - 7.0f), IM_COL32(215, 220, 230, 255), inPins[i].name);
                ImGui::SetCursorScreenPos(ImVec2(p.x - 8.0f, p.y - 8.0f));
                ImGui::PushID(static_cast<int>(100 + i));
                ImGui::InvisibleButton("##InPin", ImVec2(16.0f, 16.0f));
                if ((altHeld && ImGui::IsItemClicked(ImGuiMouseButton_Left)) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    PushUndo();
                    graph_.links.erase(std::remove_if(graph_.links.begin(), graph_.links.end(),
                        [&](const BpLink& l) { return l.toNode == n.id && l.toPin == i; }), graph_.links.end());
                } else if (draggingLink_ && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                           ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                    PushUndo(); LogicGraph::ConnectNodes(graph_, dragFromNode_, dragFromPin_, n.id, i); draggingLink_ = false;
                }
                ImGui::PopID();
            }

            const auto outPins = LogicGraph::GetOutputPins(n.kind);
            for (u32 i = 0; i < outPins.size(); ++i) {
                const ImVec2 p = outputPinPos[pinKey(n.id, i)];
                drawPin(p, outPins[i].type);
                if (zoom_ >= 0.65f) {
                    ImVec2 ts = ImGui::CalcTextSize(outPins[i].name);
                    dl->AddText(ImVec2(p.x - ts.x - 9.0f, p.y - 7.0f), IM_COL32(215, 220, 230, 255), outPins[i].name);
                }
                ImGui::SetCursorScreenPos(ImVec2(p.x - 8.0f, p.y - 8.0f));
                ImGui::PushID(static_cast<int>(200 + i));
                ImGui::InvisibleButton("##OutPin", ImVec2(16.0f, 16.0f));
                if (altHeld && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    PushUndo();
                    graph_.links.erase(std::remove_if(graph_.links.begin(), graph_.links.end(),
                        [&](const BpLink& l) { return l.fromNode == n.id && l.fromPin == i; }), graph_.links.end());
                } else if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    draggingLink_ = true; dragFromNode_ = n.id; dragFromPin_ = i;
                }
                ImGui::PopID();
            }
            ImGui::PopID();
        }

        if (boxSelecting_) {
            ImVec2 cur = ImGui::GetMousePos();
            ImVec2 rMin(std::min(boxStart_.x, cur.x), std::min(boxStart_.y, cur.y));
            ImVec2 rMax(std::max(boxStart_.x, cur.x), std::max(boxStart_.y, cur.y));
            dl->AddRectFilled(rMin, rMax, IM_COL32(85, 165, 255, 45));
            dl->AddRect(rMin, rMax, IM_COL32(110, 190, 255, 210));
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                boxSelecting_ = false;
                for (const auto& n : graph_.nodes) {
                    ImVec2 a = GraphToScreen(origin, n.pos);
                    ImVec2 b = GraphToScreen(origin, ImVec2(n.pos.x + n.size.x, n.pos.y + n.size.y));
                    if (a.x <= rMax.x && b.x >= rMin.x && a.y <= rMax.y && b.y >= rMin.y) { selectedNodes_.insert(n.id); primarySelectedNode_ = n.id; }
                }
            }
        }

        if (draggingLink_ && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            // Blueprint-style Pin-Drop: releasing a dragged wire on empty canvas opens contextual search + auto-connect
            if (ImGui::IsWindowHovered()) {
                pendingAutoConnect_ = true;
                pendingFromNode_    = dragFromNode_;
                pendingFromPin_     = dragFromPin_;
                contextSpawnPos_    = ScreenToGraph(origin, ImGui::GetMousePos());
                nodeSearchBuf_[0]   = '\0';
                ImGui::OpenPopup("NcCanvasContextMenu");
            }
            draggingLink_ = false;
        }
        DrawMinimap(dl, origin, avail);
    }

    BpGraphData              graph_;
    std::string              currentFilePath_;
    bool                     editingMissionGraph_ = false;
    std::vector<BpGraphData> undoStack_;
    std::vector<BpGraphData> redoStack_;
    LogicGraph::NodeCodeVM    vm_;
    std::unordered_set<u32>  selectedNodes_;
    u32                      primarySelectedNode_ = 0;

    ImVec2 pan_              = ImVec2(30.0f, 30.0f);
    f32    zoom_             = 1.0f;
    ImVec2 lastCanvasOrigin_ = ImVec2(0.0f, 0.0f);
    ImVec2 contextSpawnPos_  = ImVec2(120.0f, 100.0f);
    bool   boxSelecting_     = false;
    ImVec2 boxStart_         = ImVec2(0.0f, 0.0f);
    bool   draggingLink_     = false;
    u32    dragFromNode_     = 0;
    u32    dragFromPin_      = 0;
    bool   pendingAutoConnect_ = false;
    u32    pendingFromNode_    = 0;
    u32    pendingFromPin_     = 0;

    bool   openGroupPopup_    = false;
    char   groupNameBuf_[96]  = "Logic Group";
    char   newFuncNameBuf_[64] = {};
    char   newVarNameBuf_[64] = {};
    char   nodeSearchBuf_[64] = {};
    bool   autoTickInPlay_    = true;
    bool   wasNodeCodeActive_ = false;
    std::vector<BpNode> clipboardNodes_;
    std::vector<BpLink> clipboardLinks_;
    u32                 pasteCount_ = 0;
};

// Logic Graph panel alias removed

} // namespace StrataEngine
