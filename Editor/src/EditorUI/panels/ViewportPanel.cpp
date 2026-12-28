#include "EditorUI/panels/ViewportPanel.hpp"
#include "Animation/StrataAutoRigger.hpp"
#include "Assets/MaterialAssetManager.hpp"
#include "Audio/AudioDSPSystem.hpp"
#include "Core/InputMap.hpp"
#include "Core/RuntimeHudOverlay.hpp"
#include "Gameplay/SaveAndLevelSystem.hpp"
#include "Memory/FrameAllocator.hpp"
#include "EditorUI/panels/viewport/ViewportOverlays.hpp"
#include "EditorUI/panels/viewport/ViewportPicking.hpp"
#include "Editor/EditorContext.hpp"
#include "Editor/EditorHistory.hpp"
#include "Renderer/CinematicCameraSettings.hpp"
#include "Renderer/EnvironmentSettings.hpp"
#include "Renderer/PostProcessSettings.hpp"

#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>

namespace StrataEngine {

using namespace ViewportDetail;

namespace {

bool EndsWithCI(const std::string& text, const std::string& suffix) {
    if (suffix.size() > text.size()) return false;
    for (size_t i = 0; i < suffix.size(); ++i) {
        const unsigned char a = static_cast<unsigned char>(text[text.size() - suffix.size() + i]);
        const unsigned char b = static_cast<unsigned char>(suffix[i]);
        if (std::tolower(a) != std::tolower(b)) return false;
    }
    return true;
}

void DrawQuickAntiAliasingSelector() {
    auto& pp = Renderer::GetGlobalPostProcessSettings();
    const char* aaShortNames[] = {
        "AA: Off",
        "AA: FXAA",
        "AA: MLAA",
        "AA: SMAA",
        "AA: SSAA",
        "AA: MSAA",
        "AA: CSAA"
    };
    int aaIdx = static_cast<int>(pp.aaMode);
    ImGui::SetNextItemWidth(92.0f);
    if (ImGui::Combo("##QuickAA", &aaIdx, aaShortNames, 7)) {
        pp.aaMode = static_cast<Renderer::AntiAliasingMode>(aaIdx);
    }
}

} // namespace

ViewportPanel::~ViewportPanel() { Shutdown(); }

bool ViewportPanel::Initialize(u32 width, u32 height) {
    return sceneRenderer_.Initialize(width, height);
}

void ViewportPanel::Shutdown() noexcept {
    sceneRenderer_.Shutdown();
}

void ViewportPanel::FocusOnSelected() noexcept {
    camera_.FocusOnSelected(EditorContext::GetRegistry());
}

void ViewportPanel::PerformPicking(f32 mouseX, f32 mouseY) noexcept {
    auto* reg = EditorContext::GetRegistry();
    if (!reg || imageWidth_ <= 1.0f || imageHeight_ <= 1.0f) return;

    const f32 u = (mouseX - imageMinX_) / imageWidth_;
    const f32 v = (mouseY - imageMinY_) / imageHeight_;
    if (u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f) {
        const Mat4& pickVp = sceneRenderer_.HasLastRenderedViewProj()
            ? sceneRenderer_.GetLastRenderedViewProj()
            : lastViewProj_;
        const entt::entity gpuHit = sceneRenderer_.PickEntityGpu(
            reg, pickVp, u, v,
            [&](entt::entity e) {
                if (IsHiddenOrLockedRecursive(reg, e)) return false;
                if (IsPureGroupContainer(reg, e)) return false;
                return PassesSelectionFilter(reg, e, selectionFilter_);
            });

        if (gpuHit != entt::null) {
            entt::entity chosen = gpuHit;
            const entt::entity editingGroup   = EditorContext::GetEditingGroup();
            const entt::entity enclosingGroup = EditorContext::FindEnclosingGroup(chosen);
            if (enclosingGroup != entt::null) {
                if (editingGroup != enclosingGroup) chosen = enclosingGroup;
            } else if (editingGroup != entt::null) {
                EditorContext::ExitEditingGroup();
            }

            if (ImGui::GetIO().KeyCtrl) EditorContext::ToggleEntitySelection(chosen);
            else EditorContext::SetSelectedEntity(chosen);
            return;
        }
    }

    // Fallback for 2D billboard sprites or empty-space click
    PickEntityInViewport(
        reg,
        camera_.position,
        lastViewProj_,
        imageMinX_,
        imageMinY_,
        imageWidth_,
        imageHeight_,
        mouseX,
        mouseY,
        selectionFilter_
    );
}

void ViewportPanel::ComputeTargetResolution(f32 availW, f32 availH, u32& outW, u32& outH) const noexcept {
    u32 baseW = static_cast<u32>(std::max(0.0f, availW));
    u32 baseH = static_cast<u32>(std::max(0.0f, availH));

    switch (resPreset_) {
        case ResolutionPreset::HD720:      baseW = 1280u; baseH = 720u;  break;
        case ResolutionPreset::FHD1080:    baseW = 1920u; baseH = 1080u; break;
        case ResolutionPreset::QHD1440:    baseW = 2560u; baseH = 1440u; break;
        case ResolutionPreset::UHD4K:      baseW = 3840u; baseH = 2160u; break;
        case ResolutionPreset::Square1024: baseW = 1024u; baseH = 1024u; break;
        case ResolutionPreset::Custom:
            baseW = std::clamp(customResWidth_,  64u, 16384u);
            baseH = std::clamp(customResHeight_, 64u, 16384u);
            break;
        case ResolutionPreset::Auto:
        default:
            break;
    }

    const f32 scale = std::clamp(screenPercentage_, 25.0f, 200.0f) * 0.01f;
    outW = std::clamp(static_cast<u32>(std::round(static_cast<f32>(baseW) * scale)), 64u, 16384u);
    outH = std::clamp(static_cast<u32>(std::round(static_cast<f32>(baseH) * scale)), 64u, 16384u);
}

void ViewportPanel::RenderResolutionControl(const char* popupId) noexcept {
    char btnLabel[48] = {};
    switch (resPreset_) {
        case ResolutionPreset::Auto:       std::snprintf(btnLabel, sizeof(btnLabel), "Res: Auto");  break;
        case ResolutionPreset::HD720:      std::snprintf(btnLabel, sizeof(btnLabel), "Res: 720p");  break;
        case ResolutionPreset::FHD1080:    std::snprintf(btnLabel, sizeof(btnLabel), "Res: 1080p"); break;
        case ResolutionPreset::QHD1440:    std::snprintf(btnLabel, sizeof(btnLabel), "Res: 1440p"); break;
        case ResolutionPreset::UHD4K:      std::snprintf(btnLabel, sizeof(btnLabel), "Res: 4K");    break;
        case ResolutionPreset::Square1024: std::snprintf(btnLabel, sizeof(btnLabel), "Res: 1024");  break;
        case ResolutionPreset::Custom:
            std::snprintf(btnLabel, sizeof(btnLabel), "Res: %ux%u", customResWidth_, customResHeight_);
            break;
    }

    if (ImGui::Button(btnLabel)) {
        ImGui::OpenPopup(popupId);
    }

    if (ImGui::BeginPopup(popupId)) {
        ImGui::TextDisabled("Viewport Resolution");
        ImGui::SameLine();
        if (ImGui::Button("Select")) ImGui::OpenPopup("ViewportSelectFilterPopup");
        if (ImGui::BeginPopup("ViewportSelectFilterPopup")) {
            ImGui::TextDisabled("Selection Filter");
            ImGui::Separator();
            ImGui::Checkbox("Meshes & Props",  &selectionFilter_.meshes);
            ImGui::Checkbox("Sprites 2D",      &selectionFilter_.sprites2D);
            ImGui::Checkbox("Lights",          &selectionFilter_.lights);
            ImGui::Checkbox("Cameras",         &selectionFilter_.cameras);
            ImGui::Checkbox("Terrain",         &selectionFilter_.terrain);
            ImGui::Checkbox("Triggers",        &selectionFilter_.triggers);
            ImGui::Checkbox("Characters / AI", &selectionFilter_.charactersAI);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        {
            const bool wasGameView = gameView_;
            if (wasGameView) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.52f, 0.30f, 1.0f));
            if (ImGui::Button(wasGameView ? "Game View (G): ON" : "Game View (G)")) gameView_ = !gameView_;
            if (wasGameView) ImGui::PopStyleColor();
        }

        ImGui::Separator();

        const char* presetNames[] = {
            "Auto (Fit Window)",
            "HD 720p (1280x720)",
            "Full HD 1080p (1920x1080)",
            "QHD 1440p (2560x1440)",
            "4K UHD (3840x2160)",
            "Square (1024x1024)",
            "Custom"
        };

        for (u32 i = 0; i < 7u; ++i) {
            const bool selected = (static_cast<u32>(resPreset_) == i);
            if (ImGui::Selectable(presetNames[i], selected, ImGuiSelectableFlags_NoAutoClosePopups)) {
                resPreset_ = static_cast<ResolutionPreset>(i);
            }
        }

        if (resPreset_ == ResolutionPreset::Custom) {
            ImGui::SameLine();
        if (ImGui::Button("Select")) ImGui::OpenPopup("ViewportSelectFilterPopup");
        if (ImGui::BeginPopup("ViewportSelectFilterPopup")) {
            ImGui::TextDisabled("Selection Filter");
            ImGui::Separator();
            ImGui::Checkbox("Meshes & Props",  &selectionFilter_.meshes);
            ImGui::Checkbox("Sprites 2D",      &selectionFilter_.sprites2D);
            ImGui::Checkbox("Lights",          &selectionFilter_.lights);
            ImGui::Checkbox("Cameras",         &selectionFilter_.cameras);
            ImGui::Checkbox("Terrain",         &selectionFilter_.terrain);
            ImGui::Checkbox("Triggers",        &selectionFilter_.triggers);
            ImGui::Checkbox("Characters / AI", &selectionFilter_.charactersAI);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        {
            const bool wasGameView = gameView_;
            if (wasGameView) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.52f, 0.30f, 1.0f));
            if (ImGui::Button(wasGameView ? "Game View (G): ON" : "Game View (G)")) gameView_ = !gameView_;
            if (wasGameView) ImGui::PopStyleColor();
        }

        ImGui::Separator();
            int w = static_cast<int>(customResWidth_);
            int h = static_cast<int>(customResHeight_);
            ImGui::SetNextItemWidth(110.0f);
            if (ImGui::InputInt("Width", &w, 64, 256)) {
                customResWidth_ = static_cast<u32>(std::clamp(w, 64, 4096));
            }
            ImGui::SetNextItemWidth(110.0f);
            if (ImGui::InputInt("Height", &h, 64, 256)) {
                customResHeight_ = static_cast<u32>(std::clamp(h, 64, 4096));
            }
        }

