#pragma once

#include "Animation/ProceduralIKSolver.hpp"
#include "Animation/StrataAnimGraphSIMD.hpp"
#include "Animation/StrataRigGraph.hpp"
#include "Animation/StrataSkeleton.hpp"
#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Editor/EditorContext.hpp"
#include "Editor/EditorHistory.hpp"
#include "EditorUI/core/EditableWidgets.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <imgui.h>
#include <string>
#include <vector>

namespace StrataEngine {

class AnimIKPanel {
public:
    AnimIKPanel() {
        skeleton_ = Animation::SkeletonAsset::CreateDefaultStrataHumanoid();
        rigGraph_ = Animation::RigGraphAsset::CreateDefaultHumanoidRigGraph();
    }

    void Render() noexcept {
        UpdateActiveRig();
        UpdateHumanoidRig();

        if (!ImGui::Begin("3D Rig & IK")) {
            ImGui::End();
            return;
        }
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            EditorHistoryRouter::Get().SetActivePanel(
                "3D Rig & IK",
                [this]() { UndoRig(); },
                [this]() { RedoRig(); },
                [this]() { return !rigUndoStack_.empty(); },
                [this]() { return !rigRedoStack_.empty(); });
        }

        if (ImGui::BeginTabBar("##RigIKTabs")) {
            if (ImGui::BeginTabItem("Rig Graph (Procedural)")) {
                RenderRigGraphTab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("StrataHumanoid Skeleton")) {
                RenderSkeletonTab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("IK Demo & SIMD")) {
                RenderLegacyIKTab();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }

        ImGui::End();
    }

private:
    void RenderSkeletonTab() noexcept {
        if (ImGui::Button("Spawn StrataHumanoid (22 Bones)")) {
            SpawnHumanoidRig();
        }
        ImGui::SameLine();
        if (ImGui::Button("Auto-Map Mixamo / VRM")) {
            u32 mapped = skeleton_.AutoMapHumanoidRoles();
            ConsolePanel::LogInfo("[StrataRig] Auto-mapped " + std::to_string(mapped) + " humanoid roles.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Save .sskel.json")) {
            std::filesystem::path dir = Core::PathResolver::Resolve("Content/Rigs");
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            std::string path = (dir / (skeleton_.name + ".sskel.json")).string();
            if (skeleton_.SaveToFile(path)) {
                ConsolePanel::LogInfo("[StrataRig] Saved skeleton: " + path);
            }
        }

        ImGui::Checkbox("Live Procedural Rig Evaluation", &humanoidLiveEval_);
        ImGui::Separator();

        ImGui::BeginChild("##BoneHierarchy", ImVec2(0, 260), true);
        for (size_t i = 0; i < skeleton_.bones.size(); ++i) {
            auto& b = skeleton_.bones[i];
            ImGui::PushID(static_cast<int>(i));
            bool selected = (selectedBoneIdx_ == static_cast<int>(i));
            std::string label = b.name + "  [" + Animation::HumanoidRoleName(b.role) + "]";
            if (!b.chainTag.empty()) label += "  #" + b.chainTag;
            if (ImGui::Selectable(label.c_str(), selected)) {
                selectedBoneIdx_ = static_cast<int>(i);
            }
            ImGui::PopID();
        }
        ImGui::EndChild();

        if (selectedBoneIdx_ >= 0 && selectedBoneIdx_ < static_cast<int>(skeleton_.bones.size())) {
            auto& b = skeleton_.bones[static_cast<size_t>(selectedBoneIdx_)];
            ImGui::Separator();
            ImGui::Text("Bone: %s (Parent: %d)", b.name.c_str(), b.parentIndex);

            int roleIdx = static_cast<int>(b.role);
            if (ImGui::BeginCombo("Humanoid Role", Animation::HumanoidRoleName(b.role))) {
                for (int r = 0; r < static_cast<int>(Animation::HumanoidRole::Count); ++r) {
                    bool sel = (roleIdx == r);
                    if (ImGui::Selectable(Animation::HumanoidRoleName(static_cast<Animation::HumanoidRole>(r)), sel)) {
                        b.role = static_cast<Animation::HumanoidRole>(r);
                    }
                }
                ImGui::EndCombo();
            }

            char tagBuf[64]{};
            std::snprintf(tagBuf, sizeof(tagBuf), "%s", b.chainTag.c_str());
            if (ImGui::InputText("Chain Tag (Any Rig)", tagBuf, sizeof(tagBuf))) {
                b.chainTag = tagBuf;
            }
            StrataUI::SliderFloat("Min Angle (deg)", &b.minAngleDeg, -180.0f, 0.0f);
            StrataUI::SliderFloat("Max Angle (deg)", &b.maxAngleDeg, 0.0f, 180.0f);
        }
    }

