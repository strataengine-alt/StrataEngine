#pragma once

#include "Animation/ProceduralIKSolver.hpp"
#include "Animation/StrataAnimConstruct.hpp"
#include "Animation/StrataAnimGraphSIMD.hpp"
#include "Animation/StrataAutoRigger.hpp"
#include "Animation/StrataRigGraph.hpp"
#include "Animation/StrataSkeleton.hpp"
#include "Assets/AssetTypes.hpp"
#include "Assets/StaticMeshCache.hpp"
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
        ActiveInstance() = this;
    }

    ~AnimIKPanel() {
        if (ActiveInstance() == this) ActiveInstance() = nullptr;
    }

    static void TickActiveInstance() noexcept {
        if (auto* inst = ActiveInstance()) {
            inst->ProcessPendingAnimConstructBind();
            inst->UpdateActiveRig();
            inst->UpdateHumanoidRig();
            inst->UpdateAutoRigLivePreview();
        }
    }

    void Render() noexcept {
        if (!ImGui::Begin("3D Rig & IK")) {
            ImGui::End();
            return;
        }
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            EditorHistoryRouter::Get().SetActivePanel(
                "3D Rig & IK",
                [this]() { UndoRig(); },
                [this]() { RedoRig(); },
                [this]() { return Animation::AutoRigLivePreviewState::Get().CanRigUndo() || !rigUndoStack_.empty(); },
                [this]() { return Animation::AutoRigLivePreviewState::Get().CanRigRedo() || !rigRedoStack_.empty(); });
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
    static AnimIKPanel*& ActiveInstance() noexcept {
        static AnimIKPanel* s_inst = nullptr;
        return s_inst;
    }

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
        auto& prev = Animation::AutoRigLivePreviewState::Get();
        if (prev.CanRigUndo()) {
            auto* r = EditorContext::GetRegistry();
            auto entry = std::move(prev.rigUndoStack.back());
            prev.rigUndoStack.pop_back();
            if (entry.kind == Animation::RigUndoEntry::Kind::BoneTransform && r) {
                const entt::entity e = static_cast<entt::entity>(entry.entityId);
                if (r->valid(e) && r->all_of<TransformComponent>(e)) {
                    auto& tr = r->get<TransformComponent>(e);
                    Animation::RigUndoEntry redo{};
                    redo.kind = Animation::RigUndoEntry::Kind::BoneTransform;
                    redo.entityId = entry.entityId;
                    redo.pos = tr.position; redo.rot = tr.rotation; redo.scl = tr.scale;
                    prev.rigRedoStack.push_back(std::move(redo));
                    tr.position = entry.pos; tr.rotation = entry.rot; tr.scale = entry.scl;
                }
            } else if (entry.kind == Animation::RigUndoEntry::Kind::WeightStroke) {
                Animation::RigUndoEntry redo{};
                redo.kind = Animation::RigUndoEntry::Kind::WeightStroke;
                redo.weights = prev.vertexWeights;
                prev.rigRedoStack.push_back(std::move(redo));
                prev.vertexWeights = std::move(entry.weights);
            }
            return;
        }
        if (rigUndoStack_.empty()) return;
        rigRedoStack_.push_back(rigGraph_);
        rigGraph_ = std::move(rigUndoStack_.back());
        rigUndoStack_.pop_back();
        ConsolePanel::LogInfo("[StrataRig] Undo.");
    }

    void RedoRig() {
        auto& prev = Animation::AutoRigLivePreviewState::Get();
        if (prev.CanRigRedo()) {
            auto* r = EditorContext::GetRegistry();
            auto entry = std::move(prev.rigRedoStack.back());
            prev.rigRedoStack.pop_back();
            if (entry.kind == Animation::RigUndoEntry::Kind::BoneTransform && r) {
                const entt::entity e = static_cast<entt::entity>(entry.entityId);
                if (r->valid(e) && r->all_of<TransformComponent>(e)) {
                    auto& tr = r->get<TransformComponent>(e);
                    Animation::RigUndoEntry undo{};
                    undo.kind = Animation::RigUndoEntry::Kind::BoneTransform;
                    undo.entityId = entry.entityId;
                    undo.pos = tr.position; undo.rot = tr.rotation; undo.scl = tr.scale;
                    prev.rigUndoStack.push_back(std::move(undo));
                    tr.position = entry.pos; tr.rotation = entry.rot; tr.scale = entry.scl;
                }
            } else if (entry.kind == Animation::RigUndoEntry::Kind::WeightStroke) {
                Animation::RigUndoEntry undo{};
                undo.kind = Animation::RigUndoEntry::Kind::WeightStroke;
                undo.weights = prev.vertexWeights;
                prev.rigUndoStack.push_back(std::move(undo));
                prev.vertexWeights = std::move(entry.weights);
            }
            return;
        }
        if (rigRedoStack_.empty()) return;
        rigUndoStack_.push_back(rigGraph_);
        rigGraph_ = std::move(rigRedoStack_.back());
        rigRedoStack_.pop_back();
        ConsolePanel::LogInfo("[StrataRig] Redo.");
    }

    entt::entity ResolveAutoRigMeshEntity(entt::registry* reg, entt::entity e) const noexcept {
        if (!reg || e == entt::null || !reg->valid(e)) return entt::null;
        if (const auto* tag = reg->try_get<TagComponent>(e);
            tag && (tag->tag == "AutoRigPin" || tag->tag == "AutoRigBone")) return entt::null;
        if (reg->all_of<MeshComponent>(e)) return e;
        if (const auto* ch = reg->try_get<ChildrenComponent>(e)) {
            for (entt::entity c : ch->children) {
                entt::entity found = ResolveAutoRigMeshEntity(reg, c);
                if (found != entt::null) return found;
            }
        }
        return entt::null;
    }

    bool ExtractEntityMeshCpuData(
        entt::registry* reg,
        entt::entity target,
        std::vector<Vec3>& outVertsWS,
        std::vector<Vec2>& outUVs,
        std::vector<u32>& outIndices) const noexcept
    {
        outVertsWS.clear();
        outUVs.clear();
        outIndices.clear();
        if (!reg || target == entt::null || !reg->valid(target)) return false;
        auto* mc = reg->try_get<MeshComponent>(target);
        if (!mc) return false;

        // Backfill CPU vertices/UVs/indices from StaticMeshCache if scene was loaded from disk
        if ((mc->cpuVertices.empty() || mc->cpuIndices.size() < 3u || mc->cpuUVs.size() != mc->cpuVertices.size()) &&
            !mc->sourcePath.empty())
        {
            const std::vector<Assets::Vertex>* cachedV = nullptr;
            const std::vector<u32>* cachedI = nullptr;
            if (Assets::StaticMeshCache::Get().GetCachedMeshTriangles(mc->sourcePath, mc->meshIndex, cachedV, cachedI) &&
                cachedV && cachedI && !cachedV->empty() && cachedI->size() >= 3u)
            {
                mc->cpuVertices.resize(cachedV->size());
                mc->cpuUVs.resize(cachedV->size());
                for (size_t i = 0; i < cachedV->size(); ++i) {
                    mc->cpuVertices[i] = (*cachedV)[i].position;
                    mc->cpuUVs[i]      = (*cachedV)[i].texCoord;
                }
                mc->cpuIndices = *cachedI;
            }
        }

        if (mc->cpuVertices.empty()) return false;

        const Mat4 world = ComputeEntityWorldMatrix(*reg, target);
        outVertsWS.reserve(mc->cpuVertices.size());
        for (const auto& p : mc->cpuVertices) {
            outVertsWS.emplace_back(
                world.m[0] * p.x + world.m[4] * p.y + world.m[8]  * p.z + world.m[12],
                world.m[1] * p.x + world.m[5] * p.y + world.m[9]  * p.z + world.m[13],
                world.m[2] * p.x + world.m[6] * p.y + world.m[10] * p.z + world.m[14]);
        }
        outUVs     = mc->cpuUVs;
        outIndices = mc->cpuIndices;
        return !outVertsWS.empty();
    }

    void RefreshAutoRigMeshCache(entt::registry* reg, entt::entity target, bool autoDetectIfNew) noexcept {
        autoRigPreviewVertsWS_.clear();
        autoRigBoundsMin_ = Vec3(-0.5f, 0.0f, -0.3f);
        autoRigBoundsMax_ = Vec3( 0.5f, 1.8f,  0.3f);
        if (!reg || target == entt::null || !reg->valid(target)) return;
        const auto* mc = reg->try_get<MeshComponent>(target);
        if (!mc) return;

        std::vector<Vec3> vertsWS;
        std::vector<Vec2> uvs;
        std::vector<u32>  inds;
        if (ExtractEntityMeshCpuData(reg, target, vertsWS, uvs, inds)) {
            Vec3 bmin( 1e30f,  1e30f,  1e30f);
            Vec3 bmax(-1e30f, -1e30f, -1e30f);
            const size_t n = vertsWS.size();
            const size_t step = std::max<size_t>(1u, n / 4500u);
            autoRigPreviewVertsWS_.reserve(std::min<size_t>(n, 4600u));
            for (size_t i = 0; i < n; ++i) {
                const Vec3& wp = vertsWS[i];
                bmin.x = std::min(bmin.x, wp.x); bmin.y = std::min(bmin.y, wp.y); bmin.z = std::min(bmin.z, wp.z);
                bmax.x = std::max(bmax.x, wp.x); bmax.y = std::max(bmax.y, wp.y); bmax.z = std::max(bmax.z, wp.z);
                if (i % step == 0u) autoRigPreviewVertsWS_.push_back(wp);
            }
            autoRigBoundsMin_ = bmin;
            autoRigBoundsMax_ = bmax;
        } else if (mc->hasBounds) {
            const Mat4 world = ComputeEntityWorldMatrix(*reg, target);
            auto xform = [&](const Vec3& p) {
                return Vec3(
                    world.m[0] * p.x + world.m[4] * p.y + world.m[8]  * p.z + world.m[12],
                    world.m[1] * p.x + world.m[5] * p.y + world.m[9]  * p.z + world.m[13],
                    world.m[2] * p.x + world.m[6] * p.y + world.m[10] * p.z + world.m[14]);
            };
            Vec3 w0 = xform(mc->boundsMin);
            Vec3 w1 = xform(mc->boundsMax);
            autoRigBoundsMin_ = Vec3(std::min(w0.x, w1.x), std::min(w0.y, w1.y), std::min(w0.z, w1.z));
            autoRigBoundsMax_ = Vec3(std::max(w0.x, w1.x), std::max(w0.y, w1.y), std::max(w0.z, w1.z));
        }

        if (autoDetectIfNew) {
            autoRigLandmarks_ = Animation::AutoRigLandmarks::AutoDetectFromBounds(autoRigBoundsMin_, autoRigBoundsMax_);
            SyncAutoRigPinsToViewport();
        }
    }

    void SyncAutoRigPinsToViewport() noexcept {
        auto* reg = EditorContext::GetRegistry();
        if (!reg || autoRigPinEntities_.size() != 13) return;
        const Vec3* ptrs[13] = {
            &autoRigLandmarks_.head,          &autoRigLandmarks_.chin,          &autoRigLandmarks_.groin,
            &autoRigLandmarks_.leftShoulder,  &autoRigLandmarks_.rightShoulder,
            &autoRigLandmarks_.leftElbow,     &autoRigLandmarks_.rightElbow,
            &autoRigLandmarks_.leftWrist,     &autoRigLandmarks_.rightWrist,
            &autoRigLandmarks_.leftKnee,      &autoRigLandmarks_.rightKnee,
            &autoRigLandmarks_.leftAnkle,     &autoRigLandmarks_.rightAnkle
        };
        for (size_t i = 0; i < 13; ++i) {
            entt::entity e = autoRigPinEntities_[i];
            if (e != entt::null && reg->valid(e) && reg->all_of<TransformComponent>(e)) {
                reg->get<TransformComponent>(e).position = *ptrs[i];
            }
        }
    }

    void SyncAutoRigPinsFromViewport() noexcept {
        auto* reg = EditorContext::GetRegistry();
        if (!reg || autoRigPinEntities_.size() != 13) return;

        Vec3* ptrs[13] = {
            &autoRigLandmarks_.head,          &autoRigLandmarks_.chin,          &autoRigLandmarks_.groin,
            &autoRigLandmarks_.leftShoulder,  &autoRigLandmarks_.rightShoulder,
            &autoRigLandmarks_.leftElbow,     &autoRigLandmarks_.rightElbow,
            &autoRigLandmarks_.leftWrist,     &autoRigLandmarks_.rightWrist,
            &autoRigLandmarks_.leftKnee,      &autoRigLandmarks_.rightKnee,
            &autoRigLandmarks_.leftAnkle,     &autoRigLandmarks_.rightAnkle
        };
        for (size_t i = 0; i < 13; ++i) {
            entt::entity e = autoRigPinEntities_[i];
            if (e != entt::null && reg->valid(e) && reg->all_of<TransformComponent>(e)) {
                *ptrs[i] = reg->get<TransformComponent>(e).position;
            }
        }
        if (autoRigLandmarks_.mirrorX) {
            autoRigLandmarks_.EnforceSymmetryFromLeft();
            SyncAutoRigPinsToViewport();
        }
    }

    void ClearAutoRigPins() noexcept {
        auto* reg = EditorContext::GetRegistry();
        if (reg) {
            std::vector<entt::entity> toDestroy;
            for (entt::entity e : autoRigPinEntities_) {
                if (e != entt::null && reg->valid(e)) toDestroy.push_back(e);
            }
            for (auto [e, tag] : reg->view<TagComponent>().each()) {
                if (tag.tag == "AutoRigPin") toDestroy.push_back(e);
            }
            std::sort(toDestroy.begin(), toDestroy.end());
            toDestroy.erase(std::unique(toDestroy.begin(), toDestroy.end()), toDestroy.end());
            for (entt::entity e : toDestroy) {
                if (reg->valid(e)) reg->destroy(e);
            }
        }
        autoRigPinEntities_.clear();
    }

    void SpawnAutoRigPins() {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;
        ClearAutoRigPins();

        struct PinDef { const char* name; Vec3 pos; Vec3 color; };
        const PinDef defs[13] = {
            { "AutoRigPin_Head",          autoRigLandmarks_.head,          Vec3(1.00f, 0.92f, 0.25f) },
            { "AutoRigPin_Chin",          autoRigLandmarks_.chin,          Vec3(0.25f, 0.90f, 1.00f) },
            { "AutoRigPin_Groin",         autoRigLandmarks_.groin,         Vec3(1.00f, 0.78f, 0.18f) },
            { "AutoRigPin_LeftShoulder",  autoRigLandmarks_.leftShoulder,  Vec3(1.00f, 0.62f, 0.20f) },
            { "AutoRigPin_RightShoulder", autoRigLandmarks_.rightShoulder, Vec3(1.00f, 0.62f, 0.20f) },
            { "AutoRigPin_LeftElbow",     autoRigLandmarks_.leftElbow,     Vec3(0.95f, 0.45f, 0.18f) },
            { "AutoRigPin_RightElbow",    autoRigLandmarks_.rightElbow,    Vec3(0.95f, 0.45f, 0.18f) },
            { "AutoRigPin_LeftWrist",     autoRigLandmarks_.leftWrist,     Vec3(0.20f, 0.95f, 0.45f) },
            { "AutoRigPin_RightWrist",    autoRigLandmarks_.rightWrist,    Vec3(0.20f, 0.95f, 0.45f) },
            { "AutoRigPin_LeftKnee",      autoRigLandmarks_.leftKnee,      Vec3(0.95f, 0.30f, 0.65f) },
            { "AutoRigPin_RightKnee",     autoRigLandmarks_.rightKnee,     Vec3(0.95f, 0.30f, 0.65f) },
            { "AutoRigPin_LeftAnkle",     autoRigLandmarks_.leftAnkle,     Vec3(0.68f, 0.45f, 1.00f) },
            { "AutoRigPin_RightAnkle",    autoRigLandmarks_.rightAnkle,    Vec3(0.68f, 0.45f, 1.00f) }
        };

        autoRigPinEntities_.reserve(13);
        for (const auto& d : defs) {
            entt::entity e = reg->create();
            auto& tag = reg->emplace<TagComponent>(e);
            tag.name = d.name;
            tag.tag  = "AutoRigPin";
            auto& tr = reg->emplace<TransformComponent>(e);
            tr.position = d.pos;
            tr.scale    = Vec3(0.06f, 0.06f, 0.06f);
            auto& mc = reg->emplace<MeshComponent>(e);
            mc.sourcePath = "procedural://sphere";
            mc.castShadow = false;
            auto& mat = reg->emplace<MaterialComponent>(e);
            mat.albedo = d.color;
            mat.emissive = d.color;
            mat.emissiveIntensity = 1.6f;
            autoRigPinEntities_.push_back(e);
        }
        ConsolePanel::LogInfo("[StrataAutoRigger] Spawned 13 Mixamo-style landmark pins in Viewport.");
    }

    bool DrawMixamoPinView(const char* childId, const char* title, bool isSideView, f32 canvasW, f32 canvasH) noexcept {
        bool edited = false;
        ImGui::BeginChild(childId, ImVec2(canvasW, canvasH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 sz = ImGui::GetContentRegionAvail();
        const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);

        // Blueprint dark background + subtle grid
        dl->AddRectFilled(p0, p1, IM_COL32(18, 22, 30, 255), 4.0f);
        for (f32 x = 24.0f; x < sz.x; x += 24.0f) {
            dl->AddLine(ImVec2(p0.x + x, p0.y), ImVec2(p0.x + x, p1.y), IM_COL32(42, 50, 66, 95));
        }
        for (f32 y = 24.0f; y < sz.y; y += 24.0f) {
            dl->AddLine(ImVec2(p0.x, p0.y + y), ImVec2(p1.x, p0.y + y), IM_COL32(42, 50, 66, 95));
        }

        const Vec3 bmin = autoRigBoundsMin_;
        const Vec3 bmax = autoRigBoundsMax_;
        const f32 cx = 0.5f * (bmin.x + bmax.x);
        const f32 cy = 0.5f * (bmin.y + bmax.y);
        const f32 cz = 0.5f * (bmin.z + bmax.z);
        const f32 spanX = std::max(0.4f, bmax.x - bmin.x);
        const f32 spanY = std::max(0.4f, bmax.y - bmin.y);
        const f32 spanZ = std::max(0.4f, bmax.z - bmin.z);
        const f32 horizSpan = isSideView ? std::max(spanZ, spanY * 0.55f) : std::max(spanX, spanY * 0.65f);
        const f32 margin = 26.0f;
        const f32 baseScale = std::min(
            (std::max(40.0f, sz.x - margin * 2.0f)) / horizSpan,
            (std::max(40.0f, sz.y - margin * 2.0f - 18.0f)) / spanY);
        f32& viewZoom  = isSideView ? autoRigSideZoom_ : autoRigFrontZoom_;
        Vec2& viewPan  = isSideView ? autoRigSidePan_  : autoRigFrontPan_;
        const f32 scale = baseScale * std::clamp(viewZoom, 0.5f, 8.0f);
        const f32 midX  = p0.x + sz.x * 0.5f + viewPan.x;
        const f32 midY  = p0.y + 18.0f + (sz.y - 18.0f) * 0.5f + viewPan.y;
        const f32 sideSign = autoRigFlipSideView_ ? -1.0f : 1.0f;

        auto worldToCanvas = [&](const Vec3& wp) -> ImVec2 {
            const f32 hCoord = isSideView ? ((wp.z - cz) * sideSign) : (wp.x - cx);
            return ImVec2(midX + hCoord * scale, midY - (wp.y - cy) * scale);
        };

        // Symmetry axis & ground line
        dl->AddLine(ImVec2(midX, p0.y + 18.0f), ImVec2(midX, p1.y - 4.0f),
                    isSideView ? IM_COL32(80, 95, 120, 90) : IM_COL32(75, 165, 255, 110), 1.0f);
        const f32 groundY = worldToCanvas(Vec3(cx, bmin.y, cz)).y;
        dl->AddLine(ImVec2(p0.x + 6.0f, groundY), ImVec2(p1.x - 6.0f, groundY), IM_COL32(95, 115, 140, 140), 1.2f);

        // Projected character silhouette from real mesh vertices
        const ImU32 silCol = IM_COL32(115, 155, 205, 105);
        for (const Vec3& v : autoRigPreviewVertsWS_) {
            const ImVec2 sp = worldToCanvas(v);
            if (sp.x >= p0.x && sp.x <= p1.x && sp.y >= p0.y + 18.0f && sp.y <= p1.y) {
                dl->AddCircleFilled(sp, 2.0f, silCol, 4);
            }
        }

        // Live 22-bone skeleton preview lines
        const auto skelPreview = Animation::StrataAutoRigger::BuildHumanoidSkeleton(autoRigLandmarks_, "Preview");
        const auto bonePos = skelPreview.ComputeWorldPositions(Vec3::Zero());
        for (size_t i = 0; i < skelPreview.bones.size(); ++i) {
            const i32 parent = skelPreview.bones[i].parentIndex;
            if (parent >= 0 && static_cast<size_t>(parent) < bonePos.size()) {
                dl->AddLine(worldToCanvas(bonePos[static_cast<size_t>(parent)]),
                            worldToCanvas(bonePos[i]),
                            IM_COL32(75, 230, 255, 210), 2.0f);
            }
        }

        // 13 draggable Mixamo-style pins
        struct PinItem {
            int         id;
            const char* label;
            Vec3*       pos;
            ImU32       col;
            int         side; // 0=center, 1=left, 2=right
        };
        PinItem pins[13] = {
            {  0, "Head",       &autoRigLandmarks_.head,          IM_COL32(255, 235,  65, 255), 0 },
            {  1, "Chin",       &autoRigLandmarks_.chin,          IM_COL32( 65, 230, 255, 255), 0 },
            {  2, "Groin",      &autoRigLandmarks_.groin,         IM_COL32(255, 195,  45, 255), 0 },
            {  3, "L.Shoulder", &autoRigLandmarks_.leftShoulder,  IM_COL32(255, 160,  50, 255), 1 },
            {  4, "R.Shoulder", &autoRigLandmarks_.rightShoulder, IM_COL32(255, 160,  50, 255), 2 },
            {  5, "L.Elbow",    &autoRigLandmarks_.leftElbow,     IM_COL32(245, 115,  45, 255), 1 },
            {  6, "R.Elbow",    &autoRigLandmarks_.rightElbow,    IM_COL32(245, 115,  45, 255), 2 },
            {  7, "L.Wrist",    &autoRigLandmarks_.leftWrist,     IM_COL32( 55, 240, 115, 255), 1 },
            {  8, "R.Wrist",    &autoRigLandmarks_.rightWrist,    IM_COL32( 55, 240, 115, 255), 2 },
            {  9, "L.Knee",     &autoRigLandmarks_.leftKnee,      IM_COL32(245,  75, 165, 255), 1 },
            { 10, "R.Knee",     &autoRigLandmarks_.rightKnee,     IM_COL32(245,  75, 165, 255), 2 },
            { 11, "L.Ankle",    &autoRigLandmarks_.leftAnkle,     IM_COL32(175, 115, 255, 255), 1 },
            { 12, "R.Ankle",    &autoRigLandmarks_.rightAnkle,    IM_COL32(175, 115, 255, 255), 2 }
        };

        // Full-canvas invisible button for smooth click & drag of pins + Mouse Wheel Zoom + Right/Mid Pan
        ImGui::SetCursorScreenPos(p0);
        ImGui::InvisibleButton("##mixamoCanvas", sz);
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 mp = ImGui::GetMousePos();
        int& activePin = isSideView ? autoRigDragPinSide_ : autoRigDragPinFront_;

        if (hovered) {
            const f32 wheel = ImGui::GetIO().MouseWheel;
            if (std::abs(wheel) > 0.01f) {
                const f32 oldZoom = viewZoom;
                const f32 factor  = (wheel > 0.0f) ? 1.18f : (1.0f / 1.18f);
                viewZoom = std::clamp(viewZoom * factor, 0.5f, 8.0f);
                const f32 ratio = viewZoom / std::max(0.01f, oldZoom);
                // Keep world point under mouse cursor fixed while zooming!
                const f32 baseMidX = p0.x + sz.x * 0.5f;
                const f32 baseMidY = p0.y + 18.0f + (sz.y - 18.0f) * 0.5f;
                viewPan.x = (mp.x - baseMidX) - ((mp.x - baseMidX) - viewPan.x) * ratio;
                viewPan.y = (mp.y - baseMidY) - ((mp.y - baseMidY) - viewPan.y) * ratio;
            }
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Right) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
                const ImVec2 d = ImGui::GetIO().MouseDelta;
                viewPan.x += d.x;
                viewPan.y += d.y;
            }
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Middle)) {
                viewZoom = 1.0f;
                viewPan  = Vec2::Zero();
            }
        }

        int hoveredPin = -1;
        if (hovered && activePin < 0) {
            f32 bestD2 = 16.0f * 16.0f;
            for (const auto& pin : pins) {
                if (isSideView && autoRigLandmarks_.mirrorX && pin.side == 2) continue; // Avoid overlapping L/R in Side View
                const ImVec2 sp = worldToCanvas(*pin.pos);
                const f32 dx = mp.x - sp.x;
                const f32 dy = mp.y - sp.y;
                const f32 d2 = dx * dx + dy * dy;
                if (d2 < bestD2) { bestD2 = d2; hoveredPin = pin.id; }
            }
            if (hoveredPin >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                activePin = hoveredPin;
            }
        }
        if (activePin >= 0) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                auto& pin = pins[activePin];
                const f32 newH = (mp.x - midX) / std::max(1.0f, scale);
                const f32 newY = cy - (mp.y - midY) / std::max(1.0f, scale);
                if (isSideView) {
                    pin.pos->z = cz + newH * sideSign;
                    pin.pos->y = newY;
                } else {
                    pin.pos->x = cx + newH;
                    pin.pos->y = newY;
                }
                if (autoRigLandmarks_.mirrorX) {
                    if (pin.side == 2) autoRigLandmarks_.EnforceSymmetryFromRight();
                    else autoRigLandmarks_.EnforceSymmetryFromLeft();
                }
                SyncAutoRigPinsToViewport();
                edited = true;
            } else {
                activePin = -1;
            }
        }

        // Draw Mixamo-style rings & labels
        for (const auto& pin : pins) {
            if (isSideView && autoRigLandmarks_.mirrorX && pin.side == 2) continue;
            const ImVec2 sp = worldToCanvas(*pin.pos);
            const bool isAct = (activePin == pin.id);
            const bool isHov = (hoveredPin == pin.id);
            const f32 r = isAct ? 9.0f : (isHov ? 8.0f : 6.5f);
            dl->AddCircleFilled(sp, r, IM_COL32(18, 22, 30, 210), 16);
            dl->AddCircle(sp, r, pin.col, 16, isAct ? 3.0f : 2.2f);
            dl->AddCircleFilled(sp, 2.3f, pin.col, 12);
            if (isAct || isHov || autoRigShowPinLabels_) {
                dl->AddText(ImVec2(sp.x + r + 3.0f, sp.y - 6.0f),
                            (isAct || isHov) ? IM_COL32(255, 255, 255, 255) : IM_COL32(210, 220, 235, 200),
                            pin.label);
            }
        }

        // Title bar overlay with live zoom indicator
        dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + 20.0f), IM_COL32(28, 34, 46, 230), 4.0f, ImDrawFlags_RoundCornersTop);
        char titleBuf[96];
        std::snprintf(titleBuf, sizeof(titleBuf), "%s  [%.1fx]", title, viewZoom);
        dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 3.0f), IM_COL32(190, 225, 255, 255), titleBuf);

        ImGui::EndChild();
        return edited;
    }

    void RenderAutoRiggerTab() noexcept {
        SyncAutoRigPinsFromViewport();
        auto* reg = EditorContext::GetRegistry();
        entt::entity sel = EditorContext::GetSelectedEntity();

        // Remember last selected mesh (or resolve child mesh inside a selected Group!)
        if (reg && sel != entt::null && reg->valid(sel)) {
            entt::entity resolved = ResolveAutoRigMeshEntity(reg, sel);
            if (resolved != entt::null && resolved != autoRigTargetEntity_) {
                autoRigTargetEntity_ = resolved;
                RefreshAutoRigMeshCache(reg, autoRigTargetEntity_, true);
            }
        }
        if (reg && autoRigTargetEntity_ != entt::null && reg->valid(autoRigTargetEntity_) && autoRigPreviewVertsWS_.empty()) {
            RefreshAutoRigMeshCache(reg, autoRigTargetEntity_, false);
        }

        std::string targetName = "(None - Select a Character or Group in Viewport)";
        if (reg && autoRigTargetEntity_ != entt::null && reg->valid(autoRigTargetEntity_)) {
            if (const auto* tag = reg->try_get<TagComponent>(autoRigTargetEntity_)) targetName = tag->name;
            else targetName = "Entity #" + std::to_string(static_cast<u32>(autoRigTargetEntity_));
        }

        ImGui::TextColored(ImVec4(0.35f, 0.92f, 1.0f, 1.0f), "Strata Auto-Rigger (Mixamo-Style Interactive Wizard)");
        ImGui::Text("Target Mesh: %s", targetName.c_str());
        ImGui::Separator();

        if (ImGui::Button("1. Auto-Detect (13 Pins)")) {
            RefreshAutoRigMeshCache(reg, autoRigTargetEntity_, true);
            ConsolePanel::LogInfo("[StrataAutoRigger] Auto-detected 13 Mixamo landmarks from mesh bounds.");
        }
        ImGui::SameLine();
        if (ImGui::Button("2. Spawn 3D Pins")) {
            SpawnAutoRigPins();
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Pins")) {
            ClearAutoRigPins();
        }

        ImGui::Checkbox("Mirror X Symmetry", &autoRigLandmarks_.mirrorX);
        ImGui::SameLine();
        ImGui::Checkbox("Pin Labels", &autoRigShowPinLabels_);
        ImGui::SameLine();
        ImGui::Checkbox("Flip Side View", &autoRigFlipSideView_);
        ImGui::SameLine();
        if (ImGui::SmallButton("Reset Zoom")) {
            autoRigFrontZoom_ = 1.0f; autoRigFrontPan_ = Vec2::Zero();
            autoRigSideZoom_  = 1.0f; autoRigSidePan_  = Vec2::Zero();
        }

        // Dual Interactive Mixamo Views (Front X-Y & Side Z-Y)
        const f32 availW = ImGui::GetContentRegionAvail().x;
        const f32 halfW  = std::max(180.0f, (availW - 8.0f) * 0.5f);
        const f32 viewH  = 310.0f;
        bool pinDragged = false;
        pinDragged |= DrawMixamoPinView("##MixamoFrontView", "FRONT VIEW (Drag X, Y)", false, halfW, viewH);
        ImGui::SameLine();
        pinDragged |= DrawMixamoPinView("##MixamoSideView",  "SIDE VIEW (Drag Z, Y)",  true,  halfW, viewH);
        if (pinDragged) {
            auto& prev = Animation::AutoRigLivePreviewState::Get();
            if (prev.active) {
                prev.skeleton = Animation::StrataAutoRigger::BuildHumanoidSkeleton(autoRigLandmarks_, "Preview");
                prev.posedBonePositionsWS = prev.skeleton.ComputeWorldPositions(Vec3::Zero());
            }
        }

        int voxRes = static_cast<int>(autoRigSettings_.voxelResolution);
        if (StrataUI::SliderInt("Voxel Grid Resolution", &voxRes, 24, 64)) {
            autoRigSettings_.voxelResolution = static_cast<u32>(voxRes);
        }
        int smoothIters = static_cast<int>(autoRigSettings_.smoothIterations);
        if (StrataUI::SliderInt("Laplacian Smooth Passes", &smoothIters, 0, 10)) {
            autoRigSettings_.smoothIterations = static_cast<u32>(smoothIters);
        }
        StrataUI::SliderFloat("Weight Falloff Power", &autoRigSettings_.falloffPower, 1.5f, 7.0f);

        if (ImGui::CollapsingHeader("Landmark Coordinates (3D Fine-Tune)")) {
            bool coordChanged = false;
            coordChanged |= ImGui::DragFloat3("Head",           &autoRigLandmarks_.head.x,          0.01f);
            coordChanged |= ImGui::DragFloat3("Chin",           &autoRigLandmarks_.chin.x,          0.01f);
            coordChanged |= ImGui::DragFloat3("Groin",          &autoRigLandmarks_.groin.x,         0.01f);
            coordChanged |= ImGui::DragFloat3("Left Shoulder",  &autoRigLandmarks_.leftShoulder.x,  0.01f);
            coordChanged |= ImGui::DragFloat3("Left Elbow",     &autoRigLandmarks_.leftElbow.x,     0.01f);
            coordChanged |= ImGui::DragFloat3("Left Wrist",     &autoRigLandmarks_.leftWrist.x,     0.01f);
            coordChanged |= ImGui::DragFloat3("Left Knee",      &autoRigLandmarks_.leftKnee.x,      0.01f);
            coordChanged |= ImGui::DragFloat3("Left Ankle",     &autoRigLandmarks_.leftAnkle.x,     0.01f);
            if (!autoRigLandmarks_.mirrorX) {
                coordChanged |= ImGui::DragFloat3("Right Shoulder", &autoRigLandmarks_.rightShoulder.x, 0.01f);
                coordChanged |= ImGui::DragFloat3("Right Elbow",    &autoRigLandmarks_.rightElbow.x,    0.01f);
                coordChanged |= ImGui::DragFloat3("Right Wrist",    &autoRigLandmarks_.rightWrist.x,    0.01f);
                coordChanged |= ImGui::DragFloat3("Right Knee",     &autoRigLandmarks_.rightKnee.x,     0.01f);
                coordChanged |= ImGui::DragFloat3("Right Ankle",    &autoRigLandmarks_.rightAnkle.x,    0.01f);
            } else if (coordChanged) {
                autoRigLandmarks_.EnforceSymmetryFromLeft();
            }
            if (coordChanged) SyncAutoRigPinsToViewport();
        }

        ImGui::Separator();
        if (ImGui::Button("3. Generate Rig & Auto-Weights (GVB)", ImVec2(260.0f, 30.0f))) {
            std::vector<Vec3> verts;
            std::vector<Vec2> uvs;
            std::vector<u32>  inds;
            std::string baseName = "AutoRig_Character";
            if (reg && autoRigTargetEntity_ != entt::null && reg->valid(autoRigTargetEntity_)) {
                if (const auto* tag = reg->try_get<TagComponent>(autoRigTargetEntity_)) baseName = tag->name + "_Rig";
                ExtractEntityMeshCpuData(reg, autoRigTargetEntity_, verts, uvs, inds);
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

        // Live Weight Heatmap, Control Rings & Pose Deformation Controls
        auto& prev = Animation::AutoRigLivePreviewState::Get();
        if (prev.active && !prev.skeleton.bones.empty()) {
            ImGui::Separator();
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "Live Viewport Preview, Control Rig & Export");
            ImGui::Checkbox("Control Rings", &prev.showControlRings);
            ImGui::SameLine();
            ImGui::Checkbox("3D Skeleton", &prev.showSkeleton);
            ImGui::SameLine();
            ImGui::Checkbox("Weight Heatmap", &prev.showHeatmap);
            ImGui::Checkbox("Dual Quaternion Skinning (No Volume Collapse)", &prev.useDualQuatSkinning);

            // Sprint 3: Real-Time Procedural Rig (Foot-Locking IK + Spring-Damper Inertia)
            if (ImGui::CollapsingHeader("Procedural Rig (Foot-Lock IK & Spring Inertia)")) {
                auto& pr = prev.procRigSettings;
                ImGui::Checkbox("Foot-Locking IK (Eliminate Foot Sliding)", &pr.enableFootLockIK);
                if (pr.enableFootLockIK) {
                    ImGui::SameLine();
                    const bool lLock = prev.procRigState.leftFoot.locked;
                    const bool rLock = prev.procRigState.rightFoot.locked;
                    ImGui::TextColored(lLock ? ImVec4(0.30f, 0.95f, 0.45f, 1.0f) : ImVec4(0.65f, 0.70f, 0.75f, 1.0f),
                        lLock ? "[L:LOCK]" : "[L:FREE]");
                    ImGui::SameLine();
                    ImGui::TextColored(rLock ? ImVec4(1.00f, 0.65f, 0.25f, 1.0f) : ImVec4(0.65f, 0.70f, 0.75f, 1.0f),
                        rLock ? "[R:LOCK]" : "[R:FREE]");
                    StrataUI::SliderFloat("Ground Height Y (m)", &pr.groundHeightY, -5.0f, 5.0f);
                    StrataUI::SliderFloat("Foot Sole Offset Y", &pr.footSoleOffsetY, 0.0f, 0.25f);
                    StrataUI::SliderFloat("Lock Height Thresh", &pr.lockHeightThreshold, 0.02f, 0.35f);
                    StrataUI::SliderFloat("Lock Speed Thresh", &pr.lockSpeedThreshold, 0.05f, 2.0f);
                    StrataUI::SliderFloat("Foot-Lock Weight", &pr.footLockBlendWeight, 0.0f, 1.0f);
                    ImGui::Checkbox("Pelvis Drop Compensation", &pr.enablePelvisDrop);
                }

                ImGui::Separator();
                ImGui::Checkbox("Spring-Damper Inertia (Holden Exact)", &pr.enableSpringInertia);
                if (pr.enableSpringInertia) {
                    StrataUI::SliderFloat("Inertia Half-Life (s)", &pr.inertiaHalflifeSec, 0.01f, 0.25f);
                    StrataUI::SliderFloat("Spine Drag", &pr.spineInertiaScale, 0.1f, 2.0f);
                    StrataUI::SliderFloat("Head Drag",  &pr.headInertiaScale,  0.1f, 2.5f);
                    StrataUI::SliderFloat("Arms Drag",  &pr.armInertiaScale,   0.1f, 2.5f);
                    StrataUI::SliderFloat("Legs Drag",  &pr.legInertiaScale,   0.1f, 2.0f);
                }
                if (ImGui::SmallButton("Reset Procedural Rig State")) {
                    prev.procRigState.Reset();
                }
            }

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

            if (ImGui::Button("4. Bind & Spawn Control Circles (W/E/R)")) {
                SpawnAutoRigControlBones();
            }
            ImGui::SameLine();
            if (ImGui::Button("5. Save Rigged Character (.schar.json)")) {
                SaveRiggedCharacterAsset();
            }

            if (!autoRigBoneEntities_.empty()) {
                if (ImGui::Button("Controls Only (Hide Skeleton)")) {
                    prev.showControlRings = true;
                    prev.showSkeleton     = false;
                    prev.showHeatmap      = false;
                }
                ImGui::SameLine();
                if (ImGui::Button("Reset Pose")) {
                    ResetAutoRigControlBones();
                }
                ImGui::SameLine();
                if (ImGui::Button("Clear Controls")) {
                    ClearAutoRigControlBones();
                }
                ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.60f, 1.0f),
                    "Control Rig Active (%zu circles): Click any ring in Viewport -> Move (W), Rotate (E), Scale (R)!",
                    autoRigBoneEntities_.size());
            }

            if (ImGui::Button("Close Live Preview & Restore Mesh")) {
                ClearAutoRigControlBones();
                RestoreOriginalMeshBuffer();
                prev.controlRings.clear();
                prev.weightPaintMode = false;
                prev.ClearRigHistory();
                prev.active = false;
            }

            // Interactive Weight Painting Brush Controls
            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.45f, 0.92f, 1.0f, 1.0f), "Weight Painting Brush (Viewport)");
            {
                const bool wpOn = prev.weightPaintMode;
                if (wpOn) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.58f, 0.82f, 1.0f));
                if (ImGui::Button(wpOn ? "Weight Paint Mode: ON (Esc to Exit)" : "Enable Weight Paint Mode")) {
                    prev.weightPaintMode = !prev.weightPaintMode;
                    if (prev.weightPaintMode) prev.showHeatmap = true;
                }
                if (wpOn) ImGui::PopStyleColor();
            }
            if (prev.weightPaintMode) {
                const char* brushModes[] = { "Add (+)", "Subtract (-)", "Smooth", "Set Value" };
                ImGui::Combo("Brush Mode", &prev.paintBrushMode, brushModes, 4);
                StrataUI::SliderFloat("Brush Radius (px)", &prev.paintRadiusPx, 10.0f, 160.0f);
                StrataUI::SliderFloat("Brush Strength",    &prev.paintStrength, 0.02f, 1.0f);
                if (prev.paintBrushMode == 3) {
                    StrataUI::SliderFloat("Target Weight", &prev.paintTargetVal, 0.0f, 1.0f);
                }
                ImGui::Checkbox("Mirror X Brush Symmetry", &prev.paintMirrorX);

                // Direct scrollable Bone List for Weight Painting (Blender Vertex Groups style)
                const int totalBones = static_cast<int>(prev.skeleton.bones.size());
                if (totalBones > 0) {
                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(0.85f, 0.92f, 1.0f, 1.0f), "Select Bone to Paint (%d):", totalBones);
                    if (ImGui::SmallButton("< Prev Bone")) {
                        prev.inspectBoneIndex = (prev.inspectBoneIndex - 1 + totalBones) % totalBones;
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Next Bone >")) {
                        prev.inspectBoneIndex = (prev.inspectBoneIndex + 1) % totalBones;
                    }
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(-1.0f);
                    ImGui::InputTextWithHint("##WeightBoneFilter", "Filter bone...", weightPaintBoneFilter_, sizeof(weightPaintBoneFilter_));

                    std::string filterLow(weightPaintBoneFilter_);
                    for (char& ch : filterLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

                    ImGui::BeginChild("##WeightPaintBoneList", ImVec2(0.0f, 165.0f), true);
                    for (int i = 0; i < totalBones; ++i) {
                        const auto& b = prev.skeleton.bones[static_cast<size_t>(i)];
                        if (!filterLow.empty()) {
                            std::string nameLow = b.name;
                            for (char& ch : nameLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                            if (nameLow.find(filterLow) == std::string::npos) continue;
                        }

                        // Compute hierarchy depth for subtle indentation
                        int depth = 0;
                        i32 p = b.parentIndex;
                        while (p >= 0 && p < totalBones && depth < 6) {
                            p = prev.skeleton.bones[static_cast<size_t>(p)].parentIndex;
                            depth++;
                        }

                        ImVec4 dotCol(0.30f, 0.90f, 1.00f, 1.0f);
                        if (b.chainTag == "arm_l" || b.chainTag == "leg_l") dotCol = ImVec4(0.28f, 0.95f, 0.48f, 1.0f);
                        else if (b.chainTag == "arm_r" || b.chainTag == "leg_r") dotCol = ImVec4(1.00f, 0.60f, 0.24f, 1.0f);
                        if (b.role == Animation::HumanoidRole::Hips || b.role == Animation::HumanoidRole::Head) {
                            dotCol = ImVec4(1.00f, 0.90f, 0.30f, 1.0f);
                        }

                        const bool isSelected = (prev.inspectBoneIndex == i);
                        ImGui::PushID(i);
                        if (depth > 0) ImGui::Indent(static_cast<f32>(depth) * 8.0f);
                        ImGui::TextColored(dotCol, "*");
                        ImGui::SameLine(0.0f, 5.0f);
                        if (ImGui::Selectable(b.name.c_str(), isSelected)) {
                            prev.inspectBoneIndex = i;
                        }
                        if (depth > 0) ImGui::Unindent(static_cast<f32>(depth) * 8.0f);
                        ImGui::PopID();
                    }
                    ImGui::EndChild();
                }
            }
            if (prev.CanRigUndo() || prev.CanRigRedo()) {
                ImGui::TextDisabled("Rig Undo Steps: %zu | Redo: %zu (Ctrl+Z / Ctrl+Y)",
                    prev.rigUndoStack.size(), prev.rigRedoStack.size());
            }
        }

        // Load previously saved Combined Rigged Characters (.schar.json)
        {
            std::filesystem::path charDir = Core::PathResolver::GetContentDir() / "Characters";
            std::error_code ec;
            if (std::filesystem::exists(charDir, ec)) {
                std::vector<std::filesystem::path> charFiles;
                for (const auto& entry : std::filesystem::directory_iterator(charDir, ec)) {
                    if (entry.is_regular_file() && entry.path().filename().string().ends_with(".schar.json")) {
                        charFiles.push_back(entry.path());
                    }
                }
                if (!charFiles.empty()) {
                    ImGui::Separator();
                    ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "Saved Rigged Characters (.schar.json)");
                    for (const auto& cf : charFiles) {
                        const std::string fname = cf.filename().string();
                        if (ImGui::SmallButton(("Load " + fname).c_str())) {
                            LoadRiggedCharacterAsset(cf.generic_string());
                        }
                    }
                }
            }
        }
    }

    void SaveRiggedCharacterAsset() noexcept {
        auto* reg = EditorContext::GetRegistry();
        auto& prev = Animation::AutoRigLivePreviewState::Get();
        if (!reg || !prev.active || prev.skeleton.bones.empty()) return;

        Animation::RiggedCharacterAsset asset{};
        asset.name          = prev.skeleton.name;
        asset.skeleton      = prev.skeleton;
        asset.vertexWeights = prev.vertexWeights;

        if (autoRigTargetEntity_ != entt::null && reg->valid(autoRigTargetEntity_)) {
            if (const auto* tag = reg->try_get<TagComponent>(autoRigTargetEntity_)) {
                asset.name = tag->name + "_Rigged";
            }
            if (const auto* mc = reg->try_get<MeshComponent>(autoRigTargetEntity_)) {
                asset.meshSourcePath = mc->sourcePath;
                asset.meshIndex      = mc->meshIndex;
            }
            if (const auto* tr = reg->try_get<TransformComponent>(autoRigTargetEntity_)) {
                asset.position = tr->position;
                asset.rotation = tr->rotation;
                asset.scale    = tr->scale;
            }
            if (const auto* mat = reg->try_get<MaterialComponent>(autoRigTargetEntity_)) {
                asset.albedo                   = mat->albedo;
                asset.metallic                 = mat->metallic;
                asset.roughness                = mat->roughness;
                asset.albedoMapPath            = mat->albedoMapPath;
                asset.normalMapPath            = mat->normalMapPath;
                asset.metallicRoughnessMapPath = mat->metallicRoughnessMapPath;
            }
        }

        std::filesystem::path charDir = Core::PathResolver::GetContentDir() / "Characters";
        std::error_code ec;
        std::filesystem::create_directories(charDir, ec);
        const std::string outPath = (charDir / (asset.name + ".schar.json")).generic_string();
        if (asset.SaveToFile(outPath)) {
            lastAutoRigSummary_ = "Saved combined Rigged Character (Mesh + Skeleton + Weights) -> " + outPath;
            ConsolePanel::LogInfo("[StrataAutoRigger] " + lastAutoRigSummary_);
        } else {
            lastAutoRigSummary_ = "Failed to save Rigged Character to " + outPath;
            ConsolePanel::LogWarning("[StrataAutoRigger] " + lastAutoRigSummary_);
        }
    }

    void LoadRiggedCharacterAsset(const std::string& path) noexcept {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;

        Animation::RiggedCharacterAsset asset{};
        if (!asset.LoadFromFile(path)) {
            ConsolePanel::LogWarning("[StrataAutoRigger] Failed to load Rigged Character: " + path);
            return;
        }

        // Find matching mesh entity in scene, or spawn it from meshSourcePath
        entt::entity target = entt::null;
        for (auto [e, mc] : reg->view<MeshComponent>().each()) {
            if (!asset.meshSourcePath.empty() && mc.sourcePath == asset.meshSourcePath && mc.meshIndex == asset.meshIndex) {
                target = e;
                break;
            }
        }
        if (target == entt::null && !asset.meshSourcePath.empty()) {
            EditorContext::SpawnGltfModel(asset.meshSourcePath);
            for (auto [e, mc] : reg->view<MeshComponent>().each()) {
                if (mc.sourcePath == asset.meshSourcePath && mc.meshIndex == asset.meshIndex) {
                    target = e;
                    break;
                }
            }
        }
        if (target == entt::null) target = autoRigTargetEntity_;
        if (target == entt::null || !reg->valid(target)) {
            ConsolePanel::LogWarning("[StrataAutoRigger] Loaded skeleton, but target mesh was not found: " + asset.meshSourcePath);
            return;
        }

        autoRigTargetEntity_ = target;
        RefreshAutoRigMeshCache(reg, target, false);

        std::vector<Vec3> vertsWS;
        std::vector<Vec2> uvs;
        std::vector<u32>  inds;
        ExtractEntityMeshCpuData(reg, target, vertsWS, uvs, inds);

        auto& prev = Animation::AutoRigLivePreviewState::Get();
        prev.active               = true;
        prev.skeleton             = asset.skeleton;
        prev.bindVerticesWS       = vertsWS;
        prev.deformedVerticesWS   = vertsWS;
        prev.vertexWeights        = asset.vertexWeights;
        prev.posedBonePositionsWS = asset.skeleton.ComputeWorldPositions(Vec3::Zero());
        prev.testPose             = Animation::StrataAutoRigger::TestPose::BindPose;
        prev.showControlRings     = true;
        prev.showSkeleton         = false;
        prev.showHeatmap          = false;
        skeleton_                 = asset.skeleton;

        InitLiveSkinningGpuBuffers(vertsWS, inds);
        SpawnAutoRigControlBones();
        lastAutoRigSummary_ = "Loaded Rigged Character '" + asset.name + "' (" +
            std::to_string(asset.skeleton.bones.size()) + " bones, " +
            std::to_string(asset.vertexWeights.size()) + " weighted verts).";
        ConsolePanel::LogInfo("[StrataAutoRigger] " + lastAutoRigSummary_);
    }

    void ClearAutoRigControlBones() noexcept {
        auto* reg = EditorContext::GetRegistry();
        if (reg) {
            std::vector<entt::entity> toDestroy;
            for (entt::entity e : autoRigBoneEntities_) {
                if (e != entt::null && reg->valid(e)) toDestroy.push_back(e);
            }
            for (auto [e, tag] : reg->view<TagComponent>().each()) {
                if (tag.tag == "AutoRigBone") toDestroy.push_back(e);
            }
            std::sort(toDestroy.begin(), toDestroy.end());
            toDestroy.erase(std::unique(toDestroy.begin(), toDestroy.end()), toDestroy.end());
            for (entt::entity e : toDestroy) {
                if (reg->valid(e)) reg->destroy(e);
            }
        }
        autoRigBoneEntities_.clear();
        autoRigBoneBindLocalPos_.clear();
        autoRigBoneBindWorldPos_.clear();
        Animation::AutoRigLivePreviewState::Get().controlRings.clear();
    }

    void ResetAutoRigControlBones() noexcept {
        auto* reg = EditorContext::GetRegistry();
        if (!reg || autoRigBoneEntities_.size() != autoRigBoneBindLocalPos_.size()) return;
        for (size_t i = 0; i < autoRigBoneEntities_.size(); ++i) {
            entt::entity e = autoRigBoneEntities_[i];
            if (e != entt::null && reg->valid(e) && reg->all_of<TransformComponent>(e)) {
                auto& tr = reg->get<TransformComponent>(e);
                tr.position = autoRigBoneBindLocalPos_[i];
                tr.rotation = Vec3::Zero();
                tr.scale    = Vec3(1.0f, 1.0f, 1.0f);
            }
        }
    }

    void SpawnAutoRigControlBones() noexcept {
        auto* reg = EditorContext::GetRegistry();
        auto& prev = Animation::AutoRigLivePreviewState::Get();
        if (!reg || !prev.active || prev.skeleton.bones.empty()) return;

        ClearAutoRigPins();
        ClearAutoRigControlBones();

        const auto& skel = prev.skeleton;
        const auto worldPositions = skel.ComputeWorldPositions(Vec3::Zero());
        const size_t n = skel.bones.size();
        autoRigBoneEntities_.resize(n, entt::null);
        autoRigBoneBindLocalPos_.resize(n, Vec3::Zero());
        autoRigBoneBindWorldPos_ = worldPositions;

        for (size_t i = 0; i < n; ++i) {
            const auto& b = skel.bones[i];
            entt::entity e = reg->create();
            auto& tag = reg->emplace<TagComponent>(e);
            tag.name = "RigCtrl_" + b.name;
            tag.tag  = "AutoRigBone";

            // Pure Transform control (no solid cube MeshComponent!) rendered as a clean 3D NURBS line circle!
            auto& tr = reg->emplace<TransformComponent>(e);
            tr.position = (b.parentIndex >= 0 && static_cast<size_t>(b.parentIndex) < worldPositions.size())
                ? (worldPositions[i] - worldPositions[static_cast<size_t>(b.parentIndex)])
                : worldPositions[i];
            tr.rotation = Vec3::Zero();
            tr.scale    = Vec3(1.0f, 1.0f, 1.0f);
            autoRigBoneBindLocalPos_[i] = tr.position;

            autoRigBoneEntities_[i] = e;
        }

        // Parent hierarchy so rotating/scaling upper arm transforms forearm + hand naturally!
        for (size_t i = 0; i < n; ++i) {
            const i32 pIdx = skel.bones[i].parentIndex;
            if (pIdx >= 0 && static_cast<size_t>(pIdx) < n) {
                entt::entity child  = autoRigBoneEntities_[i];
                entt::entity parent = autoRigBoneEntities_[static_cast<size_t>(pIdx)];
                reg->emplace<ParentComponent>(child).parent = parent;
                reg->get_or_emplace<ChildrenComponent>(parent).children.push_back(child);
            }
        }

        // Default to clean "Controls Only" mode (skeleton remains stored & active underneath!)
        prev.testPose         = Animation::StrataAutoRigger::TestPose::BindPose;
        prev.showControlRings = true;
        prev.showSkeleton     = false;
        prev.showHeatmap      = false;
        if (!autoRigBoneEntities_.empty()) {
            EditorContext::SetSelectedEntity(autoRigBoneEntities_[0]);
        }
        ConsolePanel::LogInfo("[StrataAutoRigger] Bound & spawned " + std::to_string(n) +
            " 3D line-circle controls (Controls-Only mode). Click any circle -> Move (W), Rotate (E), Scale (R)!");
    }

    void InitLiveSkinningGpuBuffers(const std::vector<Vec3>& vertsWS, const std::vector<u32>& inds) noexcept {
        RestoreOriginalMeshBuffer();
        auto* reg = EditorContext::GetRegistry();
        if (!reg || autoRigTargetEntity_ == entt::null || !reg->valid(autoRigTargetEntity_)) return;
        auto* mc = reg->try_get<MeshComponent>(autoRigTargetEntity_);
        if (!mc || vertsWS.size() < 3 || inds.size() < 3) return;

        autoRigOrigVertexBuf_   = mc->mesh;
        autoRigOrigVertCount_   = mc->vertexCount;
        autoRigInitWorldMatrix_ = ComputeEntityWorldMatrix(*reg, autoRigTargetEntity_);
        autoRigBindLocalPos_    = mc->cpuVertices;
        autoRigBindUVs_       = mc->cpuUVs;
        if (autoRigBindUVs_.size() != vertsWS.size() && !mc->sourcePath.empty()) {
            const std::vector<Assets::Vertex>* cachedV = nullptr;
            const std::vector<u32>* cachedI = nullptr;
            if (Assets::StaticMeshCache::Get().GetCachedMeshTriangles(mc->sourcePath, mc->meshIndex, cachedV, cachedI) &&
                cachedV && cachedV->size() == vertsWS.size()) {
                autoRigBindUVs_.resize(cachedV->size());
                for (size_t i = 0; i < cachedV->size(); ++i) autoRigBindUVs_[i] = (*cachedV)[i].texCoord;
            }
        }
        autoRigIndices_       = inds;
        auto& prevState = Animation::AutoRigLivePreviewState::Get();
        prevState.bindUVs     = autoRigBindUVs_;
        prevState.bindIndices = inds;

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
        ConsolePanel::LogInfo("[StrataAutoRigger] Live GPU Skinning READY: " +
            std::to_string(vertsWS.size()) + " verts, " +
            std::to_string(inds.size() / 3u) + " tris, UVs=" +
            std::to_string(autoRigBindUVs_.size()) + ".");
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

    void ProcessPendingAnimConstructBind() noexcept {
        auto& bridge = Animation::AnimConstructLiveBridge::Get();
        if (!bridge.pendingAutoBindRig) return;
        bridge.pendingAutoBindRig = false;

        auto* reg = EditorContext::GetRegistry();
        entt::entity target = bridge.pendingBindRigEntity;
        if (!reg || target == entt::null || !reg->valid(target)) return;

        // If user selected a Group parent (e.g. [G] crush_dummy_UE4_skinned), find its first MeshComponent child
        if (!reg->all_of<MeshComponent>(target)) {
            for (auto [e, pc] : reg->view<ParentComponent>().each()) {
                if (pc.parent == target && reg->all_of<MeshComponent>(e)) {
                    target = e;
                    break;
                }
            }
        }
        if (!reg->all_of<MeshComponent>(target)) return;

        // Already bound and active on this target!
        if (autoRigTargetEntity_ == target && !autoRigBoneEntities_.empty() &&
            Animation::AutoRigLivePreviewState::Get().active) {
            return;
        }

        // 1. Check if a saved .schar.json already exists for this entity name
        std::string entName;
        if (const auto* t = reg->try_get<TagComponent>(target)) entName = t->name;
        const std::filesystem::path charDir = Core::PathResolver::GetContentDir() / "Characters";
        std::error_code ec;
        if (!entName.empty() && std::filesystem::exists(charDir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(charDir, ec)) {
                const std::string fn = entry.path().filename().string();
                if (fn.find(entName) != std::string::npos && fn.size() >= 11 &&
                    fn.compare(fn.size() - 11, 11, ".schar.json") == 0) {
                    LoadRiggedCharacterAsset(entry.path().generic_string());
                    if (!autoRigBoneEntities_.empty()) {
                        auto& prev = Animation::AutoRigLivePreviewState::Get();
                        prev.showSkeleton     = false;
                        prev.showHeatmap      = false;
                        prev.showControlRings = false;
                        ConsolePanel::LogInfo("[AnimConstruct] Auto-loaded saved Rigged Character: " + fn);
                        return;
                    }
                }
            }
        }

        // 2. Otherwise auto-rig + bind this mesh seamlessly in ~50 ms so the animation plays immediately!
        autoRigTargetEntity_ = target;
        RefreshAutoRigMeshCache(reg, target, true);
        std::vector<Vec3> verts;
        std::vector<Vec2> uvs;
        std::vector<u32>  inds;
        ExtractEntityMeshCpuData(reg, target, verts, uvs, inds);
        if (verts.empty()) return;

        auto res = Animation::StrataAutoRigger::AutoRigMesh(verts, inds, autoRigLandmarks_, autoRigSettings_, entName.empty() ? "AutoRig_Character" : entName);
        if (!res.success) return;

        auto& prev = Animation::AutoRigLivePreviewState::Get();
        prev.active               = true;
        prev.skeleton             = res.skeleton;
        prev.bindVerticesWS       = verts;
        prev.deformedVerticesWS   = verts;
        prev.vertexWeights        = res.vertexWeights;
        prev.posedBonePositionsWS = res.skeleton.ComputeWorldPositions(Vec3::Zero());
        prev.testPose             = Animation::StrataAutoRigger::TestPose::BindPose;
        prev.showSkeleton         = false;
        prev.showHeatmap          = false;
        prev.showControlRings     = false;
        InitLiveSkinningGpuBuffers(verts, inds);
        SpawnAutoRigControlBones();
        ConsolePanel::LogInfo("[AnimConstruct] Auto-rigged & bound '" + entName + "' (" +
            std::to_string(res.skeleton.bones.size()) + " bones) for live animation playback!");
    }

    void UpdateAutoRigLivePreview() noexcept {
        auto& prev = Animation::AutoRigLivePreviewState::Get();
        if (!prev.active || prev.skeleton.bones.empty()) return;

        const f32 dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
        prev.poseTimeSec += dt;

        auto* reg = EditorContext::GetRegistry();
        const bool interactiveBonesActive = (reg && autoRigBoneEntities_.size() == prev.skeleton.bones.size() &&
                                             !autoRigBoneEntities_.empty() &&
                                             prev.testPose == Animation::StrataAutoRigger::TestPose::BindPose);

        std::vector<Mat4> boneDeltas;
        if (interactiveBonesActive) {
            const size_t n = prev.skeleton.bones.size();
            boneDeltas.resize(n, Mat4::Identity());
            prev.posedBonePositionsWS.resize(n, Vec3::Zero());
            prev.controlRings.clear();
            prev.controlRings.reserve(n);

            const f32 charH = std::max(0.5f, autoRigBoundsMax_.y - autoRigBoundsMin_.y);
            std::vector<Mat4> boneWorld(n, Mat4::Identity());
            std::vector<Vec3> boneLocalPos(n, Vec3::Zero());
            std::vector<Vec3> boneLocalRot(n, Vec3::Zero());
            std::vector<Vec3> boneLocalScale(n, Vec3(1.0f, 1.0f, 1.0f));
            for (size_t i = 0; i < n; ++i) {
                entt::entity e = autoRigBoneEntities_[i];
                boneLocalPos[i]   = autoRigBoneBindLocalPos_[i];
                boneLocalRot[i]   = Vec3::Zero();
                boneLocalScale[i] = Vec3(1.0f, 1.0f, 1.0f);
                if (e != entt::null && reg->valid(e) && reg->all_of<TransformComponent>(e)) {
                    const auto& tr = reg->get<TransformComponent>(e);
                    boneLocalPos[i]   = tr.position;
                    boneLocalRot[i]   = tr.rotation;
                    boneLocalScale[i] = tr.scale;
                }
            }

            // Sprint 3A: Critically-Damped Spring-Damper Inertia (Holden exact closed-form)
            Animation::StrataProceduralRigSolver::ApplySpringDamperInertia(
                prev.skeleton, boneLocalPos, boneLocalRot, prev.procRigSettings, prev.procRigState, dt);

            for (size_t i = 0; i < n; ++i) {
                const Mat4 localM = Mat4::Translation(boneLocalPos[i]) * Mat4::RotationEuler(boneLocalRot[i]) * Mat4::Scale(boneLocalScale[i]);
                const i32 pIdx = prev.skeleton.bones[i].parentIndex;
                boneWorld[i] = (pIdx >= 0 && static_cast<size_t>(pIdx) < n)
                    ? (boneWorld[static_cast<size_t>(pIdx)] * localM)
                    : localM;
            }

            // Sprint 3B: Real-Time 2-Bone Analytical Foot-Locking IK (eliminates foot sliding + pelvis drop)
            Animation::StrataProceduralRigSolver::ApplyFootLockingIK(
                prev.skeleton, boneWorld, prev.procRigSettings, prev.procRigState, dt);

            for (size_t i = 0; i < n; ++i) {
                const Vec3 bp = autoRigBoneBindWorldPos_[i];
                boneDeltas[i] = boneWorld[i] * Mat4::Translation(Vec3(-bp.x, -bp.y, -bp.z));
                prev.posedBonePositionsWS[i] = Vec3(boneWorld[i].m[12], boneWorld[i].m[13], boneWorld[i].m[14]);
            }

            // Pass 2: Build Bone-Tangent Orthonormal Frame (Gram-Schmidt) so every ring wraps cleanly
            // perpendicular to the real bone axis in ANY pose (A-Pose, T-Pose, bent limbs, etc.)!
            for (size_t i = 0; i < n; ++i) {
                entt::entity e = autoRigBoneEntities_[i];
                const auto& b = prev.skeleton.bones[i];
                const Vec3 wpos = prev.posedBonePositionsWS[i];

                // Determine primary child position (or inherit parent->self direction for leaf bones)
                Vec3 tangent = Vec3::Up();
                bool foundDir = false;
                for (size_t c = 0; c < n; ++c) {
                    if (prev.skeleton.bones[c].parentIndex == static_cast<i32>(i)) {
                        if (b.role == Animation::HumanoidRole::UpperChest &&
                            prev.skeleton.bones[c].role != Animation::HumanoidRole::Neck) continue;
                        if (b.role == Animation::HumanoidRole::Hips &&
                            prev.skeleton.bones[c].role != Animation::HumanoidRole::Spine) continue;
                        const Vec3 d = prev.posedBonePositionsWS[c] - wpos;
                        if (d.Length() > 1e-4f) {
                            tangent = d.Normalized();
                            foundDir = true;
                            break;
                        }
                    }
                }
                if (!foundDir && b.parentIndex >= 0 && static_cast<size_t>(b.parentIndex) < n) {
                    const Vec3 d = wpos - prev.posedBonePositionsWS[static_cast<size_t>(b.parentIndex)];
                    if (d.Length() > 1e-4f) {
                        tangent = d.Normalized();
                        foundDir = true;
                    }
                }

                // Stable reference axis from the bone's own rotated world frame
                Vec3 xAxis(boneWorld[i].m[0], boneWorld[i].m[1], boneWorld[i].m[2]);
                Vec3 zAxis(boneWorld[i].m[8], boneWorld[i].m[9], boneWorld[i].m[10]);
                if (xAxis.Length() > 1e-4f) xAxis = xAxis.Normalized(); else xAxis = Vec3(1.0f, 0.0f, 0.0f);
                if (zAxis.Length() > 1e-4f) zAxis = zAxis.Normalized(); else zAxis = Vec3(0.0f, 0.0f, 1.0f);

                const Vec3 ref = (std::abs(tangent.Dot(zAxis)) < 0.90f) ? zAxis : xAxis;
                Vec3 axisU = tangent.Cross(ref);
                if (axisU.Length() > 1e-4f) axisU = axisU.Normalized(); else axisU = Vec3(1.0f, 0.0f, 0.0f);
                Vec3 axisV = tangent.Cross(axisU).Normalized();

                // Propagate uniform scale visual feedback when user scales control with 'R'
                const f32 avgScl = (std::abs(boneLocalScale[i].x) + std::abs(boneLocalScale[i].y) + std::abs(boneLocalScale[i].z)) / 3.0f;

                Animation::RigControlRing ring{};
                ring.entityId = static_cast<u32>(entt::to_integral(e));
                ring.name     = b.name;
                ring.centerWS = wpos;
                ring.axisU    = axisU;
                ring.axisV    = axisV;

                f32 baseR = charH * 0.062f;
                if (b.role == Animation::HumanoidRole::Hips)       baseR = charH * 0.145f;
                else if (b.role == Animation::HumanoidRole::Spine) baseR = charH * 0.125f;
                else if (b.role == Animation::HumanoidRole::Chest || b.role == Animation::HumanoidRole::UpperChest) baseR = charH * 0.135f;
                else if (b.role == Animation::HumanoidRole::Head)  baseR = charH * 0.095f;
                else if (b.role == Animation::HumanoidRole::Neck)  baseR = charH * 0.058f;
                else if (b.role == Animation::HumanoidRole::LeftShoulder || b.role == Animation::HumanoidRole::RightShoulder) baseR = charH * 0.055f;
                else if (b.role == Animation::HumanoidRole::LeftFoot || b.role == Animation::HumanoidRole::RightFoot) baseR = charH * 0.072f;
                ring.radius = baseR * std::clamp(avgScl, 0.25f, 4.0f);

                ring.color = Vec3(0.25f, 0.90f, 1.0f);
                if (b.chainTag == "arm_l" || b.chainTag == "leg_l") ring.color = Vec3(0.25f, 0.95f, 0.45f);
                else if (b.chainTag == "arm_r" || b.chainTag == "leg_r") ring.color = Vec3(1.00f, 0.58f, 0.22f);
                if (b.role == Animation::HumanoidRole::Hips || b.role == Animation::HumanoidRole::Head) ring.color = Vec3(1.00f, 0.88f, 0.25f);

                prev.controlRings.push_back(std::move(ring));
            }
        } else {
            Animation::StrataAutoRigger::EvaluateTestPose(
                prev.skeleton, prev.testPose, prev.poseTimeSec, boneDeltas, prev.posedBonePositionsWS);
        }
        if (prev.useDualQuatSkinning) {
            Animation::StrataAutoRigger::EvaluateDualQuaternionSkinning(
                prev.bindVerticesWS, prev.vertexWeights, boneDeltas, prev.deformedVerticesWS);
        } else {
            Animation::StrataAutoRigger::EvaluateLinearBlendSkinning(
                prev.bindVerticesWS, prev.vertexWeights, boneDeltas, prev.deformedVerticesWS);
        }

        // Live GPU vertex buffer update on the target mesh entity (using 3-frame ring buffer)
        if (!reg || autoRigTargetEntity_ == entt::null || !reg->valid(autoRigTargetEntity_)) return;
        auto* mc = reg->try_get<MeshComponent>(autoRigTargetEntity_);
        if (!mc || !autoRigRingVB_[0].Valid() || prev.deformedVerticesWS.empty()) return;

        if (!interactiveBonesActive && prev.testPose == Animation::StrataAutoRigger::TestPose::BindPose) {
            if (autoRigOrigVertexBuf_.Valid()) mc->mesh = autoRigOrigVertexBuf_;
            return;
        }

        // Convert deformed world-space verts back to mesh-local space using the INITIAL bind world matrix
        // so moving/rotating/scaling the entity with the Gizmo moves the animated mesh 1:1 with the Gizmo!
        const Mat4& world = autoRigInitWorldMatrix_;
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
            autoRigScratchVerts_[i].texCoord = (i < autoRigBindUVs_.size()) ? autoRigBindUVs_[i] : Vec2(0.0f, 0.0f);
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
    std::vector<Vec3>           autoRigPreviewVertsWS_;
    Vec3                        autoRigBoundsMin_      = Vec3(-0.5f, 0.0f, -0.3f);
    Vec3                        autoRigBoundsMax_      = Vec3( 0.5f, 1.8f,  0.3f);
    int                         autoRigDragPinFront_   = -1;
    int                         autoRigDragPinSide_    = -1;
    bool                        autoRigShowPinLabels_  = true;
    bool                        autoRigFlipSideView_   = false;
    f32                         autoRigFrontZoom_      = 1.0f;
    Vec2                        autoRigFrontPan_       = Vec2::Zero();
    f32                         autoRigSideZoom_       = 1.0f;
    Vec2                        autoRigSidePan_        = Vec2::Zero();
    char                        weightPaintBoneFilter_[64] = "";
    std::string                 lastAutoRigSummary_;
    RHI::Handle                 autoRigOrigVertexBuf_{};
    u32                         autoRigOrigVertCount_ = 0;
    Mat4                        autoRigInitWorldMatrix_ = Mat4::Identity();
    RHI::Handle                 autoRigRingVB_[3]{};
    int                         autoRigRingIdx_ = 0;
    std::vector<entt::entity>   autoRigBoneEntities_;
    std::vector<Vec3>           autoRigBoneBindLocalPos_;
    std::vector<Vec3>           autoRigBoneBindWorldPos_;
    std::vector<Vec3>           autoRigBindLocalPos_;
    std::vector<Vec2>           autoRigBindUVs_;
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
