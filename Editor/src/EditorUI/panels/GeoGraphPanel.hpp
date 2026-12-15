#pragma once

#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Editor/EditorContext.hpp"
#include "Editor/EditorHistory.hpp"
#include "EditorUI/core/EditableWidgets.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "Procedural/GeoGraph.hpp"

#include <algorithm>
#include <filesystem>
#include <imgui.h>
#include <string>
#include <vector>

namespace StrataEngine {

class GeoGraphPanel {
public:
    GeoGraphPanel() {
        graph_ = Procedural::GeoGraphAsset::CreateDefaultStarterGraph();
    }

    void Render() noexcept {
        if (!ImGui::Begin("Geo Graph")) {
            ImGui::End();
            return;
        }
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            EditorHistoryRouter::Get().SetActivePanel(
                "Geo Graph",
                [this]() { Undo(); },
                [this]() { Redo(); },
                [this]() { return !undoStack_.empty(); },
                [this]() { return !redoStack_.empty(); });
        }

        if (ImGui::Button("+ Add Node")) {
            ImGui::OpenPopup("##AddGeoNodePopup");
        }
        if (ImGui::BeginPopup("##AddGeoNodePopup")) {
            for (int t = 0; t < static_cast<int>(Procedural::GeoNodeType::Count); ++t) {
                auto nt = static_cast<Procedural::GeoNodeType>(t);
                if (ImGui::MenuItem(Procedural::GeoNodeTypeName(nt))) {
                    PushUndo();
                    f32 ox = 40.0f + static_cast<f32>(graph_.nodes.size() % 4) * 200.0f;
                    f32 oy = 50.0f + static_cast<f32>(graph_.nodes.size() / 4) * 90.0f;
                    graph_.AddNode(nt, Procedural::GeoNodeTypeName(nt), ox, oy);
                    selectedNodeIdx_ = static_cast<int>(graph_.nodes.size()) - 1;
                    dirty_ = true;
                }
            }
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Evaluate & Apply to Scene")) {
            EvaluateAndSyncScene();
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Generated")) {
            ClearGeneratedEntities();
        }
        ImGui::SameLine();
        if (ImGui::Button("Save .sgeo.json")) {
            std::filesystem::path dir = Core::PathResolver::Resolve("Content/GeoGraphs");
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            std::string path = (dir / (graph_.name + ".sgeo.json")).string();
            if (graph_.SaveToFile(path)) {
                ConsolePanel::LogInfo("[GeoGraph] Saved: " + path);
            }
        }
        ImGui::SameLine();
        ImGui::Checkbox("Live Sync", &liveSync_);

        ImGui::TextDisabled("Geometry Stream: %zu verts | %zu points | %zu instances",
                            lastGeo_.vertices.size(), lastGeo_.points.size(), lastGeo_.instances.size());
        ImGui::Separator();

        f32 availW = ImGui::GetContentRegionAvail().x;
        f32 canvasW = std::max(280.0f, availW * 0.65f);

        // Left: Visual Node Canvas
        ImGui::BeginChild("##GeoGraphCanvas", ImVec2(canvasW, 340.0f), true, ImGuiWindowFlags_NoScrollbar);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 canvasPos = ImGui::GetCursorScreenPos();
        ImVec2 canvasSize = ImGui::GetContentRegionAvail();

        for (f32 x = 0.0f; x < canvasSize.x; x += 28.0f) {
            dl->AddLine(ImVec2(canvasPos.x + x, canvasPos.y), ImVec2(canvasPos.x + x, canvasPos.y + canvasSize.y), IM_COL32(55, 62, 74, 80));
        }
        for (f32 y = 0.0f; y < canvasSize.y; y += 28.0f) {
            dl->AddLine(ImVec2(canvasPos.x, canvasPos.y + y), ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + y), IM_COL32(55, 62, 74, 80));
        }

        // Geometry Stream wires (green = Geometry, purple = Field/Scatter)
        for (size_t i = 1; i < graph_.nodes.size(); ++i) {
            const auto& prev = graph_.nodes[i - 1];
            const auto& curr = graph_.nodes[i];
            ImVec2 p1(canvasPos.x + prev.posX + 185.0f, canvasPos.y + prev.posY + 34.0f);
            ImVec2 p2(canvasPos.x + curr.posX, canvasPos.y + curr.posY + 34.0f);
            dl->AddBezierCubic(p1, ImVec2(p1.x + 45.0f, p1.y), ImVec2(p2.x - 45.0f, p2.y), p2,
                               IM_COL32(70, 215, 165, 200), 2.4f);
        }