    void RenderRigGraphTab() noexcept {
        if (ImGui::Button("Spawn Humanoid Rig")) {
            SpawnHumanoidRig();
        }
        ImGui::SameLine();
        if (ImGui::Button("+ Add Node")) {
            ImGui::OpenPopup("##AddRigNodePopup");
        }
        if (ImGui::BeginPopup("##AddRigNodePopup")) {
            for (int t = 0; t < static_cast<int>(Animation::RigNodeType::Count); ++t) {
                auto nt = static_cast<Animation::RigNodeType>(t);
                if (ImGui::MenuItem(Animation::RigNodeTypeName(nt))) {
                    PushRigUndo();
                    f32 offset = static_cast<f32>(rigGraph_.nodes.size() % 5) * 40.0f;
                    rigGraph_.AddNode(nt, Animation::RigNodeTypeName(nt), 60.0f + offset, 60.0f + offset);
                    selectedNodeIdx_ = static_cast<int>(rigGraph_.nodes.size()) - 1;
                }
            }
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Save .srig.json")) {
            std::filesystem::path dir = Core::PathResolver::Resolve("Content/Rigs");
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            std::string path = (dir / (rigGraph_.name + ".srig.json")).string();
            if (rigGraph_.SaveToFile(path)) {
                ConsolePanel::LogInfo("[StrataRig] Saved Rig Graph: " + path);
            }
        }
        ImGui::SameLine();
        ImGui::Checkbox("Live Eval", &humanoidLiveEval_);

        ImGui::Separator();

        // Split: Left = Visual Node Canvas, Right = Selected Node Inspector
        f32 availW = ImGui::GetContentRegionAvail().x;
        f32 canvasW = std::max(260.0f, availW * 0.62f);

        ImGui::BeginChild("##RigGraphCanvas", ImVec2(canvasW, 320.0f), true, ImGuiWindowFlags_NoScrollbar);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 canvasPos = ImGui::GetCursorScreenPos();
        ImVec2 canvasSize = ImGui::GetContentRegionAvail();

        // Subtle grid
        for (f32 x = 0.0f; x < canvasSize.x; x += 28.0f) {
            dl->AddLine(ImVec2(canvasPos.x + x, canvasPos.y), ImVec2(canvasPos.x + x, canvasPos.y + canvasSize.y), IM_COL32(55, 62, 74, 80));
        }
        for (f32 y = 0.0f; y < canvasSize.y; y += 28.0f) {
            dl->AddLine(ImVec2(canvasPos.x, canvasPos.y + y), ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + y), IM_COL32(55, 62, 74, 80));
        }

        // Draw pipeline wires between sequential nodes (evaluation order)
        for (size_t i = 1; i < rigGraph_.nodes.size(); ++i) {
            const auto& prev = rigGraph_.nodes[i - 1];
            const auto& curr = rigGraph_.nodes[i];
            ImVec2 p1(canvasPos.x + prev.posX + 180.0f, canvasPos.y + prev.posY + 32.0f);
            ImVec2 p2(canvasPos.x + curr.posX, canvasPos.y + curr.posY + 32.0f);
            dl->AddBezierCubic(p1, ImVec2(p1.x + 50.0f, p1.y), ImVec2(p2.x - 50.0f, p2.y), p2,
                               IM_COL32(95, 210, 140, 180), 2.2f);
        }

