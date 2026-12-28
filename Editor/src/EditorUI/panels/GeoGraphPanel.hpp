#pragma once

#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Editor/EditorContext.hpp"
#include "Editor/EditorHistory.hpp"
#include "EditorUI/core/EditableWidgets.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "Procedural/GeoGraph.hpp"

#include <algorithm>
#include <cstdio>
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
        if (!ImGui::Begin("Geo Graph (Geometry Nodes + PCG)")) {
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
            auto addItem = [&](Procedural::GeoNodeType nt) {
                if (ImGui::MenuItem(Procedural::GeoNodeTypeName(nt))) {
                    PushUndo();
                    f32 ox = 30.0f + static_cast<f32>(graph_.nodes.size() % 4) * 205.0f;
                    f32 oy = 40.0f + static_cast<f32>(graph_.nodes.size() / 4) * 90.0f;
                    graph_.AddNode(nt, Procedural::GeoNodeTypeName(nt), ox, oy);
                    selectedNodeIdx_ = static_cast<int>(graph_.nodes.size()) - 1;
                    dirty_ = true;
                }
            };
            if (ImGui::BeginMenu("Scene & PCG Samplers")) {
                addItem(Procedural::GeoNodeType::ObjectInfo);
                addItem(Procedural::GeoNodeType::TerrainSurfaceSampler);
                addItem(Procedural::GeoNodeType::SplineSampler);
                addItem(Procedural::GeoNodeType::DistributePointsOnFaces);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("PCG Filters & Transforms")) {
                addItem(Procedural::GeoNodeType::SelfPruning);
                addItem(Procedural::GeoNodeType::DensityNoiseFilter);
                addItem(Procedural::GeoNodeType::SlopeAltitudeFilter);
                addItem(Procedural::GeoNodeType::BoundsExclusion);
                addItem(Procedural::GeoNodeType::RandomizeTransform);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Primitives, Noise & CSG")) {
                addItem(Procedural::GeoNodeType::MeshGrid);
                addItem(Procedural::GeoNodeType::MeshCube);
                addItem(Procedural::GeoNodeType::MeshCylinder);
                addItem(Procedural::GeoNodeType::MeshSphere);
                addItem(Procedural::GeoNodeType::FillPolygon2D);
                addItem(Procedural::GeoNodeType::SetPositionNoise);
                addItem(Procedural::GeoNodeType::TransformGeometry);
                addItem(Procedural::GeoNodeType::MeshBooleanCSG);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Duplication & Instances")) {
                addItem(Procedural::GeoNodeType::ArrayDuplicate);
                addItem(Procedural::GeoNodeType::InstanceOnPoints);
                ImGui::EndMenu();
            }
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Evaluate & Realize to Scene")) {
            EvaluateAndSyncScene();
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Generated")) {
            ClearGeneratedEntities();
        }
        ImGui::SameLine();
        if (ImGui::Button("Save .sgeo.json")) {
            std::filesystem::path dir = Core::PathResolver::GetContentDir() / "GeoGraphs";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            std::string path = (dir / (graph_.name + ".sgeo.json")).string();
            if (graph_.SaveToFile(path)) {
                ConsolePanel::LogInfo("[GeoGraph] Saved: " + path);
            }
        }
        ImGui::SameLine();
        ImGui::Checkbox("Live Sync", &liveSync_);

        ImGui::TextDisabled("Stream: %zu verts | %zu points | %zu instances | Source: %s",
                            lastGeo_.vertices.size(), lastGeo_.points.size(), lastGeo_.instances.size(),
                            lastGeo_.activeSourceEntity.empty() ? "(Procedural)" : lastGeo_.activeSourceEntity.c_str());
        ImGui::Separator();

        f32 availW = ImGui::GetContentRegionAvail().x;
        f32 canvasW = std::max(280.0f, availW * 0.62f);

        // Left: Visual Node Canvas
        ImGui::BeginChild("##GeoGraphCanvas", ImVec2(canvasW, 360.0f), true, ImGuiWindowFlags_NoScrollbar);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 canvasPos = ImGui::GetCursorScreenPos();
        ImVec2 canvasSize = ImGui::GetContentRegionAvail();

        for (f32 x = 0.0f; x < canvasSize.x; x += 28.0f) {
            dl->AddLine(ImVec2(canvasPos.x + x, canvasPos.y), ImVec2(canvasPos.x + x, canvasPos.y + canvasSize.y), IM_COL32(55, 62, 74, 80));
        }
        for (f32 y = 0.0f; y < canvasSize.y; y += 28.0f) {
            dl->AddLine(ImVec2(canvasPos.x, canvasPos.y + y), ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + y), IM_COL32(55, 62, 74, 80));
        }

        for (size_t i = 1; i < graph_.nodes.size(); ++i) {
            const auto& prev = graph_.nodes[i - 1];
            const auto& curr = graph_.nodes[i];
            ImVec2 p1(canvasPos.x + prev.posX + 190.0f, canvasPos.y + prev.posY + 34.0f);
            ImVec2 p2(canvasPos.x + curr.posX, canvasPos.y + curr.posY + 34.0f);
            dl->AddBezierCubic(p1, ImVec2(p1.x + 45.0f, p1.y), ImVec2(p2.x - 45.0f, p2.y), p2,
                               IM_COL32(70, 215, 165, 210), 2.4f);
        }

        for (size_t i = 0; i < graph_.nodes.size(); ++i) {
            auto& n = graph_.nodes[i];
            ImGui::PushID(static_cast<int>(n.id));
            ImVec2 nodeMin(canvasPos.x + n.posX, canvasPos.y + n.posY);
            ImVec2 nodeMax(nodeMin.x + 190.0f, nodeMin.y + 68.0f);

            ImU32 headerCol = IM_COL32(45, 135, 115, 240); // Geometry (teal)
            if (n.type == Procedural::GeoNodeType::ObjectInfo ||
                n.type == Procedural::GeoNodeType::TerrainSurfaceSampler ||
                n.type == Procedural::GeoNodeType::SplineSampler)
                headerCol = IM_COL32(48, 120, 195, 240);   // Scene / Sampler (blue)
            else if (n.type == Procedural::GeoNodeType::SetPositionNoise ||
                     n.type == Procedural::GeoNodeType::DensityNoiseFilter ||
                     n.type == Procedural::GeoNodeType::SlopeAltitudeFilter ||
                     n.type == Procedural::GeoNodeType::SelfPruning ||
                     n.type == Procedural::GeoNodeType::BoundsExclusion ||
                     n.type == Procedural::GeoNodeType::RandomizeTransform)
                headerCol = IM_COL32(135, 80, 180, 240);   // PCG / Field (purple)
            else if (n.type == Procedural::GeoNodeType::InstanceOnPoints ||
                     n.type == Procedural::GeoNodeType::ArrayDuplicate ||
                     n.type == Procedural::GeoNodeType::DistributePointsOnFaces)
                headerCol = IM_COL32(190, 115, 42, 240);   // Scatter / Duplicate (amber)
            else if (n.type == Procedural::GeoNodeType::MeshBooleanCSG)
                headerCol = IM_COL32(185, 58, 72, 240);    // CSG Boolean (crimson)
            if (!n.enabled) headerCol = IM_COL32(75, 78, 84, 200);

            bool isSel = (selectedNodeIdx_ == static_cast<int>(i));
            dl->AddRectFilled(nodeMin, nodeMax, IM_COL32(26, 30, 38, 238), 6.0f);
            dl->AddRectFilled(nodeMin, ImVec2(nodeMax.x, nodeMin.y + 22.0f), headerCol, 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(nodeMin, nodeMax, isSel ? IM_COL32(255, 225, 75, 255) : IM_COL32(95, 105, 120, 200), 6.0f, 0, isSel ? 2.2f : 1.0f);

            dl->AddText(ImVec2(nodeMin.x + 8.0f, nodeMin.y + 4.0f), IM_COL32(248, 250, 255, 255), n.name.c_str());
            dl->AddText(ImVec2(nodeMin.x + 8.0f, nodeMin.y + 30.0f), IM_COL32(175, 195, 210, 255), Procedural::GeoNodeTypeName(n.type));
            if (!n.targetEntityName.empty()) {
                dl->AddText(ImVec2(nodeMin.x + 8.0f, nodeMin.y + 48.0f), IM_COL32(130, 225, 165, 255), ("Obj: " + n.targetEntityName).c_str());
            }

            ImGui::SetCursorScreenPos(nodeMin);
            ImGui::InvisibleButton("##geoNode", ImVec2(190.0f, 68.0f));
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
        ImGui::BeginChild("##GeoNodeProps", ImVec2(0.0f, 360.0f), true);
        if (selectedNodeIdx_ >= 0 && selectedNodeIdx_ < static_cast<int>(graph_.nodes.size())) {
            auto& n = graph_.nodes[static_cast<size_t>(selectedNodeIdx_)];
            auto* reg = EditorContext::GetRegistry();
            ImGui::TextColored(ImVec4(0.35f, 0.90f, 0.72f, 1.0f), "%s", Procedural::GeoNodeTypeName(n.type));
            if (ImGui::Checkbox("Enabled", &n.enabled)) dirty_ = true;

            auto drawEntityPicker = [&](const char* label, std::string& targetName) {
                if (ImGui::BeginCombo(label, targetName.empty() ? "(None / Primitive)" : targetName.c_str())) {
                    if (ImGui::Selectable("(None / Primitive)", targetName.empty())) { targetName.clear(); dirty_ = true; }
                    if (reg) {
                        for (auto [e, tag] : reg->view<TagComponent>().each()) {
                            if (tag.tag == "GeoGraphGenerated" || tag.tag == "AutoRigPin") continue;
                            if (ImGui::Selectable(tag.name.c_str(), targetName == tag.name)) {
                                targetName = tag.name;
                                dirty_ = true;
                            }
                        }
                    }
                    ImGui::EndCombo();
                }
                if (ImGui::Button("Pick Selected Viewport Object")) {
                    entt::entity sel = EditorContext::GetSelectedEntity();
                    if (reg && sel != entt::null && reg->valid(sel) && reg->all_of<TagComponent>(sel)) {
                        targetName = reg->get<TagComponent>(sel).name;
                        dirty_ = true;
                    }
                }
            };

            const char* noiseTypes[] = { "OpenSimplex2", "Perlin", "Cellular (Voronoi)", "Value" };

            switch (n.type) {
                case Procedural::GeoNodeType::ObjectInfo:
                    drawEntityPicker("Scene Object", n.targetEntityName);
                    break;
                case Procedural::GeoNodeType::MeshGrid:
                case Procedural::GeoNodeType::MeshCube:
                case Procedural::GeoNodeType::MeshCylinder:
                case Procedural::GeoNodeType::MeshSphere:
                case Procedural::GeoNodeType::FillPolygon2D:
                    if (StrataUI::SliderFloat("Size X / Radius", &n.sizeX, 0.5f, 64.0f)) dirty_ = true;
                    if (StrataUI::SliderFloat("Size Z / Height", &n.sizeZ, 0.5f, 64.0f)) dirty_ = true;
                    if (StrataUI::SliderInt("Subdiv / Sides", &n.subdivX, 3, 48)) dirty_ = true;
                    if (n.type == Procedural::GeoNodeType::MeshGrid || n.type == Procedural::GeoNodeType::MeshSphere) {
                        if (StrataUI::SliderInt("Subdiv Z / Rings", &n.subdivZ, 3, 48)) dirty_ = true;
                    }
                    break;
                case Procedural::GeoNodeType::TerrainSurfaceSampler:
                case Procedural::GeoNodeType::SplineSampler:
                    if (StrataUI::SliderFloat("Span X", &n.sizeX, 2.0f, 128.0f)) dirty_ = true;
                    if (StrataUI::SliderFloat("Span Z / Curve Amp", &n.sizeZ, 1.0f, 128.0f)) dirty_ = true;
                    if (StrataUI::SliderInt("Point Count", &n.pointCount, 2, 256)) dirty_ = true;
                    if (ImGui::DragFloat3("Origin Offset", &n.translation.x, 0.25f)) dirty_ = true;
                    if (StrataUI::SliderInt("Seed", &n.noiseSeed, 1, 9999)) dirty_ = true;
                    break;
                case Procedural::GeoNodeType::SetPositionNoise:
                    if (ImGui::Combo("FastNoise Type", &n.noiseType, noiseTypes, 4)) dirty_ = true;
                    if (StrataUI::SliderFloat("Frequency", &n.noiseScale, 0.01f, 2.0f)) dirty_ = true;
                    if (StrataUI::SliderFloat("Strength", &n.noiseStrength, 0.0f, 8.0f)) dirty_ = true;
                    if (StrataUI::SliderInt("Seed", &n.noiseSeed, 1, 9999)) dirty_ = true;
                    break;
                case Procedural::GeoNodeType::TransformGeometry:
                    if (ImGui::DragFloat3("Translation", &n.translation.x, 0.1f)) dirty_ = true;
                    if (ImGui::DragFloat3("Rotation (deg)", &n.rotationDeg.x, 1.0f)) dirty_ = true;
                    if (ImGui::DragFloat3("Scale", &n.scale.x, 0.05f, 0.05f, 10.0f)) dirty_ = true;
                    break;
                case Procedural::GeoNodeType::DistributePointsOnFaces:
                    if (StrataUI::SliderInt("Point Count", &n.pointCount, 1, 256)) dirty_ = true;
                    if (StrataUI::SliderInt("Scatter Seed", &n.noiseSeed, 1, 9999)) dirty_ = true;
                    break;
                case Procedural::GeoNodeType::SelfPruning:
                    if (StrataUI::SliderFloat("Prune Radius (m)", &n.pruneRadius, 0.2f, 12.0f)) dirty_ = true;
                    break;
                case Procedural::GeoNodeType::DensityNoiseFilter:
                    if (ImGui::Combo("FastNoise Type", &n.noiseType, noiseTypes, 4)) dirty_ = true;
                    if (StrataUI::SliderFloat("Frequency", &n.noiseScale, 0.01f, 2.0f)) dirty_ = true;
                    if (StrataUI::SliderFloat("Density Threshold", &n.densityThreshold, -1.0f, 1.0f)) dirty_ = true;
                    if (StrataUI::SliderInt("Seed", &n.noiseSeed, 1, 9999)) dirty_ = true;
                    break;
                case Procedural::GeoNodeType::SlopeAltitudeFilter:
                    if (StrataUI::SliderFloat("Min Altitude", &n.minAltitude, -50.0f, 50.0f)) dirty_ = true;
                    if (StrataUI::SliderFloat("Max Altitude", &n.maxAltitude, -10.0f, 100.0f)) dirty_ = true;
                    if (StrataUI::SliderFloat("Max Slope (deg)", &n.maxSlopeDeg, 1.0f, 89.0f)) dirty_ = true;
                    break;
                case Procedural::GeoNodeType::BoundsExclusion: {
                    char tagBuf[64]{};
                    std::snprintf(tagBuf, sizeof(tagBuf), "%s", n.excludeTag.c_str());
                    if (ImGui::InputText("Exclude Tag / Name", tagBuf, sizeof(tagBuf))) { n.excludeTag = tagBuf; dirty_ = true; }
                    if (StrataUI::SliderFloat("Exclusion Padding (m)", &n.excludePadding, 0.0f, 10.0f)) dirty_ = true;
                    break;
                }
                case Procedural::GeoNodeType::RandomizeTransform:
                    if (StrataUI::SliderFloat("Pos Jitter (m)", &n.posJitter, 0.0f, 3.0f)) dirty_ = true;
                    if (StrataUI::SliderFloat("Random Yaw (deg)", &n.randomYawDeg, 0.0f, 360.0f)) dirty_ = true;
                    if (StrataUI::SliderFloat("Min Scale", &n.minScale, 0.1f, 3.0f)) dirty_ = true;
                    if (StrataUI::SliderFloat("Max Scale", &n.maxScale, 0.1f, 5.0f)) dirty_ = true;
                    if (StrataUI::SliderInt("Seed", &n.noiseSeed, 1, 9999)) dirty_ = true;
                    break;
                case Procedural::GeoNodeType::ArrayDuplicate:
                    drawEntityPicker("Object to Duplicate", n.targetEntityName);
                    if (StrataUI::SliderInt("Count", &n.arrayCount, 1, 64)) dirty_ = true;
                    if (ImGui::Checkbox("Radial Array", &n.arrayRadial)) dirty_ = true;
                    if (n.arrayRadial) {
                        if (StrataUI::SliderFloat("Radial Radius", &n.arrayRadius, 0.5f, 32.0f)) dirty_ = true;
                    } else {
                        if (ImGui::DragFloat3("Step Offset", &n.translation.x, 0.1f)) dirty_ = true;
                        if (ImGui::DragFloat3("Step Rot (deg)", &n.rotationDeg.x, 1.0f)) dirty_ = true;
                    }
                    if (ImGui::Checkbox("Copy Colliders", &n.copyCollider)) dirty_ = true;
                    break;
                case Procedural::GeoNodeType::MeshBooleanCSG: {
                    const char* ops[] = { "Union (+)", "Difference (-)", "Intersection (^)" };
                    if (ImGui::Combo("CSG Operation", &n.csgOp, ops, 3)) dirty_ = true;
                    if (StrataUI::SliderFloat("Cutter Radius", &n.csgCutRadius, 0.2f, 10.0f)) dirty_ = true;
                    if (ImGui::DragFloat3("Cutter Offset", &n.translation.x, 0.1f)) dirty_ = true;
                    break;
                }
                case Procedural::GeoNodeType::InstanceOnPoints:
                    drawEntityPicker("Scene Object to Instance", n.targetEntityName);
                    if (StrataUI::SliderFloat("Min Scale", &n.minScale, 0.1f, 3.0f)) dirty_ = true;
                    if (StrataUI::SliderFloat("Max Scale", &n.maxScale, 0.1f, 5.0f)) dirty_ = true;
                    if (ImGui::ColorEdit3("Fallback Color", &n.instanceColor.x)) dirty_ = true;
                    if (ImGui::Checkbox("Copy Colliders", &n.copyCollider)) dirty_ = true;
                    break;
                default:
                    break;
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
        if (outputGroupEntity_ != entt::null && reg->valid(outputGroupEntity_)) {
            reg->destroy(outputGroupEntity_);
        }
        outputGroupEntity_ = entt::null;
    }

    static entt::entity FindSceneEntityByName(entt::registry* reg, const std::string& name) noexcept {
        if (!reg || name.empty()) return entt::null;
        for (auto [e, tag] : reg->view<TagComponent>().each()) {
            if (tag.name == name && tag.tag != "GeoGraphGenerated") return e;
        }
        return entt::null;
    }

    void EvaluateAndSyncScene() {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;

        EditorContext::PushUndoSnapshot();
        lastGeo_ = graph_.Evaluate(reg);
        dirty_ = false;

        ClearGeneratedEntities();

        if (lastGeo_.instances.empty()) {
            ConsolePanel::LogInfo("[GeoGraph] Evaluated: " + std::to_string(lastGeo_.vertices.size()) +
                                  " verts, " + std::to_string(lastGeo_.points.size()) + " points (0 instances).");
            return;
        }

        outputGroupEntity_ = reg->create();
        auto& gTag = reg->emplace<TagComponent>(outputGroupEntity_);
        gTag.name = graph_.name + "_Output";
        gTag.tag  = "Group";
        reg->emplace<TransformComponent>(outputGroupEntity_);

        for (size_t i = 0; i < lastGeo_.instances.size(); ++i) {
            const auto& inst = lastGeo_.instances[i];
            const entt::entity src = FindSceneEntityByName(reg, inst.sourceEntityName);

            auto e = reg->create();
            auto& tag = reg->emplace<TagComponent>(e);
            tag.name = (!inst.sourceEntityName.empty() ? (inst.sourceEntityName + "_Geo_") : "GeoInst_") + std::to_string(i);
            tag.tag  = "GeoGraphGenerated";

            auto& tr = reg->emplace<TransformComponent>(e);
            tr.position = inst.position;
            tr.rotation = inst.rotation;
            tr.scale    = inst.scale;

            if (src != entt::null && reg->valid(src)) {
                if (const auto* srcTr = reg->try_get<TransformComponent>(src)) {
                    tr.scale = Vec3(srcTr->scale.x * inst.scale.x, srcTr->scale.y * inst.scale.y, srcTr->scale.z * inst.scale.z);
                }
                if (const auto* srcMesh = reg->try_get<MeshComponent>(src)) {
                    reg->emplace<MeshComponent>(e, *srcMesh);
                }
                if (const auto* srcMat = reg->try_get<MaterialComponent>(src)) {
                    reg->emplace<MaterialComponent>(e, *srcMat);
                }
                if (const auto* srcSpr = reg->try_get<Sprite2DComponent>(src)) {
                    reg->emplace<Sprite2DComponent>(e, *srcSpr);
                }
                if (inst.copyCollider) {
                    if (const auto* srcRb = reg->try_get<RigidBodyComponent>(src)) {
                        reg->emplace<RigidBodyComponent>(e, *srcRb);
                    }
                }
            } else {
                auto& mat = reg->emplace<MaterialComponent>(e);
                mat.albedo = inst.color;
                mat.roughness = 0.65f;
            }

            EditorContext::SetParent(e, outputGroupEntity_);
            spawnedEntities_.push_back(e);
        }

        ConsolePanel::LogInfo("[GeoGraph] Realized " + std::to_string(lastGeo_.instances.size()) +
                              " instances (" + std::to_string(lastGeo_.vertices.size()) + " verts, " +
                              std::to_string(lastGeo_.points.size()) + " points).");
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
    entt::entity              outputGroupEntity_ = entt::null;
    std::vector<entt::entity> spawnedEntities_;
    int                       selectedNodeIdx_ = 0;
    bool                      liveSync_        = true;
    bool                      dirty_           = false;
};

} // namespace StrataEngine