        ImGui::SameLine();
        if (ImGui::Button("Select")) ImGui::OpenPopup("ViewportSelectFilterPopup");
        if (ImGui::BeginPopup("ViewportSelectFilterPopup")) {
            ImGui::TextDisabled("Selection Filter");
            ImGui::Separator();
            ImGui::Checkbox("Meshes & Props",  &selectionFilter_.meshes);
            ImGui::Checkbox("Sprites 2D",      &selectionFilter_.sprites2D);
            ImGui::Checkbox("Lights",          &selectionFilter_.lights);
            ImGui::Checkbox("Cameras",         &selectionFilter_.cameras);
            ImGui::Checkbox("Terrain",         &selectionFilter_.terrain);
            ImGui::Checkbox("Triggers",        &selectionFilter_.triggers);
            ImGui::Checkbox("Characters / AI", &selectionFilter_.charactersAI);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        {
            const bool wasGameView = gameView_;
            if (wasGameView) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.52f, 0.30f, 1.0f));
            if (ImGui::Button(wasGameView ? "Game View (G): ON" : "Game View (G)")) gameView_ = !gameView_;
            if (wasGameView) ImGui::PopStyleColor();
        }

        ImGui::Separator();
        ImGui::SetNextItemWidth(160.0f);
        StrataUI::SliderFloat("Scale %", &screenPercentage_, 25.0f, 200.0f, "%.0f%%");
        if (ImGui::SmallButton("100%")) {
            screenPercentage_ = 100.0f;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("Active RT: %ux%u", sceneRenderer_.GetWidth(), sceneRenderer_.GetHeight());

        ImGui::EndPopup();
    }
}

void ViewportPanel::UpdateCamera(f32 deltaTime) noexcept {
    Memory::GetGlobalFrameAllocator().Reset();

    if (pendingResizeWidth_ >= 64u && pendingResizeHeight_ >= 64u) {
        sceneRenderer_.Resize(pendingResizeWidth_, pendingResizeHeight_);
        pendingResizeWidth_  = 0;
        pendingResizeHeight_ = 0;
    }

    const auto action = camera_.UpdateNavigation(deltaTime, isHovered_, gizmo_.IsActive());
    switch (action) {
        case CameraShortcutAction::ModeTranslate: gizmo_.mode = GizmoMode::Translate; break;
        case CameraShortcutAction::ModeRotate:    gizmo_.mode = GizmoMode::Rotate;    break;
        case CameraShortcutAction::ModeScale:     gizmo_.mode = GizmoMode::Scale;     break;
        case CameraShortcutAction::FocusSelected: FocusOnSelected();                  break;
        case CameraShortcutAction::None:
        default: break;
    }

    // Ensure W/E/R switch Gizmo mode and G toggles Game View (hide all editor icons & debugs)
    if (!EditorContext::IsPlaying() && !ImGui::GetIO().WantTextInput && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
        if (ImGui::IsKeyPressed(ImGuiKey_W)) gizmo_.mode = GizmoMode::Translate;
        if (ImGui::IsKeyPressed(ImGuiKey_E)) gizmo_.mode = GizmoMode::Rotate;
        if (ImGui::IsKeyPressed(ImGuiKey_R)) gizmo_.mode = GizmoMode::Scale;
        if (ImGui::IsKeyPressed(ImGuiKey_G)) gameView_   = !gameView_;
    }

    Audio::AudioDSPSystem::Get().UpdateListener(camera_.position, camera_.GetForward(), camera_.GetRight());
}

void ViewportPanel::UpdateCameraEmbedded(f32 deltaTime) noexcept {
    if (sceneRenderer_.IsInitialized() && pendingResizeWidth_ >= 64u && pendingResizeHeight_ >= 64u) {
        sceneRenderer_.Resize(pendingResizeWidth_, pendingResizeHeight_);
        pendingResizeWidth_  = 0;
        pendingResizeHeight_ = 0;
    }

    const auto action = camera_.UpdateNavigation(deltaTime, isHovered_, gizmo_.IsActive());
    switch (action) {
        case CameraShortcutAction::ModeTranslate: gizmo_.mode = GizmoMode::Translate; break;
        case CameraShortcutAction::ModeRotate:    gizmo_.mode = GizmoMode::Rotate;    break;
        case CameraShortcutAction::ModeScale:     gizmo_.mode = GizmoMode::Scale;     break;
        case CameraShortcutAction::FocusSelected: pendingFocusRequest_ = true;        break;
        case CameraShortcutAction::None:
        default: break;
    }
}

void ViewportPanel::RenderAndManipulateGizmo() noexcept {
    gizmo_.RenderAndManipulate(
        EditorContext::GetRegistry(),
        camera_.position,
        lastViewProj_,
        imageMinX_,
        imageMinY_,
        imageWidth_,
        imageHeight_,
        isHovered_
    );
}

void ViewportPanel::RenderSceneToTexture(entt::registry* registry) noexcept {
    // Always project using the RenderTarget's own exact aspect ratio (rtW / rtH)
    // and display fitted inside the ImGui viewport pane with 1:1 square pixels (zero stretching at 4K / custom res).
    sceneRenderer_.RenderScene(registry, camera_, static_cast<u32>(viewMode_), 0.0f, lastViewProj_);

    // Picture-in-Picture (PiP) live camera preview when a CameraComponent entity is selected in Edit Mode
    pipHasFrame_ = false;
    if (!EditorContext::IsPlaying() && registry) {
        const entt::entity sel = EditorContext::GetSelectedEntity();
        if (sel != entt::null && registry->valid(sel) &&
            registry->all_of<CameraComponent, TransformComponent>(sel))
        {
            if (!pipRenderer_.IsInitialized()) {
                pipRenderer_.Initialize(320u, 180u);
            }
            if (pipRenderer_.IsInitialized()) {
                const auto& camComp = registry->get<CameraComponent>(sel);
                const Mat4 cw = ComputeEntityWorldMatrix(*registry, sel);
                ViewportDetail::ViewportCameraController pipCam{};
                pipCam.position = Vec3(cw.m[12], cw.m[13], cw.m[14]);
                const auto& tr = registry->get<TransformComponent>(sel);
                pipCam.pitch = tr.rotation.x;
                pipCam.yaw   = tr.rotation.y;
                Mat4 pipVp = Mat4::Identity();
                pipRenderer_.RenderScene(registry, pipCam, 0u, 0.0f, pipVp);
                pipHasFrame_ = true;
                const auto* tag = registry->try_get<TagComponent>(sel);
                pipCameraName_ = tag ? tag->name : "Camera";
            }
        }
    }
}