        // Draw interactive nodes
        for (size_t i = 0; i < rigGraph_.nodes.size(); ++i) {
            auto& n = rigGraph_.nodes[i];
            ImGui::PushID(static_cast<int>(n.id));
            ImVec2 nodeMin(canvasPos.x + n.posX, canvasPos.y + n.posY);
            ImVec2 nodeMax(nodeMin.x + 180.0f, nodeMin.y + 66.0f);

            ImU32 headerCol = n.enabled ? IM_COL32(45, 115, 165, 240) : IM_COL32(75, 75, 82, 200);
            if (n.type == Animation::RigNodeType::TwoBoneIK || n.type == Animation::RigNodeType::FABRIKChain)
                headerCol = n.enabled ? IM_COL32(50, 135, 95, 240) : IM_COL32(75, 75, 82, 200);
            else if (n.type == Animation::RigNodeType::SpringBone || n.type == Animation::RigNodeType::ProceduralOscillator)
                headerCol = n.enabled ? IM_COL32(145, 85, 175, 240) : IM_COL32(75, 75, 82, 200);
            else if (n.type == Animation::RigNodeType::FootLock || n.type == Animation::RigNodeType::ProceduralLean)
                headerCol = n.enabled ? IM_COL32(185, 125, 42, 240) : IM_COL32(75, 75, 82, 200);

            bool isSel = (selectedNodeIdx_ == static_cast<int>(i));
            dl->AddRectFilled(nodeMin, nodeMax, IM_COL32(28, 32, 39, 235), 6.0f);
            dl->AddRectFilled(nodeMin, ImVec2(nodeMax.x, nodeMin.y + 22.0f), headerCol, 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(nodeMin, nodeMax, isSel ? IM_COL32(255, 220, 70, 255) : IM_COL32(90, 100, 118, 200), 6.0f, 0, isSel ? 2.2f : 1.0f);

            dl->AddText(ImVec2(nodeMin.x + 8.0f, nodeMin.y + 4.0f), IM_COL32(245, 248, 252, 255), n.name.c_str());
            dl->AddText(ImVec2(nodeMin.x + 8.0f, nodeMin.y + 28.0f), IM_COL32(180, 192, 210, 255), Animation::RigNodeTypeName(n.type));
            char wBuf[32];
            std::snprintf(wBuf, sizeof(wBuf), "Weight: %.2f", n.weight);
            dl->AddText(ImVec2(nodeMin.x + 8.0f, nodeMin.y + 46.0f), IM_COL32(140, 220, 165, 255), wBuf);

            ImGui::SetCursorScreenPos(nodeMin);
            ImGui::InvisibleButton("##nodeBtn", ImVec2(180.0f, 66.0f));
            if (ImGui::IsItemClicked()) {
                selectedNodeIdx_ = static_cast<int>(i);
            }
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                ImVec2 delta = ImGui::GetIO().MouseDelta;
                n.posX = std::max(4.0f, n.posX + delta.x);
                n.posY = std::max(4.0f, n.posY + delta.y);
            }
            ImGui::PopID();
        }
        ImGui::EndChild();

        ImGui::SameLine();

        // Right: Node Inspector
        ImGui::BeginChild("##RigNodeProps", ImVec2(0.0f, 320.0f), true);
        if (selectedNodeIdx_ >= 0 && selectedNodeIdx_ < static_cast<int>(rigGraph_.nodes.size())) {
            auto& n = rigGraph_.nodes[static_cast<size_t>(selectedNodeIdx_)];
            ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "%s", Animation::RigNodeTypeName(n.type));
            ImGui::Checkbox("Enabled", &n.enabled);
            StrataUI::SliderFloat("Weight", &n.weight, 0.0f, 1.0f);

            auto roleCombo = [](const char* label, Animation::HumanoidRole& role) {
                if (ImGui::BeginCombo(label, Animation::HumanoidRoleName(role))) {
                    for (int r = 0; r < static_cast<int>(Animation::HumanoidRole::Count); ++r) {
                        auto rr = static_cast<Animation::HumanoidRole>(r);
                        if (ImGui::Selectable(Animation::HumanoidRoleName(rr), role == rr)) role = rr;
                    }
                    ImGui::EndCombo();
                }
            };

