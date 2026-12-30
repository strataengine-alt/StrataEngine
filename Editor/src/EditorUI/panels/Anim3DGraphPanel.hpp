#pragma once

#include "Animation/StrataAnimConstruct.hpp"
#include "Animation/StrataAutoRigger.hpp"
#include "Assets/StrataRetargeter.hpp"
#include "Core/Anim/Anim3DGraphAsset.hpp"
#include "Core/PathResolver.hpp"
#include "Editor/EditorContext.hpp"
#include "Editor/EditorHistory.hpp"
#include "EditorUI/core/EditableWidgets.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "EditorUI/panels/nodecode/NodeCodeTypes.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <imgui.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine {

class Anim3DGraphPanel {
public:
    Anim3DGraphPanel() {
        graph_ = Anim::Anim3DGraphAsset::CreateDefaultLocomotionGraph();
        liveParams_ = graph_.defaultParams;
        activeStateId_ = graph_.entryStateId;

        animConstruct_ = Animation::AnimConstructAsset::CreateDefaultLocomotionConstruct();
        acRuntime_.activeStateId = animConstruct_.entryStateId;
        ActiveInstance() = this;
    }

    ~Anim3DGraphPanel() {
        if (ActiveInstance() == this) ActiveInstance() = nullptr;
    }

    static void TickActiveInstance(f32 dt) noexcept {
        if (auto* inst = ActiveInstance()) {
            inst->TickAnimConstruct(dt);
        }
    }

    void Render() noexcept {
        if (!ImGui::Begin("3D Anim Studio")) {
            ImGui::End();
            return;
        }

        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            EditorHistoryRouter::Get().SetActivePanel(
                "3D Anim Studio",
                [this]() { Undo(); },
                [this]() { Redo(); },
                [this]() { return !undoStack_.empty(); },
                [this]() { return !redoStack_.empty(); });
        }

        if (ImGui::BeginTabBar("##AnimStudioTabs")) {
            if (ImGui::BeginTabItem("Anim Construct (.sanimconstruct.json)")) {
                RenderAnimConstructTab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Legacy State Graph (.sanim3d.json)")) {
                RenderLegacyStateGraphTab();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }

        ImGui::End();
    }

private:
    static Anim3DGraphPanel*& ActiveInstance() noexcept {
        static Anim3DGraphPanel* s_inst = nullptr;
        return s_inst;
    }