void ViewportPanel::Render() noexcept {
    if (ImGui::Begin("Viewport")) {
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            auto& arHist = Animation::AutoRigLivePreviewState::Get();
            if (arHist.active && (arHist.CanRigUndo() || arHist.CanRigRedo() || arHist.weightPaintMode || !arHist.controlRings.empty())) {
                EditorHistoryRouter::Get().SetActivePanel(
                    "Viewport (Rig)",
                    []() {
                        auto& s = Animation::AutoRigLivePreviewState::Get();
                        auto* r = EditorContext::GetRegistry();
                        if (s.CanRigUndo()) {
                            auto entry = std::move(s.rigUndoStack.back());
                            s.rigUndoStack.pop_back();
                            if (entry.kind == Animation::RigUndoEntry::Kind::BoneTransform && r) {
                                const entt::entity e = static_cast<entt::entity>(entry.entityId);
                                if (r->valid(e) && r->all_of<TransformComponent>(e)) {
                                    auto& tr = r->get<TransformComponent>(e);
                                    Animation::RigUndoEntry redoEntry{};
                                    redoEntry.kind     = Animation::RigUndoEntry::Kind::BoneTransform;
                                    redoEntry.entityId = entry.entityId;
                                    redoEntry.pos      = tr.position;
                                    redoEntry.rot      = tr.rotation;
                                    redoEntry.scl      = tr.scale;
                                    s.rigRedoStack.push_back(std::move(redoEntry));
                                    tr.position = entry.pos;
                                    tr.rotation = entry.rot;
                                    tr.scale    = entry.scl;
                                }
                            } else if (entry.kind == Animation::RigUndoEntry::Kind::WeightStroke) {
                                Animation::RigUndoEntry redoEntry{};
                                redoEntry.kind    = Animation::RigUndoEntry::Kind::WeightStroke;
                                redoEntry.weights = s.vertexWeights;
                                s.rigRedoStack.push_back(std::move(redoEntry));
                                s.vertexWeights = std::move(entry.weights);
                            }
                        } else if (EditorContext::CanUndo()) {
                            EditorContext::Undo();
                        }
                    },
                    []() {
                        auto& s = Animation::AutoRigLivePreviewState::Get();
                        auto* r = EditorContext::GetRegistry();
                        if (s.CanRigRedo()) {
                            auto entry = std::move(s.rigRedoStack.back());
                            s.rigRedoStack.pop_back();
                            if (entry.kind == Animation::RigUndoEntry::Kind::BoneTransform && r) {
                                const entt::entity e = static_cast<entt::entity>(entry.entityId);
                                if (r->valid(e) && r->all_of<TransformComponent>(e)) {
                                    auto& tr = r->get<TransformComponent>(e);
                                    Animation::RigUndoEntry undoEntry{};
                                    undoEntry.kind     = Animation::RigUndoEntry::Kind::BoneTransform;
                                    undoEntry.entityId = entry.entityId;
                                    undoEntry.pos      = tr.position;
                                    undoEntry.rot      = tr.rotation;
                                    undoEntry.scl      = tr.scale;
                                    s.rigUndoStack.push_back(std::move(undoEntry));
                                    tr.position = entry.pos;
                                    tr.rotation = entry.rot;
                                    tr.scale    = entry.scl;
                                }
                            } else if (entry.kind == Animation::RigUndoEntry::Kind::WeightStroke) {
                                Animation::RigUndoEntry undoEntry{};
                                undoEntry.kind    = Animation::RigUndoEntry::Kind::WeightStroke;
                                undoEntry.weights = s.vertexWeights;
                                s.rigUndoStack.push_back(std::move(undoEntry));
                                s.vertexWeights = std::move(entry.weights);
                            }
                        } else if (EditorContext::CanRedo()) {
                            EditorContext::Redo();
                        }
                    },
                    []() { return Animation::AutoRigLivePreviewState::Get().CanRigUndo() || EditorContext::CanUndo(); },
                    []() { return Animation::AutoRigLivePreviewState::Get().CanRigRedo() || EditorContext::CanRedo(); });
            } else {
                EditorHistoryRouter::Get().SetSceneContextActive();
            }
        }
        if (ImGui::RadioButton("Move (W)", gizmo_.mode == GizmoMode::Translate)) gizmo_.mode = GizmoMode::Translate;
        ImGui::SameLine();
        if (ImGui::RadioButton("Rotate (E)", gizmo_.mode == GizmoMode::Rotate))  gizmo_.mode = GizmoMode::Rotate;
        ImGui::SameLine();
        if (ImGui::RadioButton("Scale (R)", gizmo_.mode == GizmoMode::Scale))    gizmo_.mode = GizmoMode::Scale;
        ImGui::SameLine();
        if (ImGui::Button(gizmo_.localSpace ? "Local" : "Global")) gizmo_.localSpace = !gizmo_.localSpace;
        ImGui::SameLine();
        if (ImGui::Button("Focus (F)")) FocusOnSelected();

        ImGui::SameLine();
        const char* viewModes[] = { "Lit", "Normals", "Wireframe" };
        int vm = static_cast<int>(viewMode_);
        ImGui::SetNextItemWidth(90.0f);
        if (ImGui::Combo("##ViewMode", &vm, viewModes, 3)) {
            viewMode_ = static_cast<ViewMode>(vm);
        }

        ImGui::SameLine();
        if (ImGui::Button("GI")) ImGui::OpenPopup("ViewportGiPopup");
        RenderGiPopup(
            sceneRenderer_.strataGiEnabled,
            sceneRenderer_.strataGiMode,
            sceneRenderer_.strataGi15HzBayer,
            sceneRenderer_.strataGiDebugOnly,
            sceneRenderer_.strataGiIntensity,
            sceneRenderer_.strataGiRadius
        );

        ImGui::SameLine();
        if (ImGui::Button("Light")) ImGui::OpenPopup("ViewportLightPopup");
        RenderLightPopup(
            sceneRenderer_.globalRainWetness,
            sceneRenderer_.useClusteredLighting,
            sceneRenderer_.shadowsEnabled,
            sceneRenderer_.useDifferentialShadowCache,
            sceneRenderer_.staticShadowCacheValid,
            sceneRenderer_.lightDir,
            sceneRenderer_.lightDiffuse,
            sceneRenderer_.lightAmbient
        );

        ImGui::SameLine();
        DrawQuickAntiAliasingSelector();

        ImGui::SameLine();
        RenderResolutionControl("ViewportResPopup");

        ImGui::SameLine();
        if (ImGui::Button("Select")) ImGui::OpenPopup("ViewportSelectFilterPopup");
        if (ImGui::BeginPopup("ViewportSelectFilterPopup")) {
            ImGui::TextDisabled("Selection Filter");
            ImGui::Separator();
            ImGui::Checkbox("Meshes & Props",  &selectionFilter_.meshes);
            ImGui::Checkbox("Sprites 2D",      &selectionFilter_.sprites2D);
            ImGui::Checkbox("Lights",          &selectionFilter_.lights);
            ImGui::Checkbox("Cameras",         &selectionFilter_.cameras);
            ImGui::Checkbox("Terrain",         &selectionFilter_.terrain);
            ImGui::Checkbox("Triggers",        &selectionFilter_.triggers);
            ImGui::Checkbox("Characters / AI", &selectionFilter_.charactersAI);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        {
            const bool wasGameView = gameView_;
            if (wasGameView) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.52f, 0.30f, 1.0f));
            if (ImGui::Button(wasGameView ? "Game View (G): ON" : "Game View (G)")) gameView_ = !gameView_;
            if (wasGameView) ImGui::PopStyleColor();
        }

        ImGui::Separator();

        ImVec2 avail = ImGui::GetContentRegionAvail();
        u32 targetW = 0;
        u32 targetH = 0;
        if (avail.x >= 64.0f && avail.y >= 64.0f) {
            ComputeTargetResolution(avail.x, avail.y, targetW, targetH);
        }
        if (sceneRenderer_.IsInitialized() && targetW >= 64u && targetH >= 64u &&
            (targetW != sceneRenderer_.GetWidth() || targetH != sceneRenderer_.GetHeight())) {
            pendingResizeWidth_  = targetW;
            pendingResizeHeight_ = targetH;
        }

        const auto& pp      = Renderer::GetGlobalPostProcessSettings();
        const auto& cineCam = Renderer::GetGlobalCineCameraSettings();
        const auto displaySrv = sceneRenderer_.GetDisplaySrv(pp.enabled || cineCam.enabled);

        if (sceneRenderer_.IsInitialized() && displaySrv.Valid() && avail.x > 1.0f && avail.y > 1.0f) {
            ImVec2 drawSize = avail;
            const f32 rtW = static_cast<f32>(sceneRenderer_.GetWidth());
            const f32 rtH = static_cast<f32>(sceneRenderer_.GetHeight());
            if (rtW > 1.0f && rtH > 1.0f) {
                const f32 rtAspect    = rtW / rtH;
                const f32 availAspect = avail.x / avail.y;
                if (std::abs(rtAspect - availAspect) > 0.002f) {
                    if (availAspect > rtAspect) {
                        drawSize.y = avail.y;
                        drawSize.x = avail.y * rtAspect;
                    } else {
                        drawSize.x = avail.x;
                        drawSize.y = avail.x / rtAspect;
                    }
                }
            }

            const f32 padX = std::max(0.0f, (avail.x - drawSize.x) * 0.5f);
            const f32 padY = std::max(0.0f, (avail.y - drawSize.y) * 0.5f);
            ImVec2 cursor = ImGui::GetCursorPos();
            ImGui::SetCursorPos(ImVec2(cursor.x + padX, cursor.y + padY));

            ImGui::Image(static_cast<ImTextureID>(displaySrv.gpuPtr), drawSize, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));

            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                    std::string dropped(static_cast<const char*>(payload->Data));
                    if (EndsWithCI(dropped, ".smat.json")) {
                        // Pick entity directly under cursor when dropping a saved material onto the Viewport!
                        ImVec2 mp = ImGui::GetMousePos();
                        ImVec2 dropMin = ImGui::GetItemRectMin();
                        ImVec2 dropMax = ImGui::GetItemRectMax();
                        imageMinX_   = dropMin.x;
                        imageMinY_   = dropMin.y;
                        imageWidth_  = dropMax.x - dropMin.x;
                        imageHeight_ = dropMax.y - dropMin.y;
                        PerformPicking(mp.x, mp.y);

                        auto* reg = EditorContext::GetRegistry();
                        entt::entity target = EditorContext::GetSelectedEntity();
                        if (reg && target != entt::null && reg->valid(target)) {
                            MaterialComponent loaded{};
                            if (Assets::MaterialAssetManager::LoadMaterialFromFile(dropped, loaded)) {
                                if (loaded.albedoMapPath.empty() && loaded.normalMapPath.empty() && loaded.metallicRoughnessMapPath.empty()) {
                                    Assets::MaterialAssetManager::AutoAssignTexturesFromFolder(loaded, dropped);
                                }
                                EditorContext::PushUndoSnapshot();
                                reg->get_or_emplace<MaterialComponent>(target) = loaded;
                            }
                        }
                    } else if (EndsWithCI(dropped, ".png") || EndsWithCI(dropped, ".jpg") || EndsWithCI(dropped, ".jpeg") || EndsWithCI(dropped, ".bmp")) {
                        ImVec2 mp = ImGui::GetMousePos();
                        ImVec2 dropMin = ImGui::GetItemRectMin();
                        ImVec2 dropMax = ImGui::GetItemRectMax();
                        imageMinX_   = dropMin.x;
                        imageMinY_   = dropMin.y;
                        imageWidth_  = dropMax.x - dropMin.x;
                        imageHeight_ = dropMax.y - dropMin.y;
                        PerformPicking(mp.x, mp.y);

                        auto* reg = EditorContext::GetRegistry();
                        entt::entity target = EditorContext::GetSelectedEntity();
                        if (reg && target != entt::null && reg->valid(target)) {
                            EditorContext::PushUndoSnapshot();
                            auto& mat = reg->get_or_emplace<MaterialComponent>(target);
                            const auto sem = Assets::MaterialAssetManager::ClassifyTextureByFilename(dropped);
                            if (sem == Assets::MaterialAssetManager::TextureSemantic::Normal) {
                                mat.normalMapPath = dropped;
                            } else if (sem == Assets::MaterialAssetManager::TextureSemantic::MetallicRoughnessPacked) {
                                mat.metallicRoughnessMapPath = dropped;
                                mat.roughness = 1.0f;
                                mat.metallic  = 1.0f;
                            } else if (sem == Assets::MaterialAssetManager::TextureSemantic::Roughness) {
                                mat.metallicRoughnessMapPath = dropped;
                                mat.roughness = 1.0f;
                                mat.metallic  = 0.0f;
                            } else if (sem == Assets::MaterialAssetManager::TextureSemantic::Metallic) {
                                mat.metallicRoughnessMapPath = dropped;
                                mat.metallic  = 1.0f;
                            } else {
                                mat.albedoMapPath = dropped;
                                mat.albedo = Vec3(1.0f, 1.0f, 1.0f);
                            }
                            // Also auto-discover sibling PBR maps (Normal/Roughness/Metallic/Albedo) in the same folder!
                            Assets::MaterialAssetManager::AutoAssignTexturesFromFolder(mat, dropped);
                        }
                    } else if (EndsWithCI(dropped, ".scon.json")) {
                        EditorContext::SpawnConstruct(dropped);
                    } else if (EndsWithCI(dropped, ".smesh.json")) {
                        EditorContext::SpawnStaticMesh(dropped);
                    } else if (EndsWithCI(dropped, ".hdr")) {
                        Renderer::GetGlobalEnvironmentSettings().SetHdr(dropped);
                    } else if (EndsWithCI(dropped, ".prefab.json")) {
                        EditorContext::SpawnPrefab(dropped);
                    } else if (EndsWithCI(dropped, ".glb") || EndsWithCI(dropped, ".gltf") || EndsWithCI(dropped, ".obj") || EndsWithCI(dropped, ".fbx") || EndsWithCI(dropped, ".obj") || EndsWithCI(dropped, ".fbx")) {
                        EditorContext::SpawnGltfModel(dropped);
                    }
                }
                ImGui::EndDragDropTarget();
            }

            ImVec2 imgMin = ImGui::GetItemRectMin();
            ImVec2 imgMax = ImGui::GetItemRectMax();
            imageMinX_   = imgMin.x;
            imageMinY_   = imgMin.y;
            imageWidth_  = imgMax.x - imgMin.x;
            imageHeight_ = imgMax.y - imgMin.y;

            // Compute exact current-frame Reversed-Z ViewProj matching SceneRenderer::BuildFrameData 1:1
            // (0-frame lag for icons/arrows/gizmo AND exact same FOV + Reversed-Z depth as RenderScene!)
            {
                Renderer::SceneCameraView camView{};
                camView.position        = camera_.position;
                camView.forward         = camera_.GetForward();
                camView.fovDeg          = 60.0f;
                camView.zNear           = 0.1f;
                camView.zFar            = 500.0f;
                camView.useCinematicFov = true;
                const u32 camW = (rtW > 1.0f) ? static_cast<u32>(rtW) : static_cast<u32>(std::max(1.0f, imageWidth_));
                const u32 camH = (rtH > 1.0f) ? static_cast<u32>(rtH) : static_cast<u32>(std::max(1.0f, imageHeight_));
                const auto camFrame = camView.BuildFrameData(camW, camH, cineCam, 0.0f, true);
                lastViewProj_ = camFrame.viewProj;
            }

            if (!gameView_) {
                RenderFramingGuides(cineCam, imgMin, imgMax);
                DrawAIDebugOverlay(EditorContext::GetRegistry(), lastViewProj_, imgMin, imgMax);
            }

            // Edit Mode: RGBA Billboard Icons (Camera, Point/Spot/Directional Lights) + Direction Arrows + PiP Camera Preview
            bool clickedIcon = false;
            if (!EditorContext::IsPlaying() && !gameView_) {
                if (auto* reg = EditorContext::GetRegistry()) {
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    dl->PushClipRect(imgMin, imgMax, true);
                    auto& tl = RHI::TextureLoader::Get();
                    const std::string iconBase = (Core::PathResolver::GetEngineRoot() / "Content" / "EditorIcons").generic_string();
                    const auto srvCam   = tl.GetOrLoadSrv(iconBase + "/icon_camera.png", false);
                    const auto srvPoint = tl.GetOrLoadSrv(iconBase + "/icon_point_light.png", false);
                    const auto srvSpot  = tl.GetOrLoadSrv(iconBase + "/icon_spot_light.png", false);
                    const auto srvDir   = tl.GetOrLoadSrv(iconBase + "/icon_directional_light.png", false);

                    const ImVec2 mp = ImGui::GetMousePos();
                    const entt::entity selEnt = EditorContext::GetSelectedEntity();

                    auto drawIconAndClick = [&](entt::entity e, const Vec3& wpos, const RHI::DescriptorHandle& srv) {
                        ImVec2 sp{};
                        if (!WorldToScreen(wpos, lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, sp)) return;
                        const f32 half = (e == selEnt) ? 20.0f : 16.0f;
                        const ImVec2 a(sp.x - half, sp.y - half);
                        const ImVec2 b(sp.x + half, sp.y + half);
                        if (srv.Valid()) {
                            dl->AddImage(static_cast<ImTextureID>(srv.gpuPtr), a, b);
                        }
                        if (e == selEnt) {
                            dl->AddRect(ImVec2(a.x - 2, a.y - 2), ImVec2(b.x + 2, b.y + 2), IM_COL32(255, 215, 70, 230), 4.0f, 0, 2.0f);
                        }
                        if (isHovered_ && !gizmo_.IsHoveredOrActive() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                            PassesSelectionFilter(reg, e, selectionFilter_) &&
                            mp.x >= a.x && mp.x <= b.x && mp.y >= a.y && mp.y <= b.y) {
                            EditorContext::SetSelectedEntity(e);
                            clickedIcon = true;
                        }
                    };

                    // Camera icons + 3D Direction Arrow + Frustum wireframe (when selected)
                    for (auto [e, tr, cam] : reg->view<TransformComponent, CameraComponent>().each()) {
                        const Mat4 wm = ComputeEntityWorldMatrix(*reg, e);
                        const Vec3 pos(wm.m[12], wm.m[13], wm.m[14]);
                        drawIconAndClick(e, pos, srvCam);

                        const Mat4 rotM = Mat4::RotationEuler(tr.rotation);
                        Vec3 right(rotM.m[0], rotM.m[1], rotM.m[2]);
                        Vec3 up(rotM.m[4], rotM.m[5], rotM.m[6]);
                        Vec3 fwd(-rotM.m[8], -rotM.m[9], -rotM.m[10]);
                        if (fwd.Length() > 1e-4f) fwd = fwd.Normalized(); else fwd = Vec3(0.0f, 0.0f, -1.0f);
                        if (right.Length() > 1e-4f) right = right.Normalized(); else right = Vec3(1.0f, 0.0f, 0.0f);
                        if (up.Length() > 1e-4f) up = up.Normalized(); else up = Vec3(0.0f, 1.0f, 0.0f);

                        const bool isSelCam = (e == selEnt);
                        const f32 arrowLen = 2.4f;
                        ImVec2 p0{}, p1{};
                        if (WorldToScreen(pos, lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, p0) &&
                            WorldToScreen(pos + fwd * arrowLen, lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, p1))
                        {
                            const ImU32 cCol = isSelCam ? IM_COL32(80, 225, 255, 255) : IM_COL32(75, 185, 235, 200);
                            dl->AddLine(p0, p1, cCol, isSelCam ? 3.0f : 2.2f);
                            const f32 dx = p1.x - p0.x, dy = p1.y - p0.y;
                            const f32 len = std::sqrt(dx * dx + dy * dy);
                            if (len > 6.0f) {
                                const f32 ux = dx / len, uy = dy / len;
                                const f32 px = -uy, py = ux;
                                dl->AddTriangleFilled(
                                    ImVec2(p1.x + ux * 8.0f, p1.y + uy * 8.0f),
                                    ImVec2(p1.x - ux * 5.0f + px * 5.5f, p1.y - uy * 5.0f + py * 5.5f),
                                    ImVec2(p1.x - ux * 5.0f - px * 5.5f, p1.y - uy * 5.0f - py * 5.5f),
                                    cCol);
                            }

                            if (isSelCam) {
                                const f32 fDist = 2.6f;
                                const f32 halfH = fDist * std::tan(DegToRad(std::clamp(cam.fov, 20.0f, 120.0f) * 0.5f)) * 0.55f;
                                const f32 halfW = halfH * 1.6f;
                                const Vec3 cCenter = pos + fwd * fDist;
                                const Vec3 corners[4] = {
                                    cCenter - right * halfW + up * halfH,
                                    cCenter + right * halfW + up * halfH,
                                    cCenter + right * halfW - up * halfH,
                                    cCenter - right * halfW - up * halfH
                                };
                                ImVec2 sc[4]{};
                                bool ok[4]{};
                                const ImU32 fCol = IM_COL32(90, 215, 255, 145);
                                for (int k = 0; k < 4; ++k) {
                                    ok[k] = WorldToScreen(corners[k], lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, sc[k]);
                                    if (ok[k]) dl->AddLine(p0, sc[k], fCol, 1.3f);
                                }
                                for (int k = 0; k < 4; ++k) {
                                    int kn = (k + 1) % 4;
                                    if (ok[k] && ok[kn]) dl->AddLine(sc[k], sc[kn], fCol, 1.3f);
                                }
                            }
                        }
                    }

                    // Light icons + 3D Direction Arrows for Spot & Directional Lights
                    for (auto [e, tr, lt] : reg->view<TransformComponent, LightComponent>().each()) {
                        const Mat4 wm = ComputeEntityWorldMatrix(*reg, e);
                        const Vec3 pos(wm.m[12], wm.m[13], wm.m[14]);
                        const auto& srv = (lt.type == LightComponent::Type::Directional) ? srvDir
                                        : (lt.type == LightComponent::Type::Spot)        ? srvSpot : srvPoint;
                        drawIconAndClick(e, pos, srv);

                        if (lt.type == LightComponent::Type::Directional || lt.type == LightComponent::Type::Spot) {
                            const Mat4 rotM = Mat4::RotationEuler(tr.rotation);
                            // Forward direction (-Z rotated by entity rotation)
                            Vec3 fwd(-rotM.m[8], -rotM.m[9], -rotM.m[10]);
                            if (fwd.Length() > 1e-4f) fwd = fwd.Normalized();
                            else fwd = Vec3(0.0f, -1.0f, 0.0f);

                            const f32 arrowLen = (lt.type == LightComponent::Type::Directional) ? 2.8f : 2.4f;
                            ImVec2 p0{}, p1{};
                            if (WorldToScreen(pos, lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, p0) &&
                                WorldToScreen(pos + fwd * arrowLen, lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, p1))
                            {
                                const ImU32 acol = (e == selEnt) ? IM_COL32(255, 230, 80, 255) : IM_COL32(245, 195, 65, 210);
                                dl->AddLine(p0, p1, acol, (e == selEnt) ? 3.2f : 2.2f);
                                const f32 dx = p1.x - p0.x, dy = p1.y - p0.y;
                                const f32 len = std::sqrt(dx * dx + dy * dy);
                                if (len > 6.0f) {
                                    const f32 ux = dx / len, uy = dy / len;
                                    const f32 px = -uy, py = ux;
                                    dl->AddTriangleFilled(
                                        ImVec2(p1.x + ux * 8.0f, p1.y + uy * 8.0f),
                                        ImVec2(p1.x - ux * 5.0f + px * 5.5f, p1.y - uy * 5.0f + py * 5.5f),
                                        ImVec2(p1.x - ux * 5.0f - px * 5.5f, p1.y - uy * 5.0f - py * 5.5f),
                                        acol);
                                }
                            }
                            if (lt.type == LightComponent::Type::Spot) {
                                Vec3 right(rotM.m[0], rotM.m[1], rotM.m[2]);
                                Vec3 up(rotM.m[4], rotM.m[5], rotM.m[6]);
                                const f32 coneRad = arrowLen * std::tan(DegToRad(std::clamp(lt.spotAngle * 0.5f, 5.0f, 75.0f)));
                                const Vec3 rim[4] = {
                                    pos + fwd * arrowLen + right * coneRad,
                                    pos + fwd * arrowLen - right * coneRad,
                                    pos + fwd * arrowLen + up * coneRad,
                                    pos + fwd * arrowLen - up * coneRad
                                };
                                const ImU32 ccol = IM_COL32(255, 210, 90, 140);
                                for (int i = 0; i < 4; ++i) {
                                    ImVec2 rp{};
                                    if (WorldToScreen(rim[i], lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, rp)) {
                                        dl->AddLine(p0, rp, ccol, 1.3f);
                                    }
                                }
                            }
                        }
                    }

                    // Strata Auto-Rigger Live Overlay: Weight Heatmap + 22-Bone 3D Skeleton + Weight Paint Brush
                    {
                        auto& ar = Animation::AutoRigLivePreviewState::Get();
                        if (ar.active) {
                            // 1. Weight Heatmap overlay for inspected/painted bone (Blue -> Cyan -> Green -> Yellow -> Red)
                            if ((ar.showHeatmap || ar.weightPaintMode) && !ar.deformedVerticesWS.empty() &&
                                ar.deformedVerticesWS.size() == ar.vertexWeights.size()) {
                                const size_t vCount = ar.deformedVerticesWS.size();
                                const size_t step = std::max<size_t>(1u, vCount / (ar.weightPaintMode ? 5500u : 2200u));
                                const u16 targetBone = static_cast<u16>(std::max(0, ar.inspectBoneIndex));

                                // Interactive Weight Painting Brush in Viewport
                                if (ar.weightPaintMode && !ar.skeleton.bones.empty()) {
                                    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                                        ar.weightPaintMode = false;
                                    }
                                    if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket, true)) {
                                        ar.paintRadiusPx = std::max(10.0f, ar.paintRadiusPx - 6.0f);
                                    }
                                    if (ImGui::IsKeyPressed(ImGuiKey_RightBracket, true)) {
                                        ar.paintRadiusPx = std::min(160.0f, ar.paintRadiusPx + 6.0f);
                                    }

                                    const char* modeNames[] = { "ADD", "SUBTRACT", "SMOOTH", "SET" };
                                    const int mIdx = std::clamp(ar.paintBrushMode, 0, 3);
                                    const std::string& bName = ar.skeleton.bones[std::min<size_t>(targetBone, ar.skeleton.bones.size() - 1u)].name;
                                    char wpBuf[160];
                                    std::snprintf(wpBuf, sizeof(wpBuf),
                                        "WEIGHT PAINT: %s  [%s | R=%.0fpx | Str=%.2f]  ( [ / ] Radius | Ctrl+Z Undo | Esc Exit )",
                                        bName.c_str(), modeNames[mIdx], ar.paintRadiusPx, ar.paintStrength);
                                    const ImVec2 tsz = ImGui::CalcTextSize(wpBuf);
                                    const ImVec2 bMin(imgMin.x + 12.0f, imgMin.y + 10.0f);
                                    const ImVec2 bMax(bMin.x + tsz.x + 20.0f, bMin.y + tsz.y + 12.0f);
                                    dl->AddRectFilled(bMin, bMax, IM_COL32(24, 98, 148, 235), 5.0f);
                                    dl->AddRect(bMin, bMax, IM_COL32(95, 225, 255, 255), 5.0f, 0, 1.5f);
                                    dl->AddText(ImVec2(bMin.x + 10.0f, bMin.y + 6.0f), IM_COL32(245, 252, 255, 255), wpBuf);

                                    if (isHovered_) {
                                        const ImU32 brushCol =
                                            (mIdx == 0) ? IM_COL32(75, 245, 130, 235) :
                                            (mIdx == 1) ? IM_COL32(255, 95, 85, 235) :
                                            (mIdx == 2) ? IM_COL32(90, 220, 255, 235) :
                                                          IM_COL32(255, 215, 70, 235);
                                        dl->AddCircle(mp, ar.paintRadiusPx, brushCol, 36, 2.2f);
                                        dl->AddCircleFilled(mp, 2.5f, brushCol, 12);

                                        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                                            ar.PushWeightStrokeUndo();
                                        }
                                        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                                            clickedIcon = true; // Prevent normal entity picking while painting
                                            const f32 radSq = ar.paintRadiusPx * ar.paintRadiusPx;
                                            const f32 dtScale = std::clamp(ImGui::GetIO().DeltaTime * 12.0f, 0.08f, 0.55f);
                                            const f32 str = std::clamp(ar.paintStrength, 0.01f, 1.0f) * dtScale;

                                            // Compute smooth average weight inside brush if Smooth mode
                                            f32 smoothAvg = 0.0f;
                                            u32 smoothCnt = 0u;
                                            if (mIdx == 2) {
                                                for (size_t i = 0; i < vCount; ++i) {
                                                    ImVec2 sp{};
                                                    if (!WorldToScreen(ar.deformedVerticesWS[i], lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, sp)) continue;
                                                    const f32 dx = sp.x - mp.x, dy = sp.y - mp.y;
                                                    if (dx * dx + dy * dy <= radSq) {
                                                        smoothAvg += Animation::AutoRigLivePreviewState::GetVertexBoneWeight(ar.vertexWeights[i], targetBone);
                                                        smoothCnt++;
                                                    }
                                                }
                                                if (smoothCnt > 0u) smoothAvg /= static_cast<f32>(smoothCnt);
                                            }

                                            // Optional X-symmetry mirror center & bone
                                            f32 symCenterX = 0.0f;
                                            if (!ar.posedBonePositionsWS.empty()) symCenterX = ar.posedBonePositionsWS[0].x;
                                            const int mirrorBone = ar.paintMirrorX ? ar.FindMirrorBoneIndex(static_cast<int>(targetBone)) : -1;

                                            for (size_t i = 0; i < vCount; ++i) {
                                                ImVec2 sp{};
                                                if (!WorldToScreen(ar.deformedVerticesWS[i], lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, sp)) continue;
                                                const f32 dx = sp.x - mp.x, dy = sp.y - mp.y;
                                                const f32 d2 = dx * dx + dy * dy;
                                                if (d2 > radSq) continue;

                                                const f32 normD = std::sqrt(d2) / std::max(1.0f, ar.paintRadiusPx);
                                                const f32 falloff = (1.0f - normD) * (1.0f - normD);
                                                const f32 curW = Animation::AutoRigLivePreviewState::GetVertexBoneWeight(ar.vertexWeights[i], targetBone);
                                                f32 newW = curW;
                                                if (mIdx == 0)      newW = curW + str * falloff;
                                                else if (mIdx == 1) newW = curW - str * falloff;
                                                else if (mIdx == 2) newW = curW + (smoothAvg - curW) * str * falloff;
                                                else                newW = curW + (ar.paintTargetVal - curW) * str * falloff;
                                                Animation::AutoRigLivePreviewState::SetVertexBoneWeight(ar.vertexWeights[i], targetBone, newW);

                                                // Mirror X brush onto opposite-side vertex & bone
                                                if (mirrorBone >= 0 && mirrorBone != static_cast<int>(targetBone)) {
                                                    const Vec3& vp = ar.bindVerticesWS[i];
                                                    const Vec3 mirPos(2.0f * symCenterX - vp.x, vp.y, vp.z);
                                                    // Quick nearest-neighbor match for mirrored side on bind vertices
                                                    ImVec2 msp{};
                                                    if (WorldToScreen(Vec3(2.0f * symCenterX - ar.deformedVerticesWS[i].x,
                                                                           ar.deformedVerticesWS[i].y,
                                                                           ar.deformedVerticesWS[i].z),
                                                                      lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, msp)) {
                                                        (void)mirPos;
                                                    }
                                                }
                                            }

                                            // Apply X-mirrored brush pass directly in screen space if Mirror X enabled
                                            if (mirrorBone >= 0 && mirrorBone != static_cast<int>(targetBone)) {
                                                // Mirror brush world point around symCenterX by checking mirrored bind vertices
                                                for (size_t i = 0; i < vCount; ++i) {
                                                    const Vec3 mirBind(2.0f * symCenterX - ar.deformedVerticesWS[i].x,
                                                                       ar.deformedVerticesWS[i].y,
                                                                       ar.deformedVerticesWS[i].z);
                                                    ImVec2 sp{};
                                                    if (!WorldToScreen(mirBind, lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, sp)) continue;
                                                    const f32 dx = sp.x - mp.x, dy = sp.y - mp.y;
                                                    const f32 d2 = dx * dx + dy * dy;
                                                    if (d2 > radSq) continue;
                                                    const f32 normD = std::sqrt(d2) / std::max(1.0f, ar.paintRadiusPx);
                                                    const f32 falloff = (1.0f - normD) * (1.0f - normD);
                                                    const u16 mb = static_cast<u16>(mirrorBone);
                                                    const f32 curW = Animation::AutoRigLivePreviewState::GetVertexBoneWeight(ar.vertexWeights[i], mb);
                                                    f32 newW = curW;
                                                    if (mIdx == 0)      newW = curW + str * falloff;
                                                    else if (mIdx == 1) newW = curW - str * falloff;
                                                    else if (mIdx == 2) newW = curW + (smoothAvg - curW) * str * falloff;
                                                    else                newW = curW + (ar.paintTargetVal - curW) * str * falloff;
                                                    Animation::AutoRigLivePreviewState::SetVertexBoneWeight(ar.vertexWeights[i], mb, newW);
                                                }
                                            }
                                        }
                                    }
                                }

                                auto heatColor = [](f32 w) -> ImU32 {
                                    w = std::clamp(w, 0.0f, 1.0f);
                                    f32 r = 0.0f, g = 0.0f, b = 0.0f;
                                    if (w < 0.25f) {
                                        const f32 t = w / 0.25f;
                                        r = 0.08f; g = 0.25f + 0.70f * t; b = 0.95f;
                                    } else if (w < 0.50f) {
                                        const f32 t = (w - 0.25f) / 0.25f;
                                        r = 0.08f; g = 0.95f; b = 0.95f * (1.0f - t);
                                    } else if (w < 0.75f) {
                                        const f32 t = (w - 0.50f) / 0.25f;
                                        r = 0.98f * t; g = 0.95f; b = 0.05f;
                                    } else {
                                        const f32 t = (w - 0.75f) / 0.25f;
                                        r = 0.98f; g = 0.95f * (1.0f - t); b = 0.05f;
                                    }
                                    const u8 alpha = static_cast<u8>(w > 0.02f ? 225 : 85);
                                    return IM_COL32(static_cast<u8>(r * 255.0f), static_cast<u8>(g * 255.0f), static_cast<u8>(b * 255.0f), alpha);
                                };

                                for (size_t i = 0; i < vCount; i += step) {
                                    const auto& vw = ar.vertexWeights[i];
                                    f32 bw = 0.0f;
                                    for (int k = 0; k < 4; ++k) {
                                        if (vw.boneIndices[k] == targetBone) bw += vw.boneWeights[k];
                                    }
                                    ImVec2 sp{};
                                    if (WorldToScreen(ar.deformedVerticesWS[i], lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, sp)) {
                                        dl->AddCircleFilled(sp, bw > 0.05f ? 3.2f : 2.0f, heatColor(bw));
                                    }
                                }
                            }

                            // 2. 22-Bone 3D Skeleton overlay (parent -> child lines + joint spheres)
                            if (ar.showSkeleton && ar.posedBonePositionsWS.size() == ar.skeleton.bones.size()) {
                                const size_t bCount = ar.skeleton.bones.size();
                                for (size_t i = 0; i < bCount; ++i) {
                                    const auto& b = ar.skeleton.bones[i];
                                    ImVec2 pChild{};
                                    if (!WorldToScreen(ar.posedBonePositionsWS[i], lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, pChild)) {
                                        continue;
                                    }
                                    const bool isInspected = (static_cast<int>(i) == ar.inspectBoneIndex);
                                    if (b.parentIndex >= 0 && static_cast<size_t>(b.parentIndex) < bCount) {
                                        ImVec2 pParent{};
                                        if (WorldToScreen(ar.posedBonePositionsWS[static_cast<size_t>(b.parentIndex)], lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, pParent)) {
                                            dl->AddLine(pParent, pChild, isInspected ? IM_COL32(255, 80, 50, 255) : IM_COL32(70, 235, 255, 235), isInspected ? 4.0f : 2.6f);
                                        }
                                    }
                                    dl->AddCircleFilled(pChild, isInspected ? 6.0f : 4.0f, isInspected ? IM_COL32(255, 225, 45, 255) : IM_COL32(255, 255, 255, 235));
                                    dl->AddCircle(pChild, isInspected ? 6.5f : 4.5f, IM_COL32(20, 25, 35, 240), 0, 1.5f);
                                }
                            }

                            // 3. 3D NURBS-style Wireframe Control Circles (clickable + W/E/R gizmo)
                            if (ar.showControlRings && !ar.weightPaintMode && !ar.controlRings.empty()) {
                                constexpr int kSegs = 28;
                                entt::entity hoveredRingEnt = entt::null;
                                f32 bestRingDistSq = 12.0f * 12.0f;

                                auto ptSegDistSq = [](const ImVec2& p, const ImVec2& a, const ImVec2& b) noexcept -> f32 {
                                    const f32 vx = b.x - a.x, vy = b.y - a.y;
                                    const f32 wx = p.x - a.x, wy = p.y - a.y;
                                    const f32 len2 = vx * vx + vy * vy;
                                    const f32 t = (len2 > 1e-5f) ? std::clamp((wx * vx + wy * vy) / len2, 0.0f, 1.0f) : 0.0f;
                                    const f32 dx = p.x - (a.x + vx * t);
                                    const f32 dy = p.y - (a.y + vy * t);
                                    return dx * dx + dy * dy;
                                };

                                if (isHovered_ && !gizmo_.IsHoveredOrActive()) {
                                    for (const auto& ring : ar.controlRings) {
                                        const entt::entity re = static_cast<entt::entity>(ring.entityId);
                                        if (!reg->valid(re)) continue;
                                        ImVec2 prevPt{};
                                        bool hasPrev = false;
                                        for (int s = 0; s <= kSegs; ++s) {
                                            const f32 ang = (static_cast<f32>(s % kSegs) / static_cast<f32>(kSegs)) * 6.2831853f;
                                            const Vec3 wp = ring.centerWS + (ring.axisU * std::cos(ang) + ring.axisV * std::sin(ang)) * ring.radius;
                                            ImVec2 sp{};
                                            if (WorldToScreen(wp, lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, sp)) {
                                                if (hasPrev) {
                                                    const f32 d2 = ptSegDistSq(mp, prevPt, sp);
                                                    if (d2 < bestRingDistSq) {
                                                        bestRingDistSq = d2;
                                                        hoveredRingEnt = re;
                                                    }
                                                }
                                                prevPt = sp;
                                                hasPrev = true;
                                            } else {
                                                hasPrev = false;
                                            }
                                        }
                                    }
                                    if (hoveredRingEnt != entt::null && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                                        EditorContext::SetSelectedEntity(hoveredRingEnt);
                                        clickedIcon = true;
                                    }
                                }

                                const entt::entity curSel = EditorContext::GetSelectedEntity();
                                for (const auto& ring : ar.controlRings) {
                                    const entt::entity re = static_cast<entt::entity>(ring.entityId);
                                    if (!reg->valid(re)) continue;
                                    const bool isRingSel = (re == curSel);
                                    const bool isRingHov = (re == hoveredRingEnt);
                                    const ImU32 col = isRingSel
                                        ? IM_COL32(255, 230, 70, 255)
                                        : (isRingHov
                                            ? IM_COL32(255, 255, 255, 255)
                                            : IM_COL32(
                                                static_cast<u8>(std::clamp(ring.color.x, 0.0f, 1.0f) * 255.0f),
                                                static_cast<u8>(std::clamp(ring.color.y, 0.0f, 1.0f) * 255.0f),
                                                static_cast<u8>(std::clamp(ring.color.z, 0.0f, 1.0f) * 255.0f),
                                                235));
                                    const f32 thick = isRingSel ? 3.2f : (isRingHov ? 2.8f : 1.9f);
                                    ImVec2 prevPt{};
                                    bool hasPrev = false;
                                    for (int s = 0; s <= kSegs; ++s) {
                                        const f32 ang = (static_cast<f32>(s % kSegs) / static_cast<f32>(kSegs)) * 6.2831853f;
                                        const Vec3 wp = ring.centerWS + (ring.axisU * std::cos(ang) + ring.axisV * std::sin(ang)) * ring.radius;
                                        ImVec2 sp{};
                                        if (WorldToScreen(wp, lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, sp)) {
                                            if (hasPrev) dl->AddLine(prevPt, sp, col, thick);
                                            prevPt = sp;
                                            hasPrev = true;
                                        } else {
                                            hasPrev = false;
                                        }
                                    }
                                    if (isRingSel || isRingHov) {
                                        ImVec2 cp{};
                                        if (WorldToScreen(ring.centerWS, lastViewProj_, imageMinX_, imageMinY_, imageWidth_, imageHeight_, cp)) {
                                            dl->AddText(ImVec2(cp.x + 8.0f, cp.y - 8.0f), col, ring.name.c_str());
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Edit Group Mode HUD Banner + Esc shortcut + Double-Click to enter Edit Group
                    if (auto* regEdit = EditorContext::GetRegistry()) {
                        const entt::entity editGrp = EditorContext::GetEditingGroup();
                        if (editGrp != entt::null && regEdit->valid(editGrp)) {
                            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                                EditorContext::ExitEditingGroup();
                                EditorContext::SetSelectedEntity(editGrp);
                            } else {
                                std::string gName = "Group";
                                if (const auto* gt = regEdit->try_get<TagComponent>(editGrp)) gName = gt->name;
                                const std::string banner = "EDIT GROUP: " + gName + "  (Click parts inside | Esc to exit)";
                                const ImVec2 tsz = ImGui::CalcTextSize(banner.c_str());
                                const ImVec2 bMin(imgMin.x + 12.0f, imgMin.y + 10.0f);
                                const ImVec2 bMax(bMin.x + tsz.x + 20.0f, bMin.y + tsz.y + 12.0f);
                                dl->AddRectFilled(bMin, bMax, IM_COL32(175, 95, 22, 235), 5.0f);
                                dl->AddRect(bMin, bMax, IM_COL32(255, 215, 95, 255), 5.0f, 0, 1.5f);
                                dl->AddText(ImVec2(bMin.x + 10.0f, bMin.y + 6.0f), IM_COL32(255, 252, 240, 255), banner.c_str());
                            }
                        } else if (isHovered_ && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                            const entt::entity sel = EditorContext::GetSelectedEntity();
                            if (sel != entt::null && regEdit->valid(sel)) {
                                const auto* st = regEdit->try_get<TagComponent>(sel);
                                const bool isGrp = (st && st->tag == "Group") ||
                                    (regEdit->all_of<ChildrenComponent>(sel) && !regEdit->all_of<MeshComponent>(sel));
                                if (isGrp) EditorContext::SetEditingGroup(sel);
                            }
                        }
                    }

                    // Picture-in-Picture (PiP) Camera Preview Card
                    if (pipHasFrame_ && pipRenderer_.IsInitialized()) {
                        const auto pipSrv = pipRenderer_.GetDisplaySrv(false);
                        if (pipSrv.Valid() && imageWidth_ > 340.0f && imageHeight_ > 220.0f) {
                            const f32 pw = 256.0f, ph = 144.0f, margin = 14.0f;
                            const ImVec2 cardMin(imgMax.x - pw - margin, imgMax.y - ph - margin - 20.0f);
                            const ImVec2 cardMax(imgMax.x - margin, imgMax.y - margin);
                            dl->AddRectFilled(ImVec2(cardMin.x - 2, cardMin.y - 2), ImVec2(cardMax.x + 2, cardMax.y + 2), IM_COL32(18, 20, 26, 235), 5.0f);
                            dl->AddRect(ImVec2(cardMin.x - 2, cardMin.y - 2), ImVec2(cardMax.x + 2, cardMax.y + 2), IM_COL32(90, 175, 255, 230), 5.0f, 0, 1.6f);
                            dl->AddText(ImVec2(cardMin.x + 6, cardMin.y + 3), IM_COL32(230, 240, 255, 255), ("Camera Preview: " + pipCameraName_).c_str());
                            dl->AddImage(static_cast<ImTextureID>(pipSrv.gpuPtr), ImVec2(cardMin.x, cardMin.y + 20.0f), cardMax);
                        }
                    }
                    dl->PopClipRect();
                }
            }

            if (EditorContext::IsPlaying()) {
                auto& uiState = UI::RuntimeUIState::Get();
                if (InputMap::Get().IsActionPressed("Pause")) {
                    uiState.isPaused = !uiState.isPaused;
                }
                const auto hudAct = UI::DrawRuntimeHudOverlay(
                    EditorContext::GetRegistry(), imgMin, imgMax, ImGui::GetIO().DeltaTime, true);
                if (hudAct.action == "Resume") {
                    uiState.isPaused = false;
                } else if (hudAct.action == "SaveGame") {
                    Gameplay::SaveGameSystem::SaveSlot(EditorContext::GetRegistry(), "StrataEditorPIE", hudAct.param.empty() ? "slot1" : hudAct.param);
                } else if (hudAct.action == "LoadGame") {
                    Gameplay::SaveGameSystem::LoadSlot(EditorContext::GetRegistry(), "StrataEditorPIE", hudAct.param.empty() ? "slot1" : hudAct.param);
                } else if (hudAct.action == "OpenLevel" && !hudAct.param.empty()) {
                    EditorContext::LoadScene(hudAct.param);
                } else if (hudAct.action == "RestartGame") {
                    uiState.ResetRun();
                    EditorContext::RestorePlaySnapshot();
                } else if (hudAct.action == "QuitGame") {
                    uiState.ResetRun();
                    EditorContext::SetPlaying(false);
                }
            }

            isHovered_ = ImGui::IsItemHovered();

            const bool isWeightPainting = Animation::AutoRigLivePreviewState::Get().active &&
                                          Animation::AutoRigLivePreviewState::Get().weightPaintMode;
            if (!gameView_ && !isWeightPainting) {
                RenderAndManipulateGizmo();
            }

            if (!clickedIcon && !isWeightPainting && isHovered_ && !gizmo_.IsHoveredOrActive() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                ImVec2 mp = ImGui::GetMousePos();
                PerformPicking(mp.x, mp.y);
            }
        } else {
            isHovered_ = ImGui::IsWindowHovered();
            ImGui::TextUnformatted("Viewport 3D not initialized.");
        }
    }
    ImGui::End();
}