            if (n.type == Animation::RigNodeType::TwoBoneIK || n.type == Animation::RigNodeType::FootPlacement) {
                roleCombo("Root Role", n.rootRole);
                roleCombo("Mid Role", n.midRole);
                roleCombo("Tip Role", n.tipRole);
                ImGui::DragFloat3("Pole Vector", &n.poleVector.x, 0.05f, -2.0f, 2.0f);
                if (n.type == Animation::RigNodeType::TwoBoneIK) {
                    ImGui::DragFloat3("Target Offset", &n.targetOffset.x, 0.02f, -3.0f, 3.0f);
                } else {
                    StrataUI::SliderFloat("Ground Y", &n.groundY, -2.0f, 2.0f);
                }
            } else if (n.type == Animation::RigNodeType::FABRIKChain) {
                char tagBuf[64]{};
                std::snprintf(tagBuf, sizeof(tagBuf), "%s", n.chainTag.c_str());
                if (ImGui::InputText("Chain Tag", tagBuf, sizeof(tagBuf))) n.chainTag = tagBuf;
                ImGui::DragFloat3("Target Offset", &n.targetOffset.x, 0.02f, -3.0f, 3.0f);
                StrataUI::SliderInt("Iterations", &n.iterations, 1, 16);
                StrataUI::SliderFloat("Max Cone (deg)", &n.maxConeDeg, 10.0f, 89.0f);
            } else if (n.type == Animation::RigNodeType::AimLookAt) {
                roleCombo("Bone Role", n.tipRole);
                ImGui::DragFloat3("Target Offset", &n.targetOffset.x, 0.05f, -5.0f, 5.0f);
            } else if (n.type == Animation::RigNodeType::SpringBone) {
                roleCombo("Bone Role", n.tipRole);
                StrataUI::SliderFloat("Stiffness", &n.stiffness, 1.0f, 60.0f);
                StrataUI::SliderFloat("Damping", &n.damping, 0.1f, 0.98f);
            } else if (n.type == Animation::RigNodeType::ProceduralOscillator) {
                roleCombo("Bone Role", n.tipRole);
                ImGui::DragFloat3("Axis", &n.axis.x, 0.05f, -1.0f, 1.0f);
                StrataUI::SliderFloat("Frequency (Hz)", &n.frequency, 0.1f, 8.0f);
                StrataUI::SliderFloat("Amplitude", &n.amplitude, 0.0f, 0.5f);
            } else if (n.type == Animation::RigNodeType::FootLock) {
                roleCombo("Root Role", n.rootRole);
                roleCombo("Mid Role", n.midRole);
                roleCombo("Tip Role", n.tipRole);
                ImGui::DragFloat3("Pole Vector", &n.poleVector.x, 0.05f, -2.0f, 2.0f);
                StrataUI::SliderFloat("Ground Y", &n.groundY, -2.0f, 2.0f);
                StrataUI::SliderFloat("Lock Speed (m/s)", &n.lockSpeedThreshold, 0.05f, 1.5f);
                StrataUI::SliderFloat("Max Lock Dist (m)", &n.maxLockDistance, 0.05f, 1.0f);
                ImGui::TextDisabled("Live Lock Alpha: %.2f", n.lockAlpha);
            } else if (n.type == Animation::RigNodeType::ProceduralLean) {
                roleCombo("Spine / Chest Role", n.tipRole);
                StrataUI::SliderFloat("Lean Gain", &n.leanGain, 0.0f, 2.0f);
                StrataUI::SliderFloat("Max Lean (deg)", &n.maxConeDeg, 2.0f, 45.0f);
                StrataUI::SliderFloat("Damping", &n.damping, 0.1f, 0.96f);
            }