    void TickAnimConstruct(f32 dt) noexcept {
        const f32 safeDt = std::clamp(dt, 0.001f, 0.05f);
        auto* reg = EditorContext::GetRegistry();
        auto& bridge = Animation::AnimConstructLiveBridge::Get();

        // Process pending requests from Inspector's AnimConstructComponent
        if (!bridge.pendingLoadConstructPath.empty()) {
            const std::string p = std::move(bridge.pendingLoadConstructPath);
            bridge.pendingLoadConstructPath.clear();
            Animation::AnimConstructAsset loaded{};
            if (loaded.LoadFromFile(p)) {
                animConstruct_ = std::move(loaded);
                acRuntime_.ClearCache();
                acRuntime_.activeStateId = animConstruct_.entryStateId;
                acSelStateId_ = animConstruct_.entryStateId;
                acLivePreview_      = true;
                acDriveViewportRig_ = true;
                acStatusMsg_ = "Loaded from Inspector: " + std::filesystem::path(p).filename().string();
            }
        }
        if (!bridge.pendingDirectClipPath.empty()) {
            const std::string cp = std::move(bridge.pendingDirectClipPath);
            bridge.pendingDirectClipPath.clear();
            auto* st = animConstruct_.FindState(acRuntime_.activeStateId);
            if (!st && !animConstruct_.states.empty()) st = &animConstruct_.states[0];
            if (st) {
                st->clipPath = cp;
                acRuntime_.clipCachePaths.erase(st->id);
                acRuntime_.activeStateId = st->id;
                acRuntime_.activeTimeSec = 0.0f;
                acLivePreview_      = true;
                acDriveViewportRig_ = true;
                acStatusMsg_ = "Playing clip on '" + st->name + "': " + std::filesystem::path(cp).filename().string();
            }
        }

        // Sync live component settings from bound entity if present
        f32 compPlayRate = 1.0f;
        if (reg && bridge.boundEntity != entt::null && reg->valid(bridge.boundEntity)) {
            if (const auto* acComp = reg->try_get<AnimConstructComponent>(bridge.boundEntity)) {
                if (!acComp->enabled) return;
                if (!EditorContext::IsPlaying() && !acComp->playInEditor) return;
                acSyncWithPlayerInPlay_ = acComp->syncWithPlayer;
                compPlayRate            = std::clamp(acComp->playRate, 0.1f, 3.0f);
            }
        }

        bridge.activeConstructName = animConstruct_.name;
        if (const auto* curSt = animConstruct_.FindState(acRuntime_.activeStateId)) {
            bridge.activeStateName = curSt->name;
        }

        if (!acLivePreview_) return;

        // Sync live Player movement (WASD / Gamepad / Jump / Sprint) into Anim Construct during Play Mode!
        if (EditorContext::IsPlaying() && acSyncWithPlayerInPlay_ && reg) {
            bool foundController = false;
            f32  targetNormSpeed = 0.0f;
            bool isGrounded      = true;
            bool isJumping       = false;

            auto view = reg->view<CharacterControllerComponent>();
            for (auto e : view) {
                const auto& cc = view.get<CharacterControllerComponent>(e);
                const f32 horizSpeed = std::sqrt(cc.velocity.x * cc.velocity.x + cc.velocity.z * cc.velocity.z);
                const f32 walkSpeed  = std::max(0.5f, cc.moveSpeed);
                const f32 sprintSpan = std::max(0.5f, walkSpeed * std::max(0.25f, cc.sprintMultiplier - 1.0f));
                if (horizSpeed <= walkSpeed) {
                    targetNormSpeed = 0.45f * (horizSpeed / walkSpeed);
                } else {
                    targetNormSpeed = 0.45f + 0.55f * std::min(1.0f, (horizSpeed - walkSpeed) / sprintSpan);
                }
                isGrounded      = cc.isGrounded;
                isJumping       = (!cc.isGrounded && cc.velocity.y > 0.1f);
                foundController = true;
                break;
            }

            // Fallback: if no CharacterControllerComponent exists yet, let WASD + Shift + Space test locomotion live!
            if (!foundController && !ImGui::GetIO().WantTextInput) {
                const bool moving = ImGui::IsKeyDown(ImGuiKey_W) || ImGui::IsKeyDown(ImGuiKey_A) ||
                                    ImGui::IsKeyDown(ImGuiKey_S) || ImGui::IsKeyDown(ImGuiKey_D);
                const bool sprint = ImGui::IsKeyDown(ImGuiKey_LeftShift) || ImGui::IsKeyDown(ImGuiKey_RightShift);
                const bool jump   = ImGui::IsKeyDown(ImGuiKey_Space);
                targetNormSpeed = moving ? (sprint ? 1.0f : 0.45f) : 0.0f;
                isJumping       = jump;
                isGrounded      = !jump;
            }

            f32& curSpeed = animConstruct_.parameters["Speed"];
            const f32 smooth = 1.0f - std::exp(-12.0f * safeDt);
            curSpeed += (targetNormSpeed - curSpeed) * smooth;
            animConstruct_.parameters["IsGrounded"] = isGrounded ? 1.0f : 0.0f;
            animConstruct_.parameters["IsJumping"]  = isJumping  ? 1.0f : 0.0f;
        }

        acRuntime_.StepAndApply(animConstruct_, reg, safeDt * compPlayRate, acDriveViewportRig_);
    }