        for (size_t i = 0; i < graph_.nodes.size(); ++i) {
            auto& n = graph_.nodes[i];
            ImGui::PushID(static_cast<int>(n.id));
            ImVec2 nodeMin(canvasPos.x + n.posX, canvasPos.y + n.posY);
            ImVec2 nodeMax(nodeMin.x + 185.0f, nodeMin.y + 68.0f);

            ImU32 headerCol = IM_COL32(45, 135, 115, 240); // Mesh/Geometry (teal)
            if (n.type == Procedural::GeoNodeType::SetPositionNoise)
                headerCol = IM_COL32(130, 80, 175, 240);   // Field (purple)
            else if (n.type == Procedural::GeoNodeType::DistributePointsOnFaces ||
                     n.type == Procedural::GeoNodeType::InstanceOnPoints)
                headerCol = IM_COL32(185, 110, 45, 240);   // Scatter/Instance (amber)
            if (!n.enabled) headerCol = IM_COL32(75, 78, 84, 200);

            bool isSel = (selectedNodeIdx_ == static_cast<int>(i));
            dl->AddRectFilled(nodeMin, nodeMax, IM_COL32(26, 30, 38, 238), 6.0f);
            dl->AddRectFilled(nodeMin, ImVec2(nodeMax.x, nodeMin.y + 22.0f), headerCol, 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(nodeMin, nodeMax, isSel ? IM_COL32(255, 225, 75, 255) : IM_COL32(95, 105, 120, 200), 6.0f, 0, isSel ? 2.2f : 1.0f);

            dl->AddText(ImVec2(nodeMin.x + 8.0f, nodeMin.y + 4.0f), IM_COL32(248, 250, 255, 255), n.name.c_str());
            dl->AddText(ImVec2(nodeMin.x + 8.0f, nodeMin.y + 30.0f), IM_COL32(175, 195, 210, 255), Procedural::GeoNodeTypeName(n.type));

            ImGui::SetCursorScreenPos(nodeMin);
            ImGui::InvisibleButton("##geoNode", ImVec2(185.0f, 68.0f));
            if (ImGui::IsItemClicked()) selectedNodeIdx_ = static_cast<int>(i);
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                ImVec2 d = ImGui::GetIO().MouseDelta;
                n.posX = std::max(4.0f, n.posX + d.x);
                n.posY = std::max(4.0f, n.posY + d.y);
            }
            ImGui::PopID();
        }
        ImGui::EndChild();

        ImGui::SameLine();