            ImGui::Separator();
            if (ImGui::Button("Delete Node")) {
                PushRigUndo();
                rigGraph_.nodes.erase(rigGraph_.nodes.begin() + selectedNodeIdx_);
                selectedNodeIdx_ = -1;
            }
        } else {
            ImGui::TextDisabled("Selecciona un nodo del Rig Graph para editar sus parametros.");
        }
        ImGui::EndChild();
    }

    void RenderLegacyIKTab() noexcept {
        ImGui::TextUnformatted("Fox-Strata v7 - AnimGraph SIMD SoA + Procedural IK");
        ImGui::Separator();

        if (ImGui::Button("Spawn IK Demo Rig")) {
            SpawnIKDemoRig();
        }
        ImGui::SameLine();
        if (ImGui::Button("Benchmark SIMD (24 Chars x 64 Bones)")) {
            RunSimdBenchmark();
        }

        if (lastSimdMs_ > 0.0f) {
            ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f),
                               "SIMD Blend (24 x 64 huesos): %.3f ms (meta <= 0.28 ms)", lastSimdMs_);
        }

        ImGui::Separator();
        ImGui::Checkbox("Enable Live IK Solver", &ikEnabled_);
        const char* modes[] = { "Two-Bone IK (Analitico)", "FABRIK (Limites Conicos)" };
        ImGui::Combo("Solver Mode", &solverMode_, modes, 2);
        ImGui::Checkbox("Auto-Orbit Target", &autoOrbitTarget_);

        if (solverMode_ == 0) {
            ImGui::DragFloat3("Pole Vector", &poleVector_.x, 0.05f, -1.0f, 1.0f);
        } else {
            StrataUI::SliderInt("FABRIK Iterations", &fabrikIterations_, 1, 16);
            StrataUI::SliderFloat("Max Cone Angle (deg)", &coneAngleDeg_, 15.0f, 89.0f);
        }

        ImGui::TextDisabled("Rig Joints: %zu | Mueve 'IK_Target' en el Viewport para probar.", jointEntities_.size());
    }

    void SpawnHumanoidRig() {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;

        EditorContext::PushUndoSnapshot();
        humanoidBoneEntities_.clear();

        auto createBoneVis = [&](const std::string& name, Vec3 pos, Vec3 scale, Vec3 color, f32 emissive = 0.2f) {
            auto e = reg->create();
            reg->emplace<TagComponent>(e).name = name;
            auto& tr = reg->emplace<TransformComponent>(e);
            tr.position = pos;
            tr.scale = scale;
            auto& mat = reg->emplace<MaterialComponent>(e);
            mat.albedo = color;
            mat.emissive = color;
            mat.emissiveIntensity = emissive;
            return e;
        };

        const Vec3 rootOrigin(0.0f, 0.0f, 0.0f);
        auto positions = skeleton_.ComputeWorldPositions(rootOrigin);
        for (size_t i = 0; i < skeleton_.bones.size(); ++i) {
            const auto& b = skeleton_.bones[i];
            Vec3 col(0.25f, 0.78f, 0.95f);
            if (b.chainTag == "Arm_L" || b.chainTag == "Arm_R") col = Vec3(0.35f, 0.92f, 0.45f);
            else if (b.chainTag == "Leg_L" || b.chainTag == "Leg_R") col = Vec3(0.95f, 0.55f, 0.25f);
            else if (b.role == Animation::HumanoidRole::Head) col = Vec3(0.98f, 0.85f, 0.30f);

            f32 sz = (b.role == Animation::HumanoidRole::Head) ? 0.16f : 0.09f;
            humanoidBoneEntities_.push_back(createBoneVis("Rig_" + b.name, positions[i], Vec3(sz, sz, sz), col, 0.25f));
        }

        humanoidTargetEntity_ = createBoneVis("Rig_IK_Target", Vec3(-0.35f, 1.25f, 0.45f),
                                              Vec3(0.14f, 0.14f, 0.14f), Vec3(1.0f, 0.22f, 0.35f), 2.5f);
        EditorContext::SetSelectedEntity(humanoidTargetEntity_);
        ConsolePanel::LogInfo("[StrataRig] StrataHumanoid (22 huesos) creado. Mueve 'Rig_IK_Target' para probar el Rig Graph en vivo.");
    }

    void UpdateHumanoidRig() noexcept {
        if (!humanoidLiveEval_ || humanoidBoneEntities_.size() != skeleton_.bones.size()) return;
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;

        for (auto e : humanoidBoneEntities_) {
            if (!reg->valid(e) || !reg->all_of<TransformComponent>(e)) return;
        }

        const f32 dt = std::max(0.001f, ImGui::GetIO().DeltaTime);
        humanoidTimeSec_ += dt;

        const Vec3 rootOrigin(0.0f, 0.0f, 0.0f);
        auto bonePositions = skeleton_.ComputeWorldPositions(rootOrigin);

        const Vec3* extTarget = nullptr;
        Vec3 targetPos{};
        if (humanoidTargetEntity_ != entt::null && reg->valid(humanoidTargetEntity_) &&
            reg->all_of<TransformComponent>(humanoidTargetEntity_)) {
            targetPos = reg->get<TransformComponent>(humanoidTargetEntity_).position;
            extTarget = &targetPos;
        }

        rigGraph_.Evaluate(skeleton_, rootOrigin, dt, humanoidTimeSec_, bonePositions, extTarget);

        for (size_t i = 0; i < humanoidBoneEntities_.size(); ++i) {
            reg->get<TransformComponent>(humanoidBoneEntities_[i]).position = bonePositions[i];
        }
    }

    void SpawnIKDemoRig() {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;

        EditorContext::PushUndoSnapshot();
        jointEntities_.clear();

        auto createJoint = [&](const char* name, Vec3 pos, Vec3 scale, Vec3 color, f32 emissive = 0.0f) {
            auto e = reg->create();
            reg->emplace<TagComponent>(e).name = name;
            auto& tr = reg->emplace<TransformComponent>(e);
            tr.position = pos;
            tr.scale = scale;
            auto& mat = reg->emplace<MaterialComponent>(e);
            mat.albedo = color;
            mat.emissive = color;
            mat.emissiveIntensity = emissive;
            return e;
        };

        jointEntities_.push_back(createJoint("IK_Root",  Vec3(0.0f, 0.5f, 0.0f), Vec3(0.28f, 0.28f, 0.28f), Vec3(0.20f, 0.85f, 0.35f)));
        jointEntities_.push_back(createJoint("IK_Joint1", Vec3(0.0f, 1.7f, 0.0f), Vec3(0.24f, 0.24f, 0.24f), Vec3(0.25f, 0.65f, 0.95f)));
        jointEntities_.push_back(createJoint("IK_Joint2", Vec3(0.0f, 2.9f, 0.0f), Vec3(0.22f, 0.22f, 0.22f), Vec3(0.95f, 0.72f, 0.22f)));
        jointEntities_.push_back(createJoint("IK_Tip",   Vec3(0.0f, 4.0f, 0.0f), Vec3(0.20f, 0.20f, 0.20f), Vec3(0.95f, 0.35f, 0.85f)));

        targetEntity_ = createJoint("IK_Target", Vec3(1.6f, 2.1f, 0.8f), Vec3(0.22f, 0.22f, 0.22f), Vec3(1.0f, 0.20f, 0.20f), 2.5f);
        EditorContext::SetSelectedEntity(targetEntity_);
        ConsolePanel::LogInfo("[AnimIK] Demo Rig creado (4 joints + IK_Target).");
    }

    void UpdateActiveRig() noexcept {
        if (!ikEnabled_ || jointEntities_.size() < 3 || targetEntity_ == entt::null) return;
        auto* reg = EditorContext::GetRegistry();
        if (!reg || !reg->valid(targetEntity_) || !reg->all_of<TransformComponent>(targetEntity_)) return;
        for (auto e : jointEntities_) {
            if (!reg->valid(e) || !reg->all_of<TransformComponent>(e)) return;
        }

        auto& targetTr = reg->get<TransformComponent>(targetEntity_);
        if (autoOrbitTarget_) {
            orbitPhase_ += 0.025f;
            targetTr.position.x = std::cos(orbitPhase_) * 1.85f;
            targetTr.position.y = 1.9f + std::sin(orbitPhase_ * 1.7f) * 0.75f;
            targetTr.position.z = std::sin(orbitPhase_) * 1.45f;
        }

        if (solverMode_ == 0) {
            Vec3 rootPos = reg->get<TransformComponent>(jointEntities_[0]).position;
            Vec3 midPos  = reg->get<TransformComponent>(jointEntities_[1]).position;
            Vec3 tipPos  = reg->get<TransformComponent>(jointEntities_[2]).position;
            auto res = Animation::SolveTwoBoneIK(rootPos, midPos, tipPos, targetTr.position, poleVector_);
            reg->get<TransformComponent>(jointEntities_[1]).position = res.newMidPos;
            reg->get<TransformComponent>(jointEntities_[2]).position = res.newEndPos;
            if (jointEntities_.size() >= 4) {
                reg->get<TransformComponent>(jointEntities_[3]).position = res.newEndPos + Vec3(0.0f, 0.45f, 0.0f);
            }
        } else {
            std::vector<Animation::FABRIKJoint> joints(jointEntities_.size());
            const f32 cosCone = std::cos(DegToRad(coneAngleDeg_));
            for (size_t i = 0; i < jointEntities_.size(); ++i) {
                joints[i].position = reg->get<TransformComponent>(jointEntities_[i]).position;
                joints[i].maxConeCosAngle = cosCone;
            }
            Animation::SolveFABRIK(joints, targetTr.position, static_cast<u32>(fabrikIterations_));
            for (size_t i = 0; i < jointEntities_.size(); ++i) {
                reg->get<TransformComponent>(jointEntities_[i]).position = joints[i].position;
            }
        }
    }

    void RunSimdBenchmark() {
        constexpr u32 kCharacters = 24;
        constexpr u32 kBones = 64;

        Animation::SoAPoseBuffer poseA, poseB, outPose;
        poseA.Resize(kBones);
        poseB.Resize(kBones);
        outPose.Resize(kBones);

        const auto t0 = std::chrono::high_resolution_clock::now();
        for (u32 c = 0; c < kCharacters; ++c) {
            Animation::BlendPosesSIMD(poseA, poseB, 0.35f + 0.01f * static_cast<f32>(c % 10), outPose);
        }
        const auto t1 = std::chrono::high_resolution_clock::now();
        lastSimdMs_ = std::chrono::duration<f32, std::milli>(t1 - t0).count();
        ConsolePanel::LogInfo("[AnimGraph SIMD] 24 chars x 64 bones blended in " + std::to_string(lastSimdMs_) + " ms");
    }

    void PushRigUndo() {
        rigUndoStack_.push_back(rigGraph_);
        if (rigUndoStack_.size() > 40) rigUndoStack_.erase(rigUndoStack_.begin());
        rigRedoStack_.clear();
    }

    void UndoRig() {
        if (rigUndoStack_.empty()) return;
        rigRedoStack_.push_back(rigGraph_);
        rigGraph_ = std::move(rigUndoStack_.back());
        rigUndoStack_.pop_back();
        ConsolePanel::LogInfo("[StrataRig] Undo.");
    }

    void RedoRig() {
        if (rigRedoStack_.empty()) return;
        rigUndoStack_.push_back(rigGraph_);
        rigGraph_ = std::move(rigRedoStack_.back());
        rigRedoStack_.pop_back();
        ConsolePanel::LogInfo("[StrataRig] Redo.");
    }

    // StrataHumanoid + RigGraph state
    Animation::SkeletonAsset   skeleton_;
    Animation::RigGraphAsset   rigGraph_;
    std::vector<Animation::RigGraphAsset> rigUndoStack_;
    std::vector<Animation::RigGraphAsset> rigRedoStack_;
    std::vector<entt::entity>  humanoidBoneEntities_;
    entt::entity               humanoidTargetEntity_ = entt::null;
    bool                       humanoidLiveEval_     = true;
    f32                        humanoidTimeSec_      = 0.0f;
    int                        selectedBoneIdx_      = 0;
    int                        selectedNodeIdx_      = 0;

    // Legacy 4-joint IK demo state
    std::vector<entt::entity>  jointEntities_;
    entt::entity               targetEntity_     = entt::null;
    bool                       ikEnabled_        = true;
    bool                       autoOrbitTarget_  = false;
    int                        solverMode_       = 0;
    Vec3                       poleVector_       = Vec3(0.0f, 0.0f, 1.0f);
    int                        fabrikIterations_ = 8;
    f32                        coneAngleDeg_     = 45.0f;
    f32                        orbitPhase_       = 0.0f;
    f32                        lastSimdMs_       = 0.0f;
};

} // namespace StrataEngine