    void RenderAnimConstructTab() noexcept {
        // Toolbar
        char acNameBuf[96]{};
        std::snprintf(acNameBuf, sizeof(acNameBuf), "%s", animConstruct_.name.c_str());
        ImGui::SetNextItemWidth(170.0f);
        if (ImGui::InputText("##ACName", acNameBuf, sizeof(acNameBuf))) {
            animConstruct_.name = acNameBuf;
        }
        ImGui::SameLine();
        if (ImGui::Button("+ State")) {
            const f32 ox = 45.0f + static_cast<f32>(animConstruct_.states.size() % 4) * 215.0f;
            const f32 oy = 55.0f + static_cast<f32>(animConstruct_.states.size() / 4) * 115.0f;
            auto& s = animConstruct_.AddState("State_" + std::to_string(animConstruct_.states.size() + 1), ox, oy);
            acSelStateId_ = s.id;
            acSelTransId_ = 0;
        }
        ImGui::SameLine();
        if (ImGui::Button("+ Transition") && animConstruct_.states.size() >= 2) {
            const u32 fromId = acSelStateId_ ? acSelStateId_ : animConstruct_.states[0].id;
            u32 toId = animConstruct_.states[0].id;
            for (const auto& st : animConstruct_.states) {
                if (st.id != fromId) { toId = st.id; break; }
            }
            auto& tr = animConstruct_.AddTransition(fromId, toId, "Speed", Animation::AnimCondOp::Greater, 0.2f, 0.20f);
            acSelTransId_ = tr.id;
            acSelStateId_ = 0;
        }
        ImGui::SameLine();
        if (ImGui::Button("Save .sanimconstruct.json")) {
            std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            const std::string path = (dir / (animConstruct_.name + ".sanimconstruct.json")).generic_string();
            if (animConstruct_.SaveToFile(path)) {
                acStatusMsg_ = "Saved Anim Construct -> " + path;
                ConsolePanel::LogInfo("[AnimConstruct] " + acStatusMsg_);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Load .sanimconstruct.json")) {
            char fileBuf[MAX_PATH] = "";
            OPENFILENAMEA ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.lpstrFilter = "Strata Anim Construct (*.sanimconstruct.json)\0*.sanimconstruct.json\0All Files (*.*)\0*.*\0";
            ofn.lpstrFile   = fileBuf;
            ofn.nMaxFile    = MAX_PATH;
            ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (GetOpenFileNameA(&ofn)) {
                Animation::AnimConstructAsset loaded{};
                if (loaded.LoadFromFile(fileBuf)) {
                    animConstruct_ = std::move(loaded);
                    acRuntime_.ClearCache();
                    acRuntime_.activeStateId = animConstruct_.entryStateId;
                    acSelStateId_ = animConstruct_.entryStateId;
                    acSelTransId_ = 0;
                    // Sync procedural rig layer settings
                    auto& ar = Animation::AutoRigLivePreviewState::Get();
                    ar.procRigSettings.enableFootLockIK    = animConstruct_.proceduralLayer.enableFootLockIK;
                    ar.procRigSettings.enableSpringInertia = animConstruct_.proceduralLayer.enableSpringInertia;
                    acStatusMsg_ = "Loaded Anim Construct: " + std::string(fileBuf);
                    ConsolePanel::LogInfo("[AnimConstruct] " + acStatusMsg_);
                }
            }
        }
        ImGui::SameLine();
        ImGui::Checkbox("Live Preview", &acLivePreview_);
        ImGui::SameLine();
        ImGui::Checkbox("Drive Character in Viewport", &acDriveViewportRig_);
        ImGui::SameLine();
        ImGui::Checkbox("Sync Player (Play Mode)", &acSyncWithPlayerInPlay_);
        if (EditorContext::IsPlaying() && acSyncWithPlayerInPlay_) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.35f, 0.98f, 0.55f, 1.0f), "[PLAY SYNC ACTIVE]");
        }

        // Live Parameter Test Bar + Procedural Rig Layer toggles
        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.45f, 0.90f, 1.0f, 1.0f), "Construct Parameters:");
        for (auto& [pname, pval] : animConstruct_.parameters) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(120.0f);
            StrataUI::SliderFloat(pname.c_str(), &pval, 0.0f, 1.5f);
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90.0f);
        ImGui::InputTextWithHint("##NewACParam", "New param...", acNewParamBuf_, sizeof(acNewParamBuf_));
        ImGui::SameLine();
        if (ImGui::SmallButton("+ Param") && acNewParamBuf_[0] != '\0') {
            animConstruct_.parameters[acNewParamBuf_] = 0.0f;
            acNewParamBuf_[0] = '\0';
        }

        // Procedural Rig post-process bar synced with AutoRigLivePreviewState
        {
            auto& ar = Animation::AutoRigLivePreviewState::Get();
            ImGui::TextDisabled("Procedural Layer:");
            ImGui::SameLine();
            if (ImGui::Checkbox("Foot-Lock IK##AC", &ar.procRigSettings.enableFootLockIK)) {
                animConstruct_.proceduralLayer.enableFootLockIK = ar.procRigSettings.enableFootLockIK;
            }
            ImGui::SameLine();
            if (ImGui::Checkbox("Spring-Damper Inertia##AC", &ar.procRigSettings.enableSpringInertia)) {
                animConstruct_.proceduralLayer.enableSpringInertia = ar.procRigSettings.enableSpringInertia;
            }
            if (acRuntime_.prevStateId != 0) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.35f, 0.95f, 1.0f, 1.0f),
                    "[Cross-Fading %.0f%%]", acRuntime_.GetCrossFadeAlpha() * 100.0f);
            }
        }
        ImGui::Separator();

        const f32 availW  = ImGui::GetContentRegionAvail().x;
        const f32 canvasW = std::max(300.0f, availW * 0.62f);
        const f32 canvasH = std::max(260.0f, ImGui::GetContentRegionAvail().y - 24.0f);

        // Left: Anim Construct Visual State Machine Canvas
        ImGui::BeginChild("##AnimConstructCanvas", ImVec2(canvasW, canvasH), true, ImGuiWindowFlags_NoScrollbar);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 cPos = ImGui::GetCursorScreenPos();
        const ImVec2 cSz  = ImGui::GetContentRegionAvail();

        for (f32 x = 0.0f; x < cSz.x; x += 28.0f)
            dl->AddLine(ImVec2(cPos.x + x, cPos.y), ImVec2(cPos.x + x, cPos.y + cSz.y), IM_COL32(48, 56, 70, 75));
        for (f32 y = 0.0f; y < cSz.y; y += 28.0f)
            dl->AddLine(ImVec2(cPos.x, cPos.y + y), ImVec2(cPos.x + cSz.x, cPos.y + y), IM_COL32(48, 56, 70, 75));

        constexpr f32 kNodeW = 195.0f;
        constexpr f32 kNodeH = 76.0f;

        // Draw transitions
        for (const auto& tr : animConstruct_.transitions) {
            const auto* a = animConstruct_.FindState(tr.fromStateId);
            const auto* b = animConstruct_.FindState(tr.toStateId);
            if (!a || !b) continue;

            ImVec2 p0(cPos.x + a->posX + kNodeW * 0.5f, cPos.y + a->posY + kNodeH * 0.5f);
            ImVec2 p1(cPos.x + b->posX + kNodeW * 0.5f, cPos.y + b->posY + kNodeH * 0.5f);
            const f32 dx = p1.x - p0.x, dy = p1.y - p0.y;
            const f32 len = std::max(std::sqrt(dx * dx + dy * dy), 1.0f);
            const f32 ux = dx / len, uy = dy / len;
            const f32 px = -uy * 10.0f, py = ux * 10.0f;

            const ImVec2 s0(p0.x + px, p0.y + py);
            const ImVec2 s1(p1.x + px, p1.y + py);
            const ImVec2 mid((s0.x + s1.x) * 0.5f, (s0.y + s1.y) * 0.5f);

            const bool selTr  = (acSelTransId_ == tr.id);
            const bool recent = (acRuntime_.lastTransId == tr.id);
            const ImU32 col = selTr ? IM_COL32(255, 225, 70, 255)
                            : recent ? IM_COL32(75, 240, 140, 225) : IM_COL32(155, 180, 215, 190);
            dl->AddLine(s0, s1, col, selTr ? 2.8f : 1.9f);
            dl->AddTriangleFilled(
                ImVec2(mid.x + ux * 8.0f, mid.y + uy * 8.0f),
                ImVec2(mid.x - ux * 5.0f - uy * 5.0f, mid.y - uy * 5.0f + ux * 5.0f),
                ImVec2(mid.x - ux * 5.0f + uy * 5.0f, mid.y - uy * 5.0f - ux * 5.0f), col);

            ImGui::PushID(static_cast<int>(20000 + tr.id));
            ImGui::SetCursorScreenPos(ImVec2(mid.x - 10.0f, mid.y - 10.0f));
            if (ImGui::InvisibleButton("##acTrBtn", ImVec2(20.0f, 20.0f))) {
                acSelTransId_ = tr.id;
                acSelStateId_ = 0;
            }
            ImGui::PopID();
        }

        // Draw states
        for (auto& s : animConstruct_.states) {
            ImGui::PushID(static_cast<int>(10000 + s.id));
            const ImVec2 nMin(cPos.x + s.posX, cPos.y + s.posY);
            const ImVec2 nMax(nMin.x + kNodeW, nMin.y + kNodeH);

            const bool isActive = (acRuntime_.activeStateId == s.id);
            const bool isPrev   = (acRuntime_.prevStateId == s.id);
            const bool isEntry  = (animConstruct_.entryStateId == s.id);
            const bool isSel    = (acSelStateId_ == s.id);

            const ImU32 hdrCol = isEntry ? IM_COL32(45, 130, 120, 245) : IM_COL32(45, 105, 170, 245);
            const ImU32 brdCol = isActive ? IM_COL32(70, 245, 125, 255)
                               : isPrev   ? IM_COL32(70, 210, 255, 235)
                               : isSel    ? IM_COL32(255, 225, 70, 255) : IM_COL32(95, 105, 125, 210);

            dl->AddRectFilled(nMin, nMax, IM_COL32(24, 28, 36, 242), 6.0f);
            dl->AddRectFilled(nMin, ImVec2(nMax.x, nMin.y + 22.0f), hdrCol, 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(nMin, nMax, brdCol, 6.0f, 0, (isActive || isSel) ? 2.5f : 1.0f);

            const std::string title = isEntry ? (s.name + " [Entry]") : s.name;
            dl->AddText(ImVec2(nMin.x + 8.0f, nMin.y + 4.0f), IM_COL32(248, 250, 255, 255), title.c_str());

            const std::string clipLabel = s.clipPath.empty()
                ? "(No clip assigned)"
                : std::filesystem::path(s.clipPath).filename().string();
            dl->AddText(ImVec2(nMin.x + 8.0f, nMin.y + 28.0f),
                s.clipPath.empty() ? IM_COL32(145, 150, 165, 200) : IM_COL32(180, 230, 205, 255),
                clipLabel.c_str());

            if (isActive) {
                const f32 ratio = acRuntime_.GetActiveNormalizedRatio(animConstruct_);
                const ImVec2 barMin(nMin.x + 8.0f, nMax.y - 12.0f);
                const ImVec2 barMax(nMax.x - 8.0f, nMax.y - 6.0f);
                dl->AddRectFilled(barMin, barMax, IM_COL32(45, 52, 65, 220), 2.0f);
                dl->AddRectFilled(barMin, ImVec2(barMin.x + (barMax.x - barMin.x) * ratio, barMax.y),
                                  IM_COL32(70, 245, 125, 245), 2.0f);
            }

            ImGui::SetCursorScreenPos(nMin);
            ImGui::InvisibleButton("##acStateNode", ImVec2(kNodeW, kNodeH));
            if (ImGui::IsItemClicked()) {
                acSelStateId_ = s.id;
                acSelTransId_ = 0;
            }
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                const ImVec2 d = ImGui::GetIO().MouseDelta;
                s.posX = std::max(4.0f, s.posX + d.x);
                s.posY = std::max(4.0f, s.posY + d.y);
            }
            ImGui::PopID();
        }
        ImGui::EndChild();

        ImGui::SameLine();

        // Right: Selected State / Transition Inspector
        ImGui::BeginChild("##AnimConstructProps", ImVec2(0.0f, canvasH), true);
        if (auto* s = animConstruct_.FindState(acSelStateId_)) {
            ImGui::TextColored(ImVec4(0.45f, 0.90f, 1.0f, 1.0f), "Anim Construct State");
            char nBuf[64]{}; std::snprintf(nBuf, sizeof(nBuf), "%s", s->name.c_str());
            if (ImGui::InputText("State Name", nBuf, sizeof(nBuf))) s->name = nBuf;
            StrataUI::SliderFloat("Play Rate", &s->playRate, 0.1f, 3.0f);
            ImGui::Checkbox("Loop", &s->loop);
            if (ImGui::SmallButton("Set as Entry State")) {
                animConstruct_.entryStateId = s->id;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Jump To State")) {
                acRuntime_.activeStateId = s->id;
                acRuntime_.activeTimeSec = 0.0f;
            }

            ImGui::Separator();
            ImGui::TextUnformatted("Assigned Clip (.sanim.json):");
            ImGui::TextWrapped("%s", s->clipPath.empty() ? "<None>" : s->clipPath.c_str());

            if (ImGui::Button("Assign .sanim.json Clip")) {
                char fileBuf[MAX_PATH] = "";
                OPENFILENAMEA ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.lpstrFilter = "Strata Animation (*.sanim.json)\0*.sanim.json\0All Files (*.*)\0*.*\0";
                ofn.lpstrFile   = fileBuf;
                ofn.nMaxFile    = MAX_PATH;
                ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                if (GetOpenFileNameA(&ofn)) {
                    s->clipPath = fileBuf;
                    acRuntime_.clipCachePaths.erase(s->id);
                    acStatusMsg_ = "Assigned clip to '" + s->name + "': " + std::filesystem::path(fileBuf).filename().string();
                }
            }
            if (ImGui::Button("Import .glb/.fbx/.bvh -> State")) {
                char fileBuf[MAX_PATH] = "";
                OPENFILENAMEA ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.lpstrFilter = "Animation Files (*.glb;*.gltf;*.fbx;*.bvh)\0*.glb;*.gltf;*.fbx;*.bvh\0All Files (*.*)\0*.*\0";
                ofn.lpstrFile   = fileBuf;
                ofn.nMaxFile    = MAX_PATH;
                ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                if (GetOpenFileNameA(&ofn)) {
                    const auto& ar = Animation::AutoRigLivePreviewState::Get();
                    const Animation::SkeletonAsset skel = ar.skeleton.bones.empty()
                        ? Animation::SkeletonAsset::CreateDefaultStrataHumanoid()
                        : ar.skeleton;
                    Animation::StrataAnimClip retargeted{};
                    auto rep = Assets::StrataRetargeter::RetargetFile(fileBuf, skel, retargeted, 30.0f);
                    if (rep.success) {
                        Assets::StrataRetargeter::ApplyOneEuroFilterToClip(retargeted, 1.4f, 0.08f);
                        std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
                        std::error_code ec;
                        std::filesystem::create_directories(dir, ec);
                        const std::string savedPath = (dir / (retargeted.name + ".sanim.json")).generic_string();
                        if (retargeted.SaveToFile(savedPath)) {
                            s->clipPath = savedPath;
                            acRuntime_.clipCachePaths.erase(s->id);
                            acStatusMsg_ = "Imported & bound to '" + s->name + "': " + rep.message;
                            ConsolePanel::LogInfo("[AnimConstruct] " + acStatusMsg_);
                        }
                    } else {
                        acStatusMsg_ = "Import failed: " + rep.message;
                        ConsolePanel::LogWarning("[AnimConstruct] " + acStatusMsg_);
                    }
                }
            }
            if (animConstruct_.states.size() > 1 && ImGui::SmallButton("Delete State")) {
                const u32 delId = s->id;
                animConstruct_.transitions.erase(
                    std::remove_if(animConstruct_.transitions.begin(), animConstruct_.transitions.end(),
                        [delId](const auto& tr) { return tr.fromStateId == delId || tr.toStateId == delId; }),
                    animConstruct_.transitions.end());
                animConstruct_.states.erase(
                    std::remove_if(animConstruct_.states.begin(), animConstruct_.states.end(),
                        [delId](const auto& st) { return st.id == delId; }),
                    animConstruct_.states.end());
                acSelStateId_ = animConstruct_.states.empty() ? 0 : animConstruct_.states[0].id;
            }
        } else if (acSelTransId_ != 0) {
            for (size_t i = 0; i < animConstruct_.transitions.size(); ++i) {
                auto& tr = animConstruct_.transitions[i];
                if (tr.id != acSelTransId_) continue;
                ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.35f, 1.0f), "Transition #%u", tr.id);
                char pBuf[48]{}; std::snprintf(pBuf, sizeof(pBuf), "%s", tr.paramName.c_str());
                if (ImGui::InputText("Parameter", pBuf, sizeof(pBuf))) tr.paramName = pBuf;
                const char* ops[] = { ">", "<", "==", "!=" };
                int opIdx = static_cast<int>(tr.op);
                if (ImGui::Combo("Condition", &opIdx, ops, 4)) tr.op = static_cast<Animation::AnimCondOp>(opIdx);
                StrataUI::SliderFloat("Threshold", &tr.threshold, -1.0f, 10.0f);
                StrataUI::SliderFloat("Cross-Fade (s)", &tr.blendDurationSec, 0.02f, 1.0f);
                ImGui::Checkbox("Inertialization", &tr.useInertialization);
                if (ImGui::Button("Delete Transition")) {
                    animConstruct_.transitions.erase(animConstruct_.transitions.begin() + static_cast<ptrdiff_t>(i));
                    acSelTransId_ = 0;
                }
                break;
            }
        } else {
            ImGui::TextDisabled("Select a State or Transition arrow to edit.");
        }
        ImGui::EndChild();

        if (!acStatusMsg_.empty()) {
            ImGui::TextDisabled("%s", acStatusMsg_.c_str());
        }
    }

    void RenderLegacyStateGraphTab() noexcept {

        // Live state machine preview step + Anim Notify dispatch into SignalBus
        if (livePreview_) {
            const f32 dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
            std::vector<std::string> fired;
            graph_.EvaluateStep(dt, liveParams_, activeStateId_, activeStateRatio_, fired, &lastTransitionId_);
            for (const auto& ev : fired) {
                LogicGraph::SignalBus::Get().Emit(ev);
                lastNotifyText_ = ev;
                notifyFlashTimer_ = 0.6f;
            }
            if (notifyFlashTimer_ > 0.0f) notifyFlashTimer_ = std::max(0.0f, notifyFlashTimer_ - dt);
        }

        // Toolbar
        if (ImGui::Button("+ Add State")) {
            PushUndo();
            f32 ox = 80.0f + static_cast<f32>(graph_.states.size() % 4) * 210.0f;
            f32 oy = 60.0f + static_cast<f32>(graph_.states.size() / 4) * 110.0f;
            auto& s = graph_.AddState("State_" + std::to_string(graph_.states.size() + 1), ox, oy);
            selectedStateId_ = s.id;
            selectedTransId_ = 0;
        }
        ImGui::SameLine();
        if (ImGui::Button("+ Add Transition") && graph_.states.size() >= 2) {
            PushUndo();
            u32 fromId = selectedStateId_ ? selectedStateId_ : graph_.states[0].id;
            u32 toId   = (graph_.states[0].id != fromId) ? graph_.states[0].id : graph_.states[1].id;
            auto& tr = graph_.AddTransition(fromId, toId, "Speed", Anim::TransitionOp::Greater, 0.2f);
            selectedTransId_ = tr.id;
            selectedStateId_ = 0;
        }
        ImGui::SameLine();
        if (ImGui::Button("Save .sanim3d.json")) {
            std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            std::string path = (dir / (graph_.name + ".sanim3d.json")).string();
            if (graph_.SaveToFile(path)) {
                ConsolePanel::LogInfo("[3D Anim Studio] Saved: " + path);
            }
        }
        ImGui::SameLine();
        ImGui::Checkbox("Live Preview", &livePreview_);
        if (notifyFlashTimer_ > 0.0f) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "[Notify Fired: %s]", lastNotifyText_.c_str());
        }

        ImGui::Separator();

        // Live Parameter Test Bar (drives state machine & BlendSpace1D in real time!)
        ImGui::TextUnformatted("Live Parameters:");
        for (auto& [pname, pval] : liveParams_) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(135.0f);
            StrataUI::SliderFloat(pname.c_str(), &pval, 0.0f, 1.0f);
        }
        ImGui::Separator();

        const f32 availW = ImGui::GetContentRegionAvail().x;
        const f32 canvasW = std::max(280.0f, availW * 0.64f);

        // Left: State Machine Canvas
        ImGui::BeginChild("##Anim3DCanvas", ImVec2(canvasW, 330.0f), true, ImGuiWindowFlags_NoScrollbar);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 cPos = ImGui::GetCursorScreenPos();
        const ImVec2 cSz  = ImGui::GetContentRegionAvail();

        for (f32 x = 0.0f; x < cSz.x; x += 28.0f)
            dl->AddLine(ImVec2(cPos.x + x, cPos.y), ImVec2(cPos.x + x, cPos.y + cSz.y), IM_COL32(52, 58, 70, 75));
        for (f32 y = 0.0f; y < cSz.y; y += 28.0f)
            dl->AddLine(ImVec2(cPos.x, cPos.y + y), ImVec2(cPos.x + cSz.x, cPos.y + y), IM_COL32(52, 58, 70, 75));

        constexpr f32 kNodeW = 190.0f;
        constexpr f32 kNodeH = 74.0f;

        // Draw transitions (directed arrows with clickable midpoint badge)
        for (const auto& tr : graph_.transitions) {
            const auto* a = graph_.FindState(tr.fromStateId);
            const auto* b = graph_.FindState(tr.toStateId);
            if (!a || !b) continue;

            ImVec2 p0(cPos.x + a->posX + kNodeW * 0.5f, cPos.y + a->posY + kNodeH * 0.5f);
            ImVec2 p1(cPos.x + b->posX + kNodeW * 0.5f, cPos.y + b->posY + kNodeH * 0.5f);
            f32 dx = p1.x - p0.x, dy = p1.y - p0.y;
            f32 len = std::max(std::sqrt(dx * dx + dy * dy), 1.0f);
            f32 ux = dx / len, uy = dy / len;
            f32 px = -uy * 10.0f, py = ux * 10.0f; // slight offset so bidirectional arrows don't overlap

            ImVec2 s0(p0.x + px, p0.y + py);
            ImVec2 s1(p1.x + px, p1.y + py);
            ImVec2 mid((s0.x + s1.x) * 0.5f, (s0.y + s1.y) * 0.5f);

            const bool selTr = (selectedTransId_ == tr.id);
            const bool recent = (lastTransitionId_ == tr.id);
            const ImU32 col = selTr ? IM_COL32(255, 225, 70, 255)
                            : recent ? IM_COL32(80, 235, 130, 220) : IM_COL32(165, 185, 215, 190);
            dl->AddLine(s0, s1, col, selTr ? 2.8f : 1.9f);
            dl->AddTriangleFilled(
                ImVec2(mid.x + ux * 8.0f, mid.y + uy * 8.0f),
                ImVec2(mid.x - ux * 5.0f - uy * 5.0f, mid.y - uy * 5.0f + ux * 5.0f),
                ImVec2(mid.x - ux * 5.0f + uy * 5.0f, mid.y - uy * 5.0f - ux * 5.0f), col);

            ImGui::PushID(static_cast<int>(5000 + tr.id));
            ImGui::SetCursorScreenPos(ImVec2(mid.x - 10.0f, mid.y - 10.0f));
            if (ImGui::InvisibleButton("##trBtn", ImVec2(20.0f, 20.0f))) {
                selectedTransId_ = tr.id;
                selectedStateId_ = 0;
            }
            ImGui::PopID();
        }

        // Draw state nodes
        for (auto& s : graph_.states) {
            ImGui::PushID(static_cast<int>(s.id));
            ImVec2 nMin(cPos.x + s.posX, cPos.y + s.posY);
            ImVec2 nMax(nMin.x + kNodeW, nMin.y + kNodeH);

            const bool isActive = (activeStateId_ == s.id);
            const bool isSel    = (selectedStateId_ == s.id);
            const ImU32 hdrCol  = s.useBlendSpace1D ? IM_COL32(130, 75, 165, 240) : IM_COL32(45, 115, 170, 240);
            const ImU32 brdCol  = isActive ? IM_COL32(70, 245, 125, 255)
                                : isSel    ? IM_COL32(255, 225, 70, 255) : IM_COL32(95, 105, 125, 210);

            dl->AddRectFilled(nMin, nMax, IM_COL32(26, 30, 38, 240), 6.0f);
            dl->AddRectFilled(nMin, ImVec2(nMax.x, nMin.y + 22.0f), hdrCol, 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(nMin, nMax, brdCol, 6.0f, 0, (isActive || isSel) ? 2.5f : 1.0f);

            dl->AddText(ImVec2(nMin.x + 8.0f, nMin.y + 4.0f), IM_COL32(248, 250, 255, 255), s.name.c_str());
            dl->AddText(ImVec2(nMin.x + 8.0f, nMin.y + 28.0f), IM_COL32(180, 195, 215, 255),
                        s.useBlendSpace1D ? "1D Blend Space" : ("Clip: " + s.clipName).c_str());

            // Live playback progress bar on active state
            if (isActive) {
                ImVec2 barMin(nMin.x + 8.0f, nMax.y - 12.0f);
                ImVec2 barMax(nMax.x - 8.0f, nMax.y - 6.0f);
                dl->AddRectFilled(barMin, barMax, IM_COL32(45, 52, 65, 220), 2.0f);
                dl->AddRectFilled(barMin, ImVec2(barMin.x + (barMax.x - barMin.x) * activeStateRatio_, barMax.y),
                                  IM_COL32(70, 245, 125, 240), 2.0f);
            }

            ImGui::SetCursorScreenPos(nMin);
            ImGui::InvisibleButton("##stateNode", ImVec2(kNodeW, kNodeH));
            if (ImGui::IsItemClicked()) {
                selectedStateId_ = s.id;
                selectedTransId_ = 0;
            }
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                ImVec2 d = ImGui::GetIO().MouseDelta;
                s.posX = std::max(4.0f, s.posX + d.x);
                s.posY = std::max(4.0f, s.posY + d.y);
            }
            ImGui::PopID();
        }
        ImGui::EndChild();

        ImGui::SameLine();

        // Right: Selected State / Transition Inspector
        ImGui::BeginChild("##Anim3DProps", ImVec2(0.0f, 330.0f), true);
        if (auto* s = graph_.FindState(selectedStateId_)) {
            ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "State: %s", s->name.c_str());
            char nBuf[64]{}; std::snprintf(nBuf, sizeof(nBuf), "%s", s->name.c_str());
            if (ImGui::InputText("Name", nBuf, sizeof(nBuf))) s->name = nBuf;
            char cBuf[64]{}; std::snprintf(cBuf, sizeof(cBuf), "%s", s->clipName.c_str());
            if (ImGui::InputText("Clip Name", cBuf, sizeof(cBuf))) s->clipName = cBuf;
            StrataUI::SliderInt("Clip Index", &s->clipIndex, 0, 32);
            StrataUI::SliderFloat("Duration (s)", &s->durationSec, 0.1f, 5.0f);
            StrataUI::SliderFloat("Speed", &s->playbackSpeed, 0.1f, 3.0f);
            ImGui::Checkbox("Looping", &s->looping);
            ImGui::Checkbox("Use 1D Blend Space", &s->useBlendSpace1D);
            if (s->useBlendSpace1D) {
                ImGui::TextDisabled("Blend Points (%zu) driven by '%s'", s->blendPoints.size(), s->blendParamName.c_str());
            }

            ImGui::Separator();
            ImGui::TextUnformatted("Anim Notifies:");
            if (ImGui::SmallButton("+ Add Notify")) {
                PushUndo();
                graph_.notifies.push_back({ s->id, 0.5f, "NotifyEvent" });
            }
            for (size_t i = 0; i < graph_.notifies.size(); ++i) {
                auto& nf = graph_.notifies[i];
                if (nf.stateId != s->id) continue;
                ImGui::PushID(static_cast<int>(9000 + i));
                char eBuf[48]{}; std::snprintf(eBuf, sizeof(eBuf), "%s", nf.eventName.c_str());
                ImGui::SetNextItemWidth(110.0f);
                if (ImGui::InputText("##ev", eBuf, sizeof(eBuf))) nf.eventName = eBuf;
                ImGui::SameLine();
                ImGui::SetNextItemWidth(80.0f);
                StrataUI::SliderFloat("##t", &nf.timeRatio, 0.0f, 1.0f);
                ImGui::PopID();
            }
        } else if (selectedTransId_ != 0) {
            for (size_t i = 0; i < graph_.transitions.size(); ++i) {
                auto& tr = graph_.transitions[i];
                if (tr.id != selectedTransId_) continue;
                ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.35f, 1.0f), "Transition #%u", tr.id);
                char pBuf[48]{}; std::snprintf(pBuf, sizeof(pBuf), "%s", tr.paramName.c_str());
                if (ImGui::InputText("Parameter", pBuf, sizeof(pBuf))) tr.paramName = pBuf;
                const char* ops[] = { ">", "<", "==", "!=" };
                int opIdx = static_cast<int>(tr.op);
                if (ImGui::Combo("Condition", &opIdx, ops, 4)) tr.op = static_cast<Anim::TransitionOp>(opIdx);
                StrataUI::SliderFloat("Threshold", &tr.threshold, -1.0f, 10.0f);
                StrataUI::SliderFloat("Blend Sec", &tr.blendDuration, 0.02f, 1.0f);
                ImGui::Checkbox("Inertialization (Zero Pop)", &tr.useInertialization);
                if (ImGui::Button("Delete Transition")) {
                    PushUndo();
                    graph_.transitions.erase(graph_.transitions.begin() + static_cast<ptrdiff_t>(i));
                    selectedTransId_ = 0;
                }
                break;
            }
        } else {
            ImGui::TextDisabled("Select a State or Transition arrow to edit.");
        }
        ImGui::EndChild();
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
    }
    void Redo() {
        if (redoStack_.empty()) return;
        undoStack_.push_back(graph_);
        graph_ = std::move(redoStack_.back());
        redoStack_.pop_back();
    }

    Anim::Anim3DGraphAsset               graph_;
    std::vector<Anim::Anim3DGraphAsset>  undoStack_;
    std::vector<Anim::Anim3DGraphAsset>  redoStack_;
    std::unordered_map<std::string, f32> liveParams_;
    u32  activeStateId_    = 1;
    f32  activeStateRatio_ = 0.0f;
    u32  selectedStateId_  = 1;
    u32  selectedTransId_  = 0;
    u32  lastTransitionId_ = 0;
    bool livePreview_      = true;
    std::string lastNotifyText_;
    f32  notifyFlashTimer_ = 0.0f;

    // Strata Anim Construct (.sanimconstruct.json) state
    Animation::AnimConstructAsset   animConstruct_;
    Animation::AnimConstructRuntime acRuntime_;
    u32  acSelStateId_       = 1;
    u32  acSelTransId_       = 0;
    bool acLivePreview_          = true;
    bool acDriveViewportRig_     = true;
    bool acSyncWithPlayerInPlay_ = true;
    char acNewParamBuf_[48]      = "";
    std::string acStatusMsg_;
};

} // namespace StrataEngine