        // Right: Node Inspector
        ImGui::BeginChild("##GeoNodeProps", ImVec2(0.0f, 340.0f), true);
        if (selectedNodeIdx_ >= 0 && selectedNodeIdx_ < static_cast<int>(graph_.nodes.size())) {
            auto& n = graph_.nodes[static_cast<size_t>(selectedNodeIdx_)];
            ImGui::TextColored(ImVec4(0.35f, 0.90f, 0.72f, 1.0f), "%s", Procedural::GeoNodeTypeName(n.type));
            if (ImGui::Checkbox("Enabled", &n.enabled)) dirty_ = true;

            if (n.type == Procedural::GeoNodeType::MeshGrid || n.type == Procedural::GeoNodeType::MeshCube) {
                if (StrataUI::SliderFloat("Size X", &n.sizeX, 1.0f, 64.0f)) dirty_ = true;
                if (StrataUI::SliderFloat("Size Z", &n.sizeZ, 1.0f, 64.0f)) dirty_ = true;
                if (n.type == Procedural::GeoNodeType::MeshGrid) {
                    if (StrataUI::SliderInt("Subdiv X", &n.subdivX, 2, 48)) dirty_ = true;
                    if (StrataUI::SliderInt("Subdiv Z", &n.subdivZ, 2, 48)) dirty_ = true;
                }
            } else if (n.type == Procedural::GeoNodeType::SetPositionNoise) {
                if (StrataUI::SliderFloat("Noise Scale", &n.noiseScale, 0.02f, 2.0f)) dirty_ = true;
                if (StrataUI::SliderFloat("Height Strength", &n.noiseStrength, 0.0f, 8.0f)) dirty_ = true;
                if (StrataUI::SliderInt("Seed", &n.noiseSeed, 1, 9999)) dirty_ = true;
            } else if (n.type == Procedural::GeoNodeType::TransformGeometry) {
                if (ImGui::DragFloat3("Translation", &n.translation.x, 0.1f)) dirty_ = true;
                if (ImGui::DragFloat3("Scale", &n.scale.x, 0.05f, 0.05f, 10.0f)) dirty_ = true;
            } else if (n.type == Procedural::GeoNodeType::DistributePointsOnFaces) {
                if (StrataUI::SliderInt("Point Count", &n.pointCount, 1, 128)) dirty_ = true;
                if (StrataUI::SliderInt("Scatter Seed", &n.noiseSeed, 1, 9999)) dirty_ = true;
            } else if (n.type == Procedural::GeoNodeType::InstanceOnPoints) {
                if (StrataUI::SliderFloat("Min Scale", &n.minScale, 0.1f, 3.0f)) dirty_ = true;
                if (StrataUI::SliderFloat("Max Scale", &n.maxScale, 0.1f, 5.0f)) dirty_ = true;
                if (ImGui::ColorEdit3("Instance Color", &n.instanceColor.x)) dirty_ = true;
            }

            ImGui::Separator();
            if (ImGui::Button("Delete Node")) {
                PushUndo();
                graph_.nodes.erase(graph_.nodes.begin() + selectedNodeIdx_);
                selectedNodeIdx_ = -1;
                dirty_ = true;
            }
        } else {
            ImGui::TextDisabled("Selecciona un nodo en el Geo Graph.");
        }
        ImGui::EndChild();

        if (liveSync_ && dirty_ && !spawnedEntities_.empty()) {
            EvaluateAndSyncScene();
        }

        ImGui::End();
    }

private:
    void ClearGeneratedEntities() {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;
        for (auto e : spawnedEntities_) {
            if (reg->valid(e)) reg->destroy(e);
        }
        spawnedEntities_.clear();
    }

    void EvaluateAndSyncScene() {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;

        lastGeo_ = graph_.Evaluate();
        dirty_ = false;

        ClearGeneratedEntities();

        for (size_t i = 0; i < lastGeo_.instances.size(); ++i) {
            const auto& inst = lastGeo_.instances[i];
            auto e = reg->create();
            reg->emplace<TagComponent>(e).name = "GeoInst_" + std::to_string(i);
            auto& tr = reg->emplace<TransformComponent>(e);
            tr.position = inst.position;
            tr.rotation = inst.rotation;
            tr.scale    = inst.scale;
            auto& mat = reg->emplace<MaterialComponent>(e);
            mat.albedo = inst.color;
            mat.roughness = 0.65f;
            spawnedEntities_.push_back(e);
        }

        ConsolePanel::LogInfo("[GeoGraph] Evaluated: " + std::to_string(lastGeo_.vertices.size()) +
                              " verts, " + std::to_string(lastGeo_.instances.size()) + " instances spawned.");
    }

    void PushUndo() {
        undoStack_.push_back(graph_);
        if (undoStack_.size() > 40) undoStack_.erase(undoStack_.begin());
        redoStack_.clear();
    }

    void Undo() {
        if (undoStack_.empty()) return;
        redoStack_.push_back(graph_);
        graph_ = std::move(undoStack_.back());
        undoStack_.pop_back();
        dirty_ = true;
        ConsolePanel::LogInfo("[GeoGraph] Undo.");
    }

    void Redo() {
        if (redoStack_.empty()) return;
        undoStack_.push_back(graph_);
        graph_ = std::move(redoStack_.back());
        redoStack_.pop_back();
        dirty_ = true;
        ConsolePanel::LogInfo("[GeoGraph] Redo.");
    }

    Procedural::GeoGraphAsset graph_;
    std::vector<Procedural::GeoGraphAsset> undoStack_;
    std::vector<Procedural::GeoGraphAsset> redoStack_;
    Procedural::GeoSet        lastGeo_;
    std::vector<entt::entity> spawnedEntities_;
    int                       selectedNodeIdx_ = 0;
    bool                      liveSync_        = true;
    bool                      dirty_           = false;
};

} // namespace StrataEngine
