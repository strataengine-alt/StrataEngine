#pragma once

#include "Animation/ProceduralIKSolver.hpp"
#include "Animation/StrataAnimGraphSIMD.hpp"
#include "Animation/StrataAutoRigger.hpp"
#include "Animation/StrataRigGraph.hpp"
#include "Animation/StrataSkeleton.hpp"
#include "Assets/AssetTypes.hpp"
#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "RHI/Device.hpp"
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
        UpdateAutoRigLivePreview();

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
            if (ImGui::BeginTabItem("Auto-Rigger (Mixamo)")) {
                RenderAutoRiggerTab();
                ImGui::EndTabItem();
            }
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

    void SyncAutoRigPinsFromViewport() noexcept {
        auto* reg = EditorContext::GetRegistry();
        if (!reg || autoRigPinEntities_.size() != 10) return;

        auto readPos = [&](size_t idx, Vec3& dst) {
            entt::entity e = autoRigPinEntities_[idx];
            if (e != entt::null && reg->valid(e) && reg->all_of<TransformComponent>(e)) {
                dst = reg->get<TransformComponent>(e).position;
            }
        };
        readPos(0, autoRigLandmarks_.chin);
        readPos(1, autoRigLandmarks_.groin);
        readPos(2, autoRigLandmarks_.leftWrist);
        readPos(3, autoRigLandmarks_.rightWrist);
        readPos(4, autoRigLandmarks_.leftElbow);
        readPos(5, autoRigLandmarks_.rightElbow);
        readPos(6, autoRigLandmarks_.leftKnee);
        readPos(7, autoRigLandmarks_.rightKnee);
        readPos(8, autoRigLandmarks_.leftAnkle);
        readPos(9, autoRigLandmarks_.rightAnkle);

        if (autoRigLandmarks_.mirrorX) {
            autoRigLandmarks_.EnforceSymmetryFromLeft();
            auto writePos = [&](size_t idx, const Vec3& p) {
                entt::entity e = autoRigPinEntities_[idx];
                if (e != entt::null && reg->valid(e) && reg->all_of<TransformComponent>(e)) {
                    reg->get<TransformComponent>(e).position = p;
                }
            };
            writePos(0, autoRigLandmarks_.chin);
            writePos(3, autoRigLandmarks_.rightWrist);
            writePos(5, autoRigLandmarks_.rightElbow);
            writePos(7, autoRigLandmarks_.rightKnee);
            writePos(9, autoRigLandmarks_.rightAnkle);
        }
    }

    void ClearAutoRigPins() noexcept {
        auto* reg = EditorContext::GetRegistry();
        if (reg) {
            for (entt::entity e : autoRigPinEntities_) {
                if (e != entt::null && reg->valid(e)) reg->destroy(e);
            }
        }
        autoRigPinEntities_.clear();
    }

    void SpawnAutoRigPins() {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;
        ClearAutoRigPins();

        struct PinDef { const char* name; Vec3 pos; Vec3 color; };
        const PinDef defs[10] = {
            { "AutoRigPin_Chin",       autoRigLandmarks_.chin,       Vec3(0.25f, 0.90f, 1.00f) },
            { "AutoRigPin_Groin",      autoRigLandmarks_.groin,      Vec3(1.00f, 0.85f, 0.20f) },
            { "AutoRigPin_LeftWrist",  autoRigLandmarks_.leftWrist,  Vec3(0.20f, 0.95f, 0.45f) },
            { "AutoRigPin_RightWrist", autoRigLandmarks_.rightWrist, Vec3(0.20f, 0.95f, 0.45f) },
            { "AutoRigPin_LeftElbow",  autoRigLandmarks_.leftElbow,  Vec3(0.95f, 0.55f, 0.20f) },
            { "AutoRigPin_RightElbow", autoRigLandmarks_.rightElbow, Vec3(0.95f, 0.55f, 0.20f) },
            { "AutoRigPin_LeftKnee",   autoRigLandmarks_.leftKnee,   Vec3(0.95f, 0.30f, 0.65f) },
            { "AutoRigPin_RightKnee",  autoRigLandmarks_.rightKnee,  Vec3(0.95f, 0.30f, 0.65f) },
            { "AutoRigPin_LeftAnkle",  autoRigLandmarks_.leftAnkle,  Vec3(0.70f, 0.45f, 1.00f) },
            { "AutoRigPin_RightAnkle", autoRigLandmarks_.rightAnkle, Vec3(0.70f, 0.45f, 1.00f) }
        };

        autoRigPinEntities_.reserve(10);
        for (const auto& d : defs) {
            entt::entity e = reg->create();
            auto& tag = reg->emplace<TagComponent>(e);
            tag.name = d.name;
            tag.tag  = "AutoRigPin";
            auto& tr = reg->emplace<TransformComponent>(e);
            tr.position = d.pos;
            tr.scale    = Vec3(0.07f, 0.07f, 0.07f);
            auto& mc = reg->emplace<MeshComponent>(e);
            mc.sourcePath = "procedural://sphere";
            mc.castShadow = false;
            auto& mat = reg->emplace<MaterialComponent>(e);
            mat.albedo = d.color;
            mat.emissive = d.color;
            mat.emissiveIntensity = 1.6f;
            autoRigPinEntities_.push_back(e);
        }
        ConsolePanel::LogInfo("[StrataAutoRigger] Spawned 10 draggable Mixamo-style landmark pins in Viewport. Drag them with 'W'!");
    }

    void RenderAutoRiggerTab() noexcept {
        SyncAutoRigPinsFromViewport();
        auto* reg = EditorContext::GetRegistry();
        entt::entity sel = EditorContext::GetSelectedEntity();

        // Remember last selected non-pin mesh entity as the auto-rig target
        if (reg && sel != entt::null && reg->valid(sel) && reg->all_of<MeshComponent>(sel)) {
            const auto* tag = reg->try_get<TagComponent>(sel);
            if (!tag || tag->tag != "AutoRigPin") {
                autoRigTargetEntity_ = sel;
            }
        }

        std::string targetName = "(None - Select a 3D Mesh in Viewport)";
        if (reg && autoRigTargetEntity_ != entt::null && reg->valid(autoRigTargetEntity_)) {
            if (const auto* tag = reg->try_get<TagComponent>(autoRigTargetEntity_)) targetName = tag->name;
            else targetName = "Entity #" + std::to_string(static_cast<u32>(autoRigTargetEntity_));
        }

        ImGui::TextColored(ImVec4(0.35f, 0.92f, 1.0f, 1.0f), "Strata Auto-Rigger (Mixamo-Style Geodesic Voxel Binding)");
        ImGui::Text("Target Mesh: %s", targetName.c_str());
        ImGui::Separator();

        if (ImGui::Button("1. Auto-Detect Landmarks")) {
            Vec3 bmin(-0.5f, 0.0f, -0.3f), bmax(0.5f, 1.8f, 0.3f);
            if (reg && autoRigTargetEntity_ != entt::null && reg->valid(autoRigTargetEntity_)) {
                const Mat4 world = ComputeEntityWorldMatrix(*reg, autoRigTargetEntity_);
                const auto* mc = reg->try_get<MeshComponent>(autoRigTargetEntity_);
                Vec3 localMin = (mc && mc->hasBounds) ? mc->boundsMin : Vec3(-0.5f, 0.0f, -0.3f);
                Vec3 localMax = (mc && mc->hasBounds) ? mc->boundsMax : Vec3( 0.5f, 1.8f,  0.3f);
                auto xform = [&](const Vec3& p) {
                    return Vec3(
                        world.m[0] * p.x + world.m[4] * p.y + world.m[8]  * p.z + world.m[12],
                        world.m[1] * p.x + world.m[5] * p.y + world.m[9]  * p.z + world.m[13],
                        world.m[2] * p.x + world.m[6] * p.y + world.m[10] * p.z + world.m[14]);
                };
                Vec3 w0 = xform(localMin);
                Vec3 w1 = xform(localMax);
                bmin = Vec3(std::min(w0.x, w1.x), std::min(w0.y, w1.y), std::min(w0.z, w1.z));
                bmax = Vec3(std::max(w0.x, w1.x), std::max(w0.y, w1.y), std::max(w0.z, w1.z));
            }
            autoRigLandmarks_ = Animation::AutoRigLandmarks::AutoDetectFromBounds(bmin, bmax);
            ConsolePanel::LogInfo("[StrataAutoRigger] Auto-detected Mixamo landmarks from mesh bounds.");
        }
        ImGui::SameLine();
        if (ImGui::Button("2. Spawn 3D Pins")) {
            SpawnAutoRigPins();
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Pins")) {
            ClearAutoRigPins();
        }

        ImGui::Checkbox("Mirror X Symmetry (Left -> Right)", &autoRigLandmarks_.mirrorX);
        int voxRes = static_cast<int>(autoRigSettings_.voxelResolution);
        if (StrataUI::SliderInt("Voxel Grid Resolution", &voxRes, 24, 64)) {
            autoRigSettings_.voxelResolution = static_cast<u32>(voxRes);
        }
        int smoothIters = static_cast<int>(autoRigSettings_.smoothIterations);
        if (StrataUI::SliderInt("Laplacian Smooth Passes", &smoothIters, 0, 10)) {
            autoRigSettings_.smoothIterations = static_cast<u32>(smoothIters);
        }
        StrataUI::SliderFloat("Weight Falloff Power", &autoRigSettings_.falloffPower, 1.5f, 7.0f);

        if (ImGui::CollapsingHeader("Landmark Coordinates (3D)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::DragFloat3("Chin",        &autoRigLandmarks_.chin.x,       0.01f);
            ImGui::DragFloat3("Groin",       &autoRigLandmarks_.groin.x,      0.01f);
            ImGui::DragFloat3("Left Elbow",  &autoRigLandmarks_.leftElbow.x,  0.01f);
            ImGui::DragFloat3("Left Wrist",  &autoRigLandmarks_.leftWrist.x,  0.01f);
            ImGui::DragFloat3("Left Knee",   &autoRigLandmarks_.leftKnee.x,   0.01f);
            ImGui::DragFloat3("Left Ankle",  &autoRigLandmarks_.leftAnkle.x,  0.01f);
            if (!autoRigLandmarks_.mirrorX) {
                ImGui::DragFloat3("Right Elbow", &autoRigLandmarks_.rightElbow.x, 0.01f);
                ImGui::DragFloat3("Right Wrist", &autoRigLandmarks_.rightWrist.x, 0.01f);
                ImGui::DragFloat3("Right Knee",  &autoRigLandmarks_.rightKnee.x,  0.01f);
                ImGui::DragFloat3("Right Ankle", &autoRigLandmarks_.rightAnkle.x, 0.01f);
            }
        }

        ImGui::Separator();
        if (ImGui::Button("3. Generate Rig & Auto-Weights (GVB)", ImVec2(260.0f, 30.0f))) {
            std::vector<Vec3> verts;
            std::vector<u32>  inds;
            std::string baseName = "AutoRig_Character";
            if (reg && autoRigTargetEntity_ != entt::null && reg->valid(autoRigTargetEntity_)) {
                if (const auto* tag = reg->try_get<TagComponent>(autoRigTargetEntity_)) baseName = tag->name + "_Rig";
                if (const auto* mc = reg->try_get<MeshComponent>(autoRigTargetEntity_)) {
                    const Mat4 world = ComputeEntityWorldMatrix(*reg, autoRigTargetEntity_);
                    verts.reserve(mc->cpuVertices.size());
                    for (const auto& p : mc->cpuVertices) {
                        verts.emplace_back(
                            world.m[0] * p.x + world.m[4] * p.y + world.m[8]  * p.z + world.m[12],
                            world.m[1] * p.x + world.m[5] * p.y + world.m[9]  * p.z + world.m[13],
                            world.m[2] * p.x + world.m[6] * p.y + world.m[10] * p.z + world.m[14]);
                    }
                    inds = mc->cpuIndices;
                }
            }
            if (verts.empty()) {
                // Fallback synthetic humanoid point cloud if mesh has no CPU vertices cached
                auto skelPreview = Animation::StrataAutoRigger::BuildHumanoidSkeleton(autoRigLandmarks_, baseName);
                verts = skelPreview.ComputeWorldPositions(Vec3::Zero());
            }

            auto result = Animation::StrataAutoRigger::AutoRigMesh(verts, inds, autoRigLandmarks_, autoRigSettings_, baseName);
            if (result.success) {
                skeleton_ = result.skeleton;
                std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Rigs";
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                const std::string skelPath = (dir / (baseName + ".sskel.json")).generic_string();
                const std::string skinPath = (dir / (baseName + ".sskin.json")).generic_string();
                result.skeleton.SaveToFile(skelPath);
                result.SaveSkinWeightsJson(skinPath);

                // Populate live Viewport preview (3D Skeleton + Weight Heatmap + Real-Time LBS Pose Deformation)
                auto& prev = Animation::AutoRigLivePreviewState::Get();
                prev.active             = true;
                prev.skeleton           = result.skeleton;
                prev.bindVerticesWS     = verts;
                prev.deformedVerticesWS = verts;
                prev.vertexWeights      = result.vertexWeights;
                prev.posedBonePositionsWS = result.skeleton.ComputeWorldPositions(Vec3::Zero());
                prev.inspectBoneIndex   = 0;
                prev.testPose           = Animation::StrataAutoRigger::TestPose::BindPose;
                prev.poseTimeSec        = 0.0f;
                InitLiveSkinningGpuBuffers(verts, inds);

                lastAutoRigSummary_ = "Rigged " + std::to_string(result.skeleton.bones.size()) + " bones & " +
                    std::to_string(result.vertexWeights.size()) + " verts in " +
                    std::to_string(static_cast<int>(result.durationMs)) + " ms -> " + skelPath;
                ConsolePanel::LogInfo("[StrataAutoRigger] " + lastAutoRigSummary_);
            } else {
                lastAutoRigSummary_ = "Failed: " + result.message;
                ConsolePanel::LogWarning("[StrataAutoRigger] " + lastAutoRigSummary_);
            }
        }
        if (!lastAutoRigSummary_.empty()) {
            ImGui::TextWrapped("%s", lastAutoRigSummary_.c_str());
        }

        // Live Weight Heatmap & Pose Deformation Controls
        auto& prev = Animation::AutoRigLivePreviewState::Get();
        if (prev.active && !prev.skeleton.bones.empty()) {
            ImGui::Separator();
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "Live Viewport Preview & Pose Tester");
            ImGui::Checkbox("Show 3D Skeleton", &prev.showSkeleton);
            ImGui::SameLine();
            ImGui::Checkbox("Show Weight Heatmap", &prev.showHeatmap);

            int boneIdx = std::clamp(prev.inspectBoneIndex, 0, static_cast<int>(prev.skeleton.bones.size()) - 1);
            if (ImGui::BeginCombo("Inspect Bone (Heatmap)", prev.skeleton.bones[static_cast<size_t>(boneIdx)].name.c_str())) {
                for (size_t i = 0; i < prev.skeleton.bones.size(); ++i) {
                    const bool isSel = (static_cast<int>(i) == boneIdx);
                    if (ImGui::Selectable(prev.skeleton.bones[i].name.c_str(), isSel)) {
                        prev.inspectBoneIndex = static_cast<int>(i);
                    }
                }
                ImGui::EndCombo();
            }

            int poseIdx = static_cast<int>(prev.testPose);
            if (ImGui::BeginCombo("Test Pose (Live LBS)", Animation::StrataAutoRigger::TestPoseName(prev.testPose))) {
                for (int p = 0; p < static_cast<int>(Animation::StrataAutoRigger::TestPose::Count); ++p) {
                    auto tp = static_cast<Animation::StrataAutoRigger::TestPose>(p);
                    if (ImGui::Selectable(Animation::StrataAutoRigger::TestPoseName(tp), poseIdx == p)) {
                        prev.testPose    = tp;
                        prev.poseTimeSec = 0.0f;
                    }
                }
                ImGui::EndCombo();
            }

            if (ImGui::Button("Close Live Preview & Restore Mesh")) {
                RestoreOriginalMeshBuffer();
                prev.active = false;
            }
        }
    }

    void InitLiveSkinningGpuBuffers(const std::vector<Vec3>& vertsWS, const std::vector<u32>& inds) noexcept {
        RestoreOriginalMeshBuffer();
        auto* reg = EditorContext::GetRegistry();
        if (!reg || autoRigTargetEntity_ == entt::null || !reg->valid(autoRigTargetEntity_)) return;
        auto* mc = reg->try_get<MeshComponent>(autoRigTargetEntity_);
        if (!mc || vertsWS.size() < 3 || inds.size() < 3) return;

        autoRigOrigVertexBuf_ = mc->mesh;
        autoRigOrigVertCount_ = mc->vertexCount;
        autoRigBindLocalPos_  = mc->cpuVertices;
        autoRigIndices_       = inds;

        // Allocate 3-frame ring-buffered GPU vertex buffers (DX12 safe — never overwrites in-flight frames)
        auto& gpu = RHI::GpuDevice::Get();
        RHI::BufferDesc vbDesc{};
        vbDesc.size      = static_cast<u64>(vertsWS.size()) * sizeof(Assets::Vertex);
        vbDesc.stride    = sizeof(Assets::Vertex);
        vbDesc.usage     = RHI::BufferUsage::Vertex;
        vbDesc.cpuAccess = RHI::CpuAccess::Write;
        for (int i = 0; i < 3; ++i) {
            autoRigRingVB_[i] = gpu.CreateBuffer(vbDesc);
        }
        autoRigRingIdx_ = 0;
    }

    void RestoreOriginalMeshBuffer() noexcept {
        auto* reg = EditorContext::GetRegistry();
        if (reg && autoRigTargetEntity_ != entt::null && reg->valid(autoRigTargetEntity_)) {
            if (auto* mc = reg->try_get<MeshComponent>(autoRigTargetEntity_); mc && autoRigOrigVertexBuf_.Valid()) {
                mc->mesh        = autoRigOrigVertexBuf_;
                mc->vertexCount = autoRigOrigVertCount_;
            }
        }
        auto& gpu = RHI::GpuDevice::Get();
        for (int i = 0; i < 3; ++i) {
            if (autoRigRingVB_[i].Valid()) {
                gpu.DestroyBuffer(autoRigRingVB_[i]);
                autoRigRingVB_[i] = {};
            }
        }
        autoRigOrigVertexBuf_ = {};
    }

    void UpdateAutoRigLivePreview() noexcept {
        auto& prev = Animation::AutoRigLivePreviewState::Get();
        if (!prev.active || prev.skeleton.bones.empty()) return;

        const f32 dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
        prev.poseTimeSec += dt;

        std::vector<Mat4> boneDeltas;
        Animation::StrataAutoRigger::EvaluateTestPose(
            prev.skeleton, prev.testPose, prev.poseTimeSec, boneDeltas, prev.posedBonePositionsWS);
        Animation::StrataAutoRigger::EvaluateLinearBlendSkinning(
            prev.bindVerticesWS, prev.vertexWeights, boneDeltas, prev.deformedVerticesWS);

        // Live GPU vertex buffer update on the target mesh entity (using 3-frame ring buffer)
        auto* reg = EditorContext::GetRegistry();
        if (!reg || autoRigTargetEntity_ == entt::null || !reg->valid(autoRigTargetEntity_)) return;
        auto* mc = reg->try_get<MeshComponent>(autoRigTargetEntity_);
        if (!mc || !autoRigRingVB_[0].Valid() || prev.deformedVerticesWS.empty()) return;

        if (prev.testPose == Animation::StrataAutoRigger::TestPose::BindPose) {
            if (autoRigOrigVertexBuf_.Valid()) mc->mesh = autoRigOrigVertexBuf_;
            return;
        }

        // Convert deformed world-space verts back to mesh-local space so gWorld transforms them cleanly
        const Mat4 world = ComputeEntityWorldMatrix(*reg, autoRigTargetEntity_);
        const Vec3 origin(world.m[12], world.m[13], world.m[14]);
        const f32 sx = std::max(1e-4f, Vec3(world.m[0], world.m[1], world.m[2]).Length());
        const f32 sy = std::max(1e-4f, Vec3(world.m[4], world.m[5], world.m[6]).Length());
        const f32 sz = std::max(1e-4f, Vec3(world.m[8], world.m[9], world.m[10]).Length());
        const Vec3 axX = Vec3(world.m[0], world.m[1], world.m[2]) * (1.0f / sx);
        const Vec3 axY = Vec3(world.m[4], world.m[5], world.m[6]) * (1.0f / sy);
        const Vec3 axZ = Vec3(world.m[8], world.m[9], world.m[10]) * (1.0f / sz);

        const size_t vCount = prev.deformedVerticesWS.size();
        autoRigScratchVerts_.resize(vCount);
        for (size_t i = 0; i < vCount; ++i) {
            const Vec3 d = prev.deformedVerticesWS[i] - origin;
            autoRigScratchVerts_[i].position = Vec3(d.Dot(axX) / sx, d.Dot(axY) / sy, d.Dot(axZ) / sz);
            autoRigScratchVerts_[i].normal   = Vec3::Up();
            autoRigScratchVerts_[i].texCoord = Vec2(0.0f, 0.0f);
            autoRigScratchVerts_[i].tangent  = Vec4(1.0f, 0.0f, 0.0f, 1.0f);
        }
        // Recompute smooth vertex normals so deformed lighting looks crisp
        const size_t triCount = autoRigIndices_.size() / 3u;
        for (size_t t = 0; t < triCount; ++t) {
            const u32 i0 = autoRigIndices_[t * 3u + 0u];
            const u32 i1 = autoRigIndices_[t * 3u + 1u];
            const u32 i2 = autoRigIndices_[t * 3u + 2u];
            if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
            const Vec3 e1 = autoRigScratchVerts_[i1].position - autoRigScratchVerts_[i0].position;
            const Vec3 e2 = autoRigScratchVerts_[i2].position - autoRigScratchVerts_[i0].position;
            const Vec3 fn = e1.Cross(e2);
            autoRigScratchVerts_[i0].normal += fn;
            autoRigScratchVerts_[i1].normal += fn;
            autoRigScratchVerts_[i2].normal += fn;
        }
        for (auto& v : autoRigScratchVerts_) {
            if (v.normal.Length() > 1e-5f) v.normal = v.normal.Normalized();
            else v.normal = Vec3::Up();
        }

        auto& gpu = RHI::GpuDevice::Get();
        RHI::Handle dstVB = autoRigRingVB_[autoRigRingIdx_];
        autoRigRingIdx_ = (autoRigRingIdx_ + 1) % 3;
        if (void* mapped = gpu.MapBuffer(dstVB)) {
            std::memcpy(mapped, autoRigScratchVerts_.data(), vCount * sizeof(Assets::Vertex));
            gpu.UnmapBuffer(dstVB);
            mc->mesh = dstVB;
        }
    }

    // StrataHumanoid + RigGraph state
    Animation::AutoRigLandmarks autoRigLandmarks_{};
    Animation::AutoRigSettings  autoRigSettings_{};
    entt::entity                autoRigTargetEntity_ = entt::null;
    std::vector<entt::entity>   autoRigPinEntities_;
    std::string                 lastAutoRigSummary_;
    RHI::Handle                 autoRigOrigVertexBuf_{};
    u32                         autoRigOrigVertCount_ = 0;
    RHI::Handle                 autoRigRingVB_[3]{};
    int                         autoRigRingIdx_ = 0;
    std::vector<Vec3>           autoRigBindLocalPos_;
    std::vector<u32>            autoRigIndices_;
    std::vector<Assets::Vertex> autoRigScratchVerts_;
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