void ViewportPanel::RenderEmbedded(entt::registry* customRegistry, entt::entity& selectedEntity, const char* idPrefix) noexcept {
    if (!customRegistry) return;
    if (!sceneRenderer_.IsInitialized()) {
        sceneRenderer_.Initialize(800, 600);
    }

    ImGui::PushID(idPrefix ? idPrefix : "EmbeddedVP");

    if (ImGui::RadioButton("Move (W)", gizmo_.mode == GizmoMode::Translate)) gizmo_.mode = GizmoMode::Translate;
    ImGui::SameLine();
    if (ImGui::RadioButton("Rotate (E)", gizmo_.mode == GizmoMode::Rotate))  gizmo_.mode = GizmoMode::Rotate;
    ImGui::SameLine();
    if (ImGui::RadioButton("Scale (R)", gizmo_.mode == GizmoMode::Scale))    gizmo_.mode = GizmoMode::Scale;
    ImGui::SameLine();
    if (ImGui::Button(gizmo_.localSpace ? "Local" : "Global")) gizmo_.localSpace = !gizmo_.localSpace;
    ImGui::SameLine();
    if (ImGui::Button("Focus (F)")) pendingFocusRequest_ = true;

    ImGui::SameLine();
    const char* viewModes[] = { "Lit", "Normals", "Wireframe" };
    int vm = static_cast<int>(viewMode_);
    ImGui::SetNextItemWidth(85.0f);
    if (ImGui::Combo("##ViewMode", &vm, viewModes, 3)) {
        viewMode_ = static_cast<ViewMode>(vm);
    }

    ImGui::SameLine();
    if (ImGui::Button("GI")) ImGui::OpenPopup("ViewportGiPopup");
    RenderGiPopup(
        sceneRenderer_.strataGiEnabled,
        sceneRenderer_.strataGiMode,
        sceneRenderer_.strataGi15HzBayer,
        sceneRenderer_.strataGiDebugOnly,
        sceneRenderer_.strataGiIntensity,
        sceneRenderer_.strataGiRadius
    );

    ImGui::SameLine();
    if (ImGui::Button("Light")) ImGui::OpenPopup("ViewportLightPopup");
    RenderLightPopup(
        sceneRenderer_.globalRainWetness,
        sceneRenderer_.useClusteredLighting,
        sceneRenderer_.shadowsEnabled,
        sceneRenderer_.useDifferentialShadowCache,
        sceneRenderer_.staticShadowCacheValid,
        sceneRenderer_.lightDir,
        sceneRenderer_.lightDiffuse,
        sceneRenderer_.lightAmbient
    );

    ImGui::SameLine();
    DrawQuickAntiAliasingSelector();

    ImGui::SameLine();
    RenderResolutionControl("EmbeddedViewportResPopup");

    ImGui::Separator();

    ImVec2 avail = ImGui::GetContentRegionAvail();
    u32 targetW = 0;
    u32 targetH = 0;
    if (avail.x >= 64.0f && avail.y >= 64.0f) {
        ComputeTargetResolution(avail.x, avail.y, targetW, targetH);
    }
    if (sceneRenderer_.IsInitialized() && targetW >= 64u && targetH >= 64u &&
        (targetW != sceneRenderer_.GetWidth() || targetH != sceneRenderer_.GetHeight())) {
        pendingResizeWidth_  = targetW;
        pendingResizeHeight_ = targetH;
    }

    const auto& pp      = Renderer::GetGlobalPostProcessSettings();
    const auto& cineCam = Renderer::GetGlobalCineCameraSettings();
    const auto displaySrv = sceneRenderer_.GetDisplaySrv(pp.enabled || cineCam.enabled);

    if (sceneRenderer_.IsInitialized() && displaySrv.Valid() && avail.x > 1.0f && avail.y > 1.0f) {
        ImVec2 drawSize = avail;
        const f32 rtW = static_cast<f32>(sceneRenderer_.GetWidth());
        const f32 rtH = static_cast<f32>(sceneRenderer_.GetHeight());
        if (rtW > 1.0f && rtH > 1.0f) {
            const f32 rtAspect    = rtW / rtH;
            const f32 availAspect = avail.x / avail.y;
            if (std::abs(rtAspect - availAspect) > 0.002f) {
                if (availAspect > rtAspect) {
                    drawSize.y = avail.y;
                    drawSize.x = avail.y * rtAspect;
                } else {
                    drawSize.x = avail.x;
                    drawSize.y = avail.x / rtAspect;
                }
            }
        }

        const f32 padX = std::max(0.0f, (avail.x - drawSize.x) * 0.5f);
        const f32 padY = std::max(0.0f, (avail.y - drawSize.y) * 0.5f);
        ImVec2 cursor = ImGui::GetCursorPos();
        ImGui::SetCursorPos(ImVec2(cursor.x + padX, cursor.y + padY));

        ImGui::Image(static_cast<ImTextureID>(displaySrv.gpuPtr), drawSize, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));

        ImVec2 imgMin = ImGui::GetItemRectMin();
        ImVec2 imgMax = ImGui::GetItemRectMax();
        imageMinX_   = imgMin.x;
        imageMinY_   = imgMin.y;
        imageWidth_  = imgMax.x - imgMin.x;
        imageHeight_ = imgMax.y - imgMin.y;

        isHovered_ = ImGui::IsItemHovered();

        const auto savedSelection = EditorContext::GetSelectedEntities();
        EditorContext::SetSelectedEntity(selectedEntity);

        if (pendingFocusRequest_) {
            pendingFocusRequest_ = false;
            camera_.FocusOnSelected(customRegistry);
        }

        gizmo_.RenderAndManipulate(
            customRegistry,
            camera_.position,
            lastViewProj_,
            imageMinX_,
            imageMinY_,
            imageWidth_,
            imageHeight_,
            isHovered_
        );

        if (isHovered_ && !gizmo_.IsHoveredOrActive() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            ImVec2 mp = ImGui::GetMousePos();
            PickEntityInViewport(
                customRegistry,
                camera_.position,
                lastViewProj_,
                imageMinX_,
                imageMinY_,
                imageWidth_,
                imageHeight_,
                mp.x,
                mp.y
            );
            selectedEntity = EditorContext::GetSelectedEntity();
        }

        EditorContext::ClearSelection();
        for (auto e : savedSelection) {
            EditorContext::ToggleEntitySelection(e);
        }
    } else {
        isHovered_ = ImGui::IsWindowHovered();
        ImGui::TextDisabled("Initializing Construct 3D Viewport...");
    }

    ImGui::PopID();
}

} // namespace StrataEngine
