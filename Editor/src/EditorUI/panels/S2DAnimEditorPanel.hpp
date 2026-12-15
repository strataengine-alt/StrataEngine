#pragma once

#include "Core/ECS.hpp"
#include "Core/S2DAnimAsset.hpp"
#include "Core/PathResolver.hpp"
#include "Core/SpriteAsset.hpp"
#include "Core/Types.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "Gameplay/S2DAnimRuntime.hpp"
#include "RHI/TextureLoader.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace StrataEngine {

class S2DAnimEditorPanel {
public:
    S2DAnimEditorPanel() {
        source_ = S2DAnim::AnimSourceAsset::BuildDefaultPreset();
        bp_     = S2DAnim::AnimLogicGraphAsset::BuildDefaultLocomotion();
    }

    void Render() noexcept {
        ProcessPendingRequests();

        if (!ImGui::Begin("2D Anim Studio (S2D)")) {
            ImGui::End();
            return;
        }

        DrawToolbar();
        ImGui::Separator();

        if (ImGui::BeginTabBar("S2DAnimMainTabs")) {
            const ImGuiTabItemFlags animFlags = (requestedTab_ == 0) ? ImGuiTabItemFlags_SetSelected : 0;
            const ImGuiTabItemFlags bpFlags   = (requestedTab_ == 1) ? ImGuiTabItemFlags_SetSelected : 0;
            requestedTab_ = -1;

            if (ImGui::BeginTabItem("Animations (Source & Notifies)", nullptr, animFlags)) {
                DrawAnimationsTab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("AnimGraph & State Machine", nullptr, bpFlags)) {
                DrawAnimLogicGraphTab();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }

        ImGui::End();
    }

private:
    static std::string OpenFileDialog(const char* filter, const char* title) {
        char buf[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = filter;
        ofn.lpstrFile   = buf;
        ofn.nMaxFile    = MAX_PATH;
        ofn.lpstrTitle  = title;
        ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) return std::string(buf);
        return {};
    }

    static std::string SaveFileDialog(const char* filter, const char* defExt, const char* defaultName) {
        char buf[MAX_PATH] = {};
        if (defaultName) std::strncpy(buf, defaultName, MAX_PATH - 1);
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = filter;
        ofn.lpstrFile   = buf;
        ofn.nMaxFile    = MAX_PATH;
        ofn.lpstrDefExt = defExt;
        ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
        if (GetSaveFileNameA(&ofn)) return std::string(buf);
        return {};
    }

    static const char* SectorName(u32 n, u32 idx) noexcept {
        if (n == 8u) {
            static const char* k8[8] = { "N (Up)", "NE", "E (Right)", "SE", "S (Down)", "SW", "W (Left)", "NW" };
            return k8[idx % 8u];
        }
        static const char* k4[4] = { "Up (W)", "Right (D)", "Down (S)", "Left (A)" };
        return k4[idx % 4u];
    }

    static const char* CondKindLabel(S2DAnim::TransitionCondKind k) noexcept {
        switch (k) {
            case S2DAnim::TransitionCondKind::SpeedGreater:     return "Speed >";
            case S2DAnim::TransitionCondKind::SpeedLessEqual:   return "Speed <=";
            case S2DAnim::TransitionCondKind::VelocityYGreater: return "VelY >";
            case S2DAnim::TransitionCondKind::VelocityYLess:    return "VelY <";
            case S2DAnim::TransitionCondKind::IsGrounded:       return "IsGrounded";
            case S2DAnim::TransitionCondKind::NotGrounded:      return "!IsGrounded";
            case S2DAnim::TransitionCondKind::AnimFinished:     return "AnimFinished";
            case S2DAnim::TransitionCondKind::ActionPressed:    return "ActionPressed";
            case S2DAnim::TransitionCondKind::Always:           return "Always";
        }
        return "Rule";
    }

    void ProcessPendingRequests() {
        auto& req = S2DAnim::S2DAnimEditorRequest::Get();
        if (!req.pendingSourcePath.empty()) {
            LoadSource(req.pendingSourcePath);
            req.pendingSourcePath.clear();
            requestedTab_ = 0;
        }
        if (!req.pendingLogicGraphPath.empty()) {
            LoadLogicGraph(req.pendingLogicGraphPath);
            req.pendingLogicGraphPath.clear();
            if (!bp_.animSourcePath.empty()) {
                LoadSource(bp_.animSourcePath);
            }
            requestedTab_ = 1;
        }
    }

    void LoadSource(const std::string& path) {
        S2DAnim::AnimSourceAsset loaded{};
        if (loaded.LoadFromFile(path)) {
            source_     = std::move(loaded);
            sourcePath_ = path;
            selectedSeqIdx_ = 0;
            previewSector_  = 0;
            previewFrame_   = 0;
            S2DAnim::S2DAnimAssetCache::Get().InvalidateSource(path);
            ConsolePanel::LogInfo("S2DAnim AnimSource cargado: " + std::filesystem::path(path).filename().string());
        }
    }

    void LoadLogicGraph(const std::string& path) {
        S2DAnim::AnimLogicGraphAsset loaded{};
        if (loaded.LoadFromFile(path)) {
            bp_     = std::move(loaded);
            bpPath_ = path;
            selectedStateId_      = bp_.stateMachine.entryStateId;
            selectedTransitionId_ = 0u;
            S2DAnim::S2DAnimAssetCache::Get().InvalidateLogicGraph(path);
            ConsolePanel::LogInfo("S2DAnim AnimLogicGraph cargado: " + std::filesystem::path(path).filename().string());
        }
    }

    void DrawToolbar() {
        if (ImGui::Button("New Preset")) {
            source_ = S2DAnim::AnimSourceAsset::BuildDefaultPreset();
            bp_     = S2DAnim::AnimLogicGraphAsset::BuildDefaultLocomotion();
            sourcePath_.clear();
            bpPath_.clear();
            selectedSeqIdx_ = 0;
        }
        ImGui::SameLine();
        if (ImGui::Button("Load Source")) {
            const std::string p = OpenFileDialog("S2D AnimSource (*.sanimsrc.json)\0*.sanimsrc.json\0All (*.*)\0*.*\0", "Open S2D Source");
            if (!p.empty()) LoadSource(p);
        }
        ImGui::SameLine();
        if (ImGui::Button("Save Source")) {
            std::string p = sourcePath_;
            if (p.empty()) {
                p = SaveFileDialog("S2D AnimSource (*.sanimsrc.json)\0*.sanimsrc.json\0", "json", "Hero_AnimSource.sanimsrc.json");
            }
            if (!p.empty() && source_.SaveToFile(p)) {
                sourcePath_ = p;
                bp_.animSourcePath = p;
                S2DAnim::S2DAnimAssetCache::Get().InvalidateSource(p);
                ConsolePanel::LogInfo("S2D Source guardado: " + p);
            }
        }
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        if (ImGui::Button("Load S2D Graph")) {
            const std::string p = OpenFileDialog("S2D State Graph (*.sanimbp.json)\0*.sanimbp.json\0All (*.*)\0*.*\0", "Open S2D State Graph");
            if (!p.empty()) LoadLogicGraph(p);
        }
        ImGui::SameLine();
        if (ImGui::Button("Save S2D Graph")) {
            std::string p = bpPath_;
            if (p.empty()) {
                p = SaveFileDialog("S2D State Graph (*.sanimbp.json)\0*.sanimbp.json\0", "json", "Hero_AnimBP.sanimbp.json");
            }
            if (!sourcePath_.empty()) bp_.animSourcePath = sourcePath_;
            if (!p.empty() && bp_.SaveToFile(p)) {
                bpPath_ = p;
                S2DAnim::S2DAnimAssetCache::Get().InvalidateLogicGraph(p);
                ConsolePanel::LogInfo("S2D State Graph guardado: " + p);
            }
        }
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.25f, 1.0f));
        if (ImGui::Button("Apply to Selected")) {
            auto* reg = EditorContext::GetRegistry();
            auto  sel = EditorContext::GetSelectedEntity();
            if (reg && reg->valid(sel)) {
                if (!reg->all_of<Sprite2DComponent>(sel)) reg->emplace<Sprite2DComponent>(sel);
                auto& zd = reg->get_or_emplace<S2DAnimAnimComponent>(sel);
                zd.enabled = true;
                if (!sourcePath_.empty()) zd.animSourcePath    = sourcePath_;
                if (!bpPath_.empty())     zd.animLogicGraphPath = bpPath_;
                S2DAnim::S2DAnimAssetCache::Get().Clear();
                ConsolePanel::LogInfo("S2DAnimAnimComponent aplicado a la entidad seleccionada.");
            } else {
                ConsolePanel::LogWarning("Selecciona una entidad en el Outliner primero.");
            }
        }
        ImGui::PopStyleColor();

        ImGui::SameLine();
        if (ImGui::Button("Test Override: Attack")) {
            auto* reg = EditorContext::GetRegistry();
            auto  sel = EditorContext::GetSelectedEntity();
            if (reg && reg->valid(sel)) {
                Gameplay::S2DAnimRuntime::PlayAnimationOverride(reg, sel, "Attack");
            }
        }
    }

    // =========================================================================
    // TAB 1: ANIMATIONS (Animation Source, Directional Compass & Notifies)
    // =========================================================================
    void DrawAnimationsTab() {
        const f32 availW = ImGui::GetContentRegionAvail().x;
        const f32 leftW  = 210.0f;
        const f32 rightW = 310.0f;
        const f32 midW   = std::max(260.0f, availW - leftW - rightW - 16.0f);

        // Left: Asset Browser (Anim Sequences)
        if (ImGui::BeginChild("ZDSeqList", ImVec2(leftW, 0.0f), true)) {
            ImGui::TextColored(ImVec4(0.65f, 0.85f, 1.0f, 1.0f), "Asset Browser (Sequences)");
            if (ImGui::SmallButton("+ Add New")) {
                S2DAnim::AnimSequence ns{};
                ns.name = "Seq_" + std::to_string(source_.sequences.size() + 1);
                ns.EnsureDirections();
                source_.sequences.push_back(std::move(ns));
                selectedSeqIdx_ = source_.sequences.size() - 1;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Delete") && source_.sequences.size() > 1 && selectedSeqIdx_ < source_.sequences.size()) {
                source_.sequences.erase(source_.sequences.begin() + static_cast<ptrdiff_t>(selectedSeqIdx_));
                if (selectedSeqIdx_ >= source_.sequences.size()) selectedSeqIdx_ = source_.sequences.size() - 1;
            }
            ImGui::Separator();

            for (size_t i = 0; i < source_.sequences.size(); ++i) {
                const auto& seq = source_.sequences[i];
                const bool sel = (i == selectedSeqIdx_);
                char label[128];
                std::snprintf(label, sizeof(label), "%s [%uD | %uf]",
                              seq.name.c_str(),
                              seq.multiDirectional ? seq.directionCount : 1u,
                              seq.frameCount);
                if (ImGui::Selectable(label, sel)) {
                    selectedSeqIdx_ = i;
                    previewFrame_   = 0u;
                    previewTimer_   = 0.0f;
                }
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::TextDisabled("Source Notifies");
            if (selectedSeqIdx_ < source_.sequences.size()) {
                const auto& seq = source_.sequences[selectedSeqIdx_];
                for (const auto& n : seq.notifies) {
                    ImGui::BulletText("[f%u] %s", n.frame, n.name.c_str());
                }
                for (const auto& ns : seq.notifyStates) {
                    ImGui::BulletText("[f%u-%u] %s", ns.startFrame, ns.endFrame, ns.name.c_str());
                }
            }
        }
        ImGui::EndChild();

        ImGui::SameLine();

        // Center: Preview Viewport (top) + Notifies Timeline (bottom)
        if (ImGui::BeginChild("ZDCenterCol", ImVec2(midW, 0.0f), false)) {
            const f32 totalH = ImGui::GetContentRegionAvail().y;
            const f32 prevH  = std::max(180.0f, totalH * 0.56f);

            if (ImGui::BeginChild("ZDPreviewBox", ImVec2(0.0f, prevH), true)) {
                DrawSequencePreview();
            }
            ImGui::EndChild();

            if (ImGui::BeginChild("ZDTimelineBox", ImVec2(0.0f, 0.0f), true)) {
                DrawNotifiesTimeline();
            }
            ImGui::EndChild();
        }
        ImGui::EndChild();

        ImGui::SameLine();

        // Right: Asset Details (Multi-Directional Compass + Sector Assets + 2D Sockets)
        if (ImGui::BeginChild("ZDAssetDetails", ImVec2(0.0f, 0.0f), true)) {
            DrawSequenceDetails();
        }
        ImGui::EndChild();
    }

    void DrawSequencePreview() {
        if (selectedSeqIdx_ >= source_.sequences.size()) {
            ImGui::TextDisabled("Selecciona una secuencia.");
            return;
        }
        auto& seq = source_.sequences[selectedSeqIdx_];
        seq.EnsureDirections();

        const u32 nDirs  = seq.multiDirectional ? ((seq.directionCount == 8u) ? 8u : 4u) : 1u;
        const u32 sector = std::min(previewSector_, nDirs - 1u);
        const auto& dirEntry = seq.directions[sector];

        ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.35f, 1.0f),
                           "%s  |  Sector %u: %s  |  Frame %u / %u",
                           seq.name.c_str(), sector, SectorName(nDirs, sector),
                           previewFrame_, std::max(1u, seq.frameCount) - 1u);
        ImGui::Separator();

        // Advance preview playback
        const u32 fCount = std::max(1u, seq.frameCount);
        if (previewPlaying_ && fCount > 1u) {
            previewTimer_ += std::min(ImGui::GetIO().DeltaTime, 0.1f);
            const f32 dur = 1.0f / std::max(0.1f, seq.fps);
            if (previewTimer_ >= dur) {
                previewTimer_ -= dur;
                previewFrame_ = (previewFrame_ + 1u < fCount) ? (previewFrame_ + 1u) : (seq.loop ? 0u : fCount - 1u);
            }
        }
        if (previewFrame_ >= fCount) previewFrame_ = 0u;

        // Resolve preview texture & UV
        std::string texPath = dirEntry.assetPath;
        Vec2 uvMin(0.0f, 0.0f), uvMax(1.0f, 1.0f);
        bool resolvedUV = false;

        if (!texPath.empty()) {
            const bool isFlip = texPath.size() >= 11 && texPath.rfind(".sflip.json") == texPath.size() - 11;
            if (isFlip) {
                if (const auto* fb = Sprites::FlipbookCache::Get().GetOrLoad(texPath)) {
                    texPath = fb->texturePath;
                    const auto* clip = fb->FindClip(seq.name);
                    if (!clip && !fb->clips.empty()) clip = &fb->clips.front();
                    if (clip && !clip->frames.empty()) {
                        const u32 idx = std::min(previewFrame_, static_cast<u32>(clip->frames.size()) - 1u);
                        uvMin = clip->frames[idx].uvMin;
                        uvMax = clip->frames[idx].uvMax;
                        resolvedUV = true;
                    }
                }
            }
            if (!resolvedUV) {
                const u32 cols = std::max(1u, dirEntry.gridCols);
                const u32 rows = std::max(1u, dirEntry.gridRows);
                const u32 idx  = previewFrame_ % (cols * rows);
                const u32 c    = idx % cols;
                const u32 r    = idx / cols;
                uvMin = Vec2(static_cast<f32>(c) / static_cast<f32>(cols), static_cast<f32>(r) / static_cast<f32>(rows));
                uvMax = Vec2(static_cast<f32>(c + 1u) / static_cast<f32>(cols), static_cast<f32>(r + 1u) / static_cast<f32>(rows));
            }
        }

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const f32 side = std::max(96.0f, std::min(avail.x, avail.y) - 8.0f);
        const ImVec2 p0(ImGui::GetCursorScreenPos().x + (avail.x - side) * 0.5f,
                        ImGui::GetCursorScreenPos().y + (avail.y - side) * 0.5f);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, ImVec2(p0.x + side, p0.y + side), IM_COL32(28, 30, 34, 255), 4.0f);
        dl->AddRect(p0, ImVec2(p0.x + side, p0.y + side), IM_COL32(70, 74, 82, 255), 4.0f);

        if (!texPath.empty()) {
            const auto srv = RHI::TextureLoader::Get().GetOrLoadSrv(texPath, false);
            if (srv.Valid()) {
                const ImVec2 uv0(dirEntry.flipX ? uvMax.x : uvMin.x, uvMin.y);
                const ImVec2 uv1(dirEntry.flipX ? uvMin.x : uvMax.x, uvMax.y);
                dl->AddImage(static_cast<ImTextureID>(srv.gpuPtr), p0, ImVec2(p0.x + side, p0.y + side), uv0, uv1);
            }
        } else {
            dl->AddText(ImVec2(p0.x + 12.0f, p0.y + side * 0.45f), IM_COL32(160, 165, 175, 255),
                        "Arrastra un .sflip.json o .png al sector");
        }

        // Draw 2D Sockets overlay
        for (const auto& sk : seq.sockets) {
            const f32 sx = p0.x + std::clamp(0.5f + sk.offset.x * 0.4f, 0.05f, 0.95f) * side;
            const f32 sy = p0.y + std::clamp(1.0f - sk.offset.y * 0.45f, 0.05f, 0.95f) * side;
            dl->AddCircle(ImVec2(sx, sy), 6.0f, IM_COL32(60, 230, 255, 255), 12, 2.0f);
            dl->AddText(ImVec2(sx + 8.0f, sy - 7.0f), IM_COL32(130, 240, 255, 255), sk.name.c_str());
        }
    }

    void DrawNotifiesTimeline() {
        if (selectedSeqIdx_ >= source_.sequences.size()) return;
        auto& seq = source_.sequences[selectedSeqIdx_];
        const u32 fCount = std::max(1u, seq.frameCount);

        if (ImGui::SmallButton(previewPlaying_ ? "Pause" : "Play")) previewPlaying_ = !previewPlaying_;
        ImGui::SameLine();
        if (ImGui::SmallButton("<")) previewFrame_ = (previewFrame_ > 0) ? (previewFrame_ - 1u) : (fCount - 1u);
        ImGui::SameLine();
        if (ImGui::SmallButton(">")) previewFrame_ = (previewFrame_ + 1u) % fCount;
        ImGui::SameLine();
        if (ImGui::SmallButton("+ Add Notify")) {
            seq.notifies.push_back({ "Footstep_Cue", previewFrame_, S2DAnim::NotifyKind::Signal, "Footstep", 1.0f });
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("+ Add NotifyState")) {
            const u32 endF = std::min(fCount - 1u, previewFrame_ + 1u);
            seq.notifyStates.push_back({ "MeleeHitbox", previewFrame_, endF, S2DAnim::NotifyStateKind::HitboxWindow, "Sword" });
        }

        ImGui::Separator();

        // Visual Frame Ruler & Notify Tracks
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const f32 w = std::max(180.0f, ImGui::GetContentRegionAvail().x - 4.0f);
        const f32 h = 76.0f;
        ImGui::InvisibleButton("ZDTimelineTrack", ImVec2(w, h));
        ImDrawList* dl = ImGui::GetWindowDrawList();

        dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h), IM_COL32(22, 24, 28, 255), 3.0f);
        dl->AddRect(p0, ImVec2(p0.x + w, p0.y + h), IM_COL32(65, 68, 76, 255), 3.0f);

        const f32 stepX = w / static_cast<f32>(fCount);
        for (u32 f = 0; f <= fCount; ++f) {
            const f32 x = p0.x + static_cast<f32>(f) * stepX;
            dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p0.y + h), IM_COL32(55, 58, 66, 180));
            if (f < fCount) {
                char num[16];
                std::snprintf(num, sizeof(num), "%u", f);
                dl->AddText(ImVec2(x + 3.0f, p0.y + 2.0f), IM_COL32(180, 185, 195, 255), num);
            }
        }

        // Scrubbing by clicking/dragging timeline
        if (ImGui::IsItemActive() || (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
            const f32 mx = ImGui::GetIO().MousePos.x - p0.x;
            previewFrame_ = static_cast<u32>(std::clamp(mx / std::max(1.0f, stepX), 0.0f, static_cast<f32>(fCount - 1u)));
            previewPlaying_ = false;
        }

        // Track 1: Single-frame Notifies (violet diamonds like S2DAnim)
        for (const auto& n : seq.notifies) {
            const f32 x = p0.x + (static_cast<f32>(std::min(n.frame, fCount - 1u)) + 0.15f) * stepX;
            const f32 y = p0.y + 30.0f;
            dl->AddQuadFilled(ImVec2(x, y - 6), ImVec2(x + 6, y), ImVec2(x, y + 6), ImVec2(x - 6, y), IM_COL32(145, 95, 225, 255));
            dl->AddRectFilled(ImVec2(x + 6, y - 8), ImVec2(std::min(p0.x + w - 2.0f, x + 98.0f), y + 8), IM_COL32(92, 62, 155, 220), 2.0f);
            dl->AddText(ImVec2(x + 9, y - 6), IM_COL32(235, 235, 255, 255), n.name.c_str());
        }

        // Track 2: Frame-range NotifyStates (amber/teal bars)
        for (const auto& ns : seq.notifyStates) {
            const f32 x0 = p0.x + static_cast<f32>(std::min(ns.startFrame, fCount - 1u)) * stepX;
            const f32 x1 = p0.x + static_cast<f32>(std::min(ns.endFrame + 1u, fCount)) * stepX;
            const f32 y  = p0.y + 54.0f;
            const ImU32 col = (ns.kind == S2DAnim::NotifyStateKind::HitboxWindow)
                ? IM_COL32(215, 110, 45, 225) : IM_COL32(55, 170, 145, 225);
            dl->AddRectFilled(ImVec2(x0 + 2, y - 9), ImVec2(std::max(x0 + 24.0f, x1 - 2), y + 9), col, 3.0f);
            dl->AddText(ImVec2(x0 + 6, y - 6), IM_COL32(255, 255, 255, 255), ns.name.c_str());
        }

        // Playhead line
        const f32 phX = p0.x + (static_cast<f32>(previewFrame_) + 0.5f) * stepX;
        dl->AddLine(ImVec2(phX, p0.y), ImVec2(phX, p0.y + h), IM_COL32(235, 65, 65, 255), 2.0f);

        // Quick inline editor for Notifies & NotifyStates
        for (size_t i = 0; i < seq.notifies.size(); ++i) {
            auto& n = seq.notifies[i];
            ImGui::PushID(static_cast<int>(1000 + i));
            char nbuf[64]{};
            std::strncpy(nbuf, n.name.c_str(), sizeof(nbuf) - 1);
            ImGui::SetNextItemWidth(110.0f);
            if (ImGui::InputText("##NName", nbuf, sizeof(nbuf))) n.name = nbuf;
            ImGui::SameLine();
            int f = static_cast<int>(n.frame);
            ImGui::SetNextItemWidth(55.0f);
            if (ImGui::DragInt("F##NF", &f, 0.2f, 0, static_cast<int>(fCount - 1))) n.frame = static_cast<u32>(f);
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) { seq.notifies.erase(seq.notifies.begin() + static_cast<ptrdiff_t>(i)); ImGui::PopID(); break; }
            ImGui::PopID();
        }
        for (size_t i = 0; i < seq.notifyStates.size(); ++i) {
            auto& ns = seq.notifyStates[i];
            ImGui::PushID(static_cast<int>(2000 + i));
            char nbuf[64]{};
            std::strncpy(nbuf, ns.name.c_str(), sizeof(nbuf) - 1);
            ImGui::SetNextItemWidth(100.0f);
            if (ImGui::InputText("##NSName", nbuf, sizeof(nbuf))) ns.name = nbuf;
            ImGui::SameLine();
            int sf = static_cast<int>(ns.startFrame), ef = static_cast<int>(ns.endFrame);
            ImGui::SetNextItemWidth(45.0f);
            if (ImGui::DragInt("##NSSF", &sf, 0.2f, 0, static_cast<int>(fCount - 1))) ns.startFrame = static_cast<u32>(sf);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(45.0f);
            if (ImGui::DragInt("##NSEF", &ef, 0.2f, sf, static_cast<int>(fCount - 1))) ns.endFrame = static_cast<u32>(ef);
            ImGui::SameLine();
            int k = static_cast<int>(ns.kind);
            ImGui::SetNextItemWidth(95.0f);
            if (ImGui::Combo("##NSK", &k, "HitboxWindow\0Invulnerable\0SignalRange\0VFXTrail\0")) {
                ns.kind = static_cast<S2DAnim::NotifyStateKind>(k);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) { seq.notifyStates.erase(seq.notifyStates.begin() + static_cast<ptrdiff_t>(i)); ImGui::PopID(); break; }
            ImGui::PopID();
        }
    }

    void DrawSequenceDetails() {
        if (selectedSeqIdx_ >= source_.sequences.size()) return;
        auto& seq = source_.sequences[selectedSeqIdx_];

        ImGui::TextColored(ImVec4(0.65f, 0.85f, 1.0f, 1.0f), "Asset Details");
        ImGui::Separator();

        char nameBuf[64]{};
        std::strncpy(nameBuf, seq.name.c_str(), sizeof(nameBuf) - 1);
        if (ImGui::InputText("Sequence Name", nameBuf, sizeof(nameBuf))) seq.name = nameBuf;
        ImGui::DragFloat("FPS", &seq.fps, 0.25f, 1.0f, 60.0f);
        int fc = static_cast<int>(seq.frameCount);
        if (ImGui::DragInt("Frames", &fc, 0.25f, 1, 64)) seq.frameCount = static_cast<u32>(std::max(1, fc));
        ImGui::Checkbox("Loop", &seq.loop);

        ImGui::Separator();
        if (ImGui::Checkbox("Multi-Directional Sequence", &seq.multiDirectional)) {
            seq.EnsureDirections();
        }

        if (seq.multiDirectional) {
            int nChoice = (seq.directionCount == 8u) ? 1 : 0;
            ImGui::SetNextItemWidth(100.0f);
            if (ImGui::Combo("N (Dirs)", &nChoice, "4 (Diamond)\0" "8 (Octagon)\0")) {
                seq.directionCount = (nChoice == 1) ? 8u : 4u;
                seq.EnsureDirections();
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(80.0f);
            ImGui::DragFloat("Angle", &seq.directionAngleOffsetDeg, 1.0f, -180.0f, 180.0f, "%.1f");

            // Interactive S2DAnim Directional Compass Widget (Diamond / Octagon)
            DrawDirectionalCompass(seq);
        }

        seq.EnsureDirections();
        ImGui::Separator();
        ImGui::TextDisabled("Directional Flipbooks / Sheets");
        const u32 nDirs = static_cast<u32>(seq.directions.size());
        for (u32 i = 0; i < nDirs; ++i) {
            auto& d = seq.directions[i];
            ImGui::PushID(static_cast<int>(i));
            const bool isSel = (previewSector_ == i);
            if (isSel) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.85f, 0.35f, 1.0f));
            ImGui::Text("[%u] %s", i, seq.multiDirectional ? SectorName(nDirs, i) : "Default");
            if (isSel) ImGui::PopStyleColor();

            std::string shortName = d.assetPath.empty() ? "<None - Drop .sflip / .png>" : std::filesystem::path(d.assetPath).filename().string();
            ImGui::Button(shortName.c_str(), ImVec2(ImGui::GetContentRegionAvail().x - 36.0f, 0.0f));
            if (ImGui::IsItemClicked()) previewSector_ = i;
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                    d.assetPath = std::string(static_cast<const char*>(payload->Data));
                    previewSector_ = i;
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::SameLine();
            if (ImGui::Button("...")) {
                const std::string p = OpenFileDialog("Flipbook or Image (*.sflip.json;*.png)\0*.sflip.json;*.png;*.jpg\0All (*.*)\0*.*\0", "Select Sprite/Flipbook");
                if (!p.empty()) { d.assetPath = p; previewSector_ = i; }
            }

            ImGui::Checkbox("Flip X", &d.flipX);
            ImGui::SameLine();
            int c = static_cast<int>(d.gridCols), r = static_cast<int>(d.gridRows);
            ImGui::SetNextItemWidth(45.0f);
            if (ImGui::DragInt("C", &c, 0.2f, 1, 32)) d.gridCols = static_cast<u32>(std::max(1, c));
            ImGui::SameLine();
            ImGui::SetNextItemWidth(45.0f);
            if (ImGui::DragInt("R", &r, 0.2f, 1, 32)) d.gridRows = static_cast<u32>(std::max(1, r));
            ImGui::PopID();
        }

        // 2D Sockets
        ImGui::Separator();
        ImGui::TextDisabled("2D Sockets");
        if (ImGui::SmallButton("+ Add Socket")) {
            seq.sockets.push_back({ "Socket_" + std::to_string(seq.sockets.size() + 1), Vec2(0.4f, 0.9f) });
        }
        for (size_t i = 0; i < seq.sockets.size(); ++i) {
            auto& sk = seq.sockets[i];
            ImGui::PushID(static_cast<int>(3000 + i));
            char sbuf[64]{};
            std::strncpy(sbuf, sk.name.c_str(), sizeof(sbuf) - 1);
            ImGui::SetNextItemWidth(100.0f);
            if (ImGui::InputText("##SkName", sbuf, sizeof(sbuf))) sk.name = sbuf;
            ImGui::SameLine();
            ImGui::SetNextItemWidth(110.0f);
            ImGui::DragFloat2("##SkOff", &sk.offset.x, 0.02f);
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) { seq.sockets.erase(seq.sockets.begin() + static_cast<ptrdiff_t>(i)); ImGui::PopID(); break; }
            ImGui::PopID();
        }
    }

    void DrawDirectionalCompass(const S2DAnim::AnimSequence& seq) {
        const u32 n = (seq.directionCount == 8u) ? 8u : 4u;
        const f32 sz = 164.0f;
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 center(p0.x + sz * 0.5f + 40.0f, p0.y + sz * 0.5f);
        const f32 radius = sz * 0.44f;

        ImGui::InvisibleButton("ZDCompass", ImVec2(sz + 80.0f, sz));
        const bool hovered = ImGui::IsItemHovered();
        const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        dl->AddRectFilled(ImVec2(center.x - radius - 14, center.y - radius - 10),
                          ImVec2(center.x + radius + 14, center.y + radius + 10),
                          IM_COL32(20, 22, 26, 255), 5.0f);

        i32 hoveredSector = -1;
        Vec2 hoverDir(0.0f, 1.0f);
        if (hovered) {
            const ImVec2 mp = ImGui::GetIO().MousePos;
            const f32 dx = mp.x - center.x;
            const f32 dy = -(mp.y - center.y); // Screen Y down -> math Y up
            const f32 len = std::sqrt(dx * dx + dy * dy);
            if (len > 4.0f) {
                hoverDir = Vec2(dx / len, dy / len);
                hoveredSector = static_cast<i32>(seq.ResolveSector(hoverDir));
                if (clicked) previewSector_ = static_cast<u32>(hoveredSector);
            }
        }

        const f32 sectorSpan = 360.0f / static_cast<f32>(n);
        for (u32 i = 0; i < n; ++i) {
            const f32 a0 = DegToRad(static_cast<f32>(i) * sectorSpan - sectorSpan * 0.5f + seq.directionAngleOffsetDeg);
            const f32 a1 = DegToRad(static_cast<f32>(i) * sectorSpan + sectorSpan * 0.5f + seq.directionAngleOffsetDeg);
            const ImVec2 v0(center.x + std::sin(a0) * radius, center.y - std::cos(a0) * radius);
            const ImVec2 v1(center.x + std::sin(a1) * radius, center.y - std::cos(a1) * radius);

            ImU32 fillCol = IM_COL32(50, 54, 62, 180);
            if (static_cast<i32>(i) == hoveredSector) fillCol = IM_COL32(140, 148, 165, 220);
            if (i == previewSector_)                  fillCol = IM_COL32(180, 125, 48, 225);

            dl->AddTriangleFilled(center, v0, v1, fillCol);
            dl->AddTriangle(center, v0, v1, IM_COL32(115, 120, 130, 220), 1.2f);

            const f32 midA = (a0 + a1) * 0.5f;
            const ImVec2 dot(center.x + std::sin(midA) * radius, center.y - std::cos(midA) * radius);
            dl->AddCircleFilled(dot, 4.0f, (i == previewSector_) ? IM_COL32(255, 180, 60, 255) : IM_COL32(90, 175, 255, 255));
        }

        if (hovered && hoveredSector >= 0) {
            ImGui::BeginTooltip();
            ImGui::Text("Previewing Direction: (%.3f, %.3f)", hoverDir.x, hoverDir.y);
            ImGui::Text("Resulting area index: %d (%s)", hoveredSector, SectorName(n, static_cast<u32>(hoveredSector)));
            ImGui::EndTooltip();
        }
    }

    // =========================================================================
    // TAB 2: 2D ANIMGRAPH & LOCOMOTION STATE MACHINE (Live PIE Debugger)
    // =========================================================================
    void DrawAnimLogicGraphTab() {
        const f32 availW = ImGui::GetContentRegionAvail().x;
        const f32 rightW = 290.0f;
        const f32 graphW = std::max(320.0f, availW - rightW - 8.0f);

        // Fetch Live PIE state from selected entity (if any)
        const S2DAnimAnimComponent* liveZD = nullptr;
        if (auto* reg = EditorContext::GetRegistry()) {
            auto sel = EditorContext::GetSelectedEntity();
            if (reg->valid(sel)) liveZD = reg->try_get<S2DAnimAnimComponent>(sel);
        }

        if (ImGui::BeginChild("ZDGraphPane", ImVec2(graphW, 0.0f), true)) {
            if (ImGui::BeginTabBar("ZDBPSubTabs")) {
                if (ImGui::BeginTabItem("AnimGraph")) {
                    activeSubTab_ = 0;
                    DrawAnimGraphCanvas(liveZD);
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Locomotion (State Machine)")) {
                    activeSubTab_ = 1;
                    DrawStateMachineCanvas(liveZD);
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
        }
        ImGui::EndChild();

        ImGui::SameLine();

        if (ImGui::BeginChild("ZDBPDetails", ImVec2(0.0f, 0.0f), true)) {
            DrawLogicGraphDetails(liveZD);
        }
        ImGui::EndChild();
    }

    void DrawAnimGraphCanvas(const S2DAnimAnimComponent* liveZD) {
        const ImVec2 p0   = ImGui::GetCursorScreenPos();
        const ImVec2 size = ImGui::GetContentRegionAvail();
        ImDrawList* dl    = ImGui::GetWindowDrawList();

        // Dark UE-style graph grid
        dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), IM_COL32(22, 24, 28, 255));
        for (f32 x = 0; x < size.x; x += 28.0f) dl->AddLine(ImVec2(p0.x + x, p0.y), ImVec2(p0.x + x, p0.y + size.y), IM_COL32(34, 36, 42, 255));
        for (f32 y = 0; y < size.y; y += 28.0f) dl->AddLine(ImVec2(p0.x, p0.y + y), ImVec2(p0.x + size.x, p0.y + y), IM_COL32(34, 36, 42, 255));

        // Watermark "2D ANIMATION  [S2D]"
        dl->AddText(ImVec2(p0.x + size.x - 165.0f, p0.y + size.y - 28.0f), IM_COL32(120, 125, 135, 90), "2D ANIMATION  [S2D]");

        auto drawNode = [&](ImVec2 pos, ImVec2 sz, const char* title, const char* subtitle, ImU32 headerCol, bool activeGlow) {
            const ImVec2 a(p0.x + pos.x, p0.y + pos.y);
            const ImVec2 b(a.x + sz.x, a.y + sz.y);
            dl->AddRectFilled(a, b, IM_COL32(32, 34, 40, 245), 6.0f);
            dl->AddRectFilled(a, ImVec2(b.x, a.y + 24.0f), headerCol, 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(a, b, activeGlow ? IM_COL32(80, 240, 120, 255) : IM_COL32(90, 95, 108, 255), 6.0f, 0, activeGlow ? 2.6f : 1.3f);
            dl->AddText(ImVec2(a.x + 10.0f, a.y + 5.0f), IM_COL32(245, 248, 255, 255), title);
            dl->AddText(ImVec2(a.x + 10.0f, a.y + 34.0f), IM_COL32(195, 200, 210, 255), subtitle);
            return std::pair<ImVec2, ImVec2>(ImVec2(a.x, a.y + sz.y * 0.62f), ImVec2(b.x, a.y + sz.y * 0.62f));
        };

        const bool overrideOn = liveZD && liveZD->overrideActive;
        const std::string smSub = liveZD ? ("Active: " + liveZD->activeStateName) : "State Machine";
        const std::string ovSub = overrideOn ? ("Playing: " + liveZD->overrideSequenceName) : ("Slot: " + bp_.overrideSlotName);
        const std::string dirSub = bp_.useDirectionality ? "Compass FacingDir" : "Disabled";

        auto pSM  = drawNode(ImVec2(40, 120),  ImVec2(170, 74), bp_.stateMachine.name.c_str(), smSub.c_str(), IM_COL32(78, 86, 102, 255), liveZD && !overrideOn);
        auto pDir = drawNode(ImVec2(260, 120), ImVec2(170, 74), "Set Directionality", dirSub.c_str(), IM_COL32(55, 110, 145, 255), bp_.useDirectionality);
        auto pOv  = drawNode(ImVec2(480, 120), ImVec2(185, 74), "Override Slot", ovSub.c_str(), IM_COL32(95, 78, 125, 255), overrideOn);
        auto pOut = drawNode(ImVec2(715, 112), ImVec2(170, 90), "Output Animation", "Result  [ S2D ]", IM_COL32(130, 98, 58, 255), liveZD != nullptr);

        dl->AddBezierCubic(pSM.second, ImVec2(pSM.second.x + 25, pSM.second.y), ImVec2(pDir.first.x - 25, pDir.first.y), pDir.first, IM_COL32(230, 235, 245, 220), 2.5f);
        dl->AddBezierCubic(pDir.second, ImVec2(pDir.second.x + 25, pDir.second.y), ImVec2(pOv.first.x - 25, pOv.first.y), pOv.first, IM_COL32(230, 235, 245, 220), 2.5f);
        dl->AddBezierCubic(pOv.second, ImVec2(pOv.second.x + 25, pOv.second.y), ImVec2(pOut.first.x - 25, pOut.first.y), pOut.first, IM_COL32(245, 210, 95, 240), 2.8f);
    }

    void DrawStateMachineCanvas(const S2DAnimAnimComponent* liveZD) {
        auto& sm = bp_.stateMachine;

        if (ImGui::SmallButton("+ Add State")) {
            S2DAnim::StateNode st{};
            st.id           = sm.nextId++;
            st.name         = "State_" + std::to_string(st.id);
            st.sequenceName = source_.sequences.empty() ? "Idle" : source_.sequences.front().name;
            st.pos          = Vec2(160.0f + static_cast<f32>((sm.states.size() % 4) * 140), 160.0f);
            sm.states.push_back(std::move(st));
            selectedStateId_ = sm.states.back().id;
            selectedTransitionId_ = 0u;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("+ Add Conduit")) {
            S2DAnim::StateNode st{};
            st.id   = sm.nextId++;
            st.name = "Conduit_" + std::to_string(st.id);
            st.kind = S2DAnim::StateNodeKind::Conduit;
            st.pos  = Vec2(280.0f, 90.0f);
            sm.states.push_back(std::move(st));
            selectedStateId_ = st.id;
            selectedTransitionId_ = 0u;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("+ Add Jump Node")) {
            S2DAnim::StateNode st{};
            st.id           = sm.nextId++;
            st.name         = "Death";
            st.sequenceName = "Death";
            st.kind         = S2DAnim::StateNodeKind::JumpTarget;
            st.loop         = false;
            st.pos          = Vec2(460.0f, 260.0f);
            sm.states.push_back(std::move(st));
            selectedStateId_ = st.id;
            selectedTransitionId_ = 0u;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(linkFromStateId_ ? "Cancel Link" : "+ Link Transition")) {
            linkFromStateId_ = (linkFromStateId_ == 0u) ? selectedStateId_ : 0u;
        }
        if (linkFromStateId_ != 0u) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "Haz click en el estado destino...");
        }
        ImGui::Separator();

        const ImVec2 p0   = ImGui::GetCursorScreenPos();
        const ImVec2 size = ImGui::GetContentRegionAvail();
        ImDrawList* dl    = ImGui::GetWindowDrawList();

        dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), IM_COL32(20, 22, 26, 255));
        for (f32 x = 0; x < size.x; x += 28.0f) dl->AddLine(ImVec2(p0.x + x, p0.y), ImVec2(p0.x + x, p0.y + size.y), IM_COL32(32, 34, 40, 255));
        for (f32 y = 0; y < size.y; y += 28.0f) dl->AddLine(ImVec2(p0.x, p0.y + y), ImVec2(p0.x + size.x, p0.y + y), IM_COL32(32, 34, 40, 255));

        const ImVec2 nodeSz(138.0f, 54.0f);

        // Draw "Out" Entry node -> entryStateId
        const ImVec2 outPos(p0.x + 24.0f, p0.y + 185.0f);
        dl->AddRectFilled(outPos, ImVec2(outPos.x + 62.0f, outPos.y + 34.0f), IM_COL32(46, 50, 58, 255), 5.0f);
        dl->AddRect(outPos, ImVec2(outPos.x + 62.0f, outPos.y + 34.0f), IM_COL32(130, 140, 155, 255), 5.0f);
        dl->AddText(ImVec2(outPos.x + 14.0f, outPos.y + 9.0f), IM_COL32(235, 240, 245, 255), "Out >");
        if (const auto* entry = sm.FindState(sm.entryStateId)) {
            const ImVec2 dst(p0.x + entry->pos.x, p0.y + entry->pos.y + nodeSz.y * 0.5f);
            dl->AddLine(ImVec2(outPos.x + 62.0f, outPos.y + 17.0f), dst, IM_COL32(220, 225, 235, 220), 2.2f);
        }

        // Draw Transitions & clickable rule badges
        for (const auto& tr : sm.transitions) {
            const auto* a = sm.FindState(tr.fromStateId);
            const auto* b = sm.FindState(tr.toStateId);
            if (!a || !b) continue;
            const ImVec2 ca(p0.x + a->pos.x + nodeSz.x * 0.5f, p0.y + a->pos.y + nodeSz.y * 0.5f);
            const ImVec2 cb(p0.x + b->pos.x + nodeSz.x * 0.5f, p0.y + b->pos.y + nodeSz.y * 0.5f);
            const Vec2 dir(cb.x - ca.x, cb.y - ca.y);
            const f32 len = std::max(1.0f, std::sqrt(dir.x * dir.x + dir.y * dir.y));
            const Vec2 perp(-dir.y / len * 10.0f, dir.x / len * 10.0f);

            const ImVec2 pa(ca.x + perp.x, ca.y + perp.y);
            const ImVec2 pb(cb.x + perp.x, cb.y + perp.y);
            const bool isSel = (selectedTransitionId_ == tr.id);
            const ImU32 lineCol = isSel ? IM_COL32(255, 205, 65, 255) : IM_COL32(180, 190, 210, 210);
            dl->AddLine(pa, pb, lineCol, isSel ? 2.8f : 1.8f);

            const ImVec2 mid((pa.x + pb.x) * 0.5f, (pa.y + pb.y) * 0.5f);
            dl->AddCircleFilled(mid, 10.0f, isSel ? IM_COL32(240, 175, 45, 255) : IM_COL32(52, 58, 70, 240));
            dl->AddCircle(mid, 10.0f, lineCol, 16, 1.5f);
            dl->AddText(ImVec2(mid.x - 4.0f, mid.y - 7.0f), IM_COL32(255, 255, 255, 255), "R");

            ImGui::SetCursorScreenPos(ImVec2(mid.x - 11.0f, mid.y - 11.0f));
            ImGui::PushID(static_cast<int>(5000 + tr.id));
            if (ImGui::InvisibleButton("##RuleBtn", ImVec2(22.0f, 22.0f))) {
                selectedTransitionId_ = tr.id;
                selectedStateId_      = 0u;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s -> %s (%s %.2f)", a->name.c_str(), b->name.c_str(), CondKindLabel(tr.condKind), tr.threshold);
            }
            ImGui::PopID();
        }

        // Draw State Nodes (Draggable + Live PIE Green Highlight)
        for (auto& st : sm.states) {
            const ImVec2 np(p0.x + st.pos.x, p0.y + st.pos.y);
            const bool isSel    = (selectedStateId_ == st.id);
            const bool isLive   = (liveZD && liveZD->enabled && liveZD->currentStateId == st.id && !liveZD->overrideActive);

            ImU32 hdrCol = IM_COL32(66, 74, 92, 255);
            if (st.kind == S2DAnim::StateNodeKind::Conduit)    hdrCol = IM_COL32(145, 102, 42, 255);
            if (st.kind == S2DAnim::StateNodeKind::JumpTarget) hdrCol = IM_COL32(38, 118, 118, 255);
            if (isLive)                                        hdrCol = IM_COL32(42, 165, 82, 255);

            dl->AddRectFilled(np, ImVec2(np.x + nodeSz.x, np.y + nodeSz.y), IM_COL32(30, 32, 38, 245), 6.0f);
            dl->AddRectFilled(np, ImVec2(np.x + nodeSz.x, np.y + 22.0f), hdrCol, 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(np, ImVec2(np.x + nodeSz.x, np.y + nodeSz.y),
                        isLive ? IM_COL32(85, 255, 130, 255) : (isSel ? IM_COL32(255, 200, 70, 255) : IM_COL32(95, 100, 112, 255)),
                        6.0f, 0, (isLive || isSel) ? 2.5f : 1.3f);

            dl->AddText(ImVec2(np.x + 8.0f, np.y + 4.0f), IM_COL32(248, 250, 255, 255), st.name.c_str());
            const char* sub = (st.kind == S2DAnim::StateNodeKind::Conduit) ? "[Conduit]"
                            : (st.kind == S2DAnim::StateNodeKind::JumpTarget) ? "[Jump]" : st.sequenceName.c_str();
            dl->AddText(ImVec2(np.x + 8.0f, np.y + 29.0f), IM_COL32(185, 195, 210, 255), sub);

            ImGui::SetCursorScreenPos(np);
            ImGui::PushID(static_cast<int>(7000 + st.id));
            ImGui::InvisibleButton("##StateNode", nodeSz);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                if (linkFromStateId_ != 0u && linkFromStateId_ != st.id) {
                    S2DAnim::TransitionRule r{};
                    r.id          = sm.nextId++;
                    r.fromStateId = linkFromStateId_;
                    r.toStateId   = st.id;
                    sm.transitions.push_back(std::move(r));
                    selectedTransitionId_ = sm.transitions.back().id;
                    selectedStateId_      = 0u;
                    linkFromStateId_      = 0u;
                } else {
                    selectedStateId_      = st.id;
                    selectedTransitionId_ = 0u;
                }
            }
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                const ImVec2 d = ImGui::GetIO().MouseDelta;
                st.pos.x = std::clamp(st.pos.x + d.x, 10.0f, std::max(40.0f, size.x - nodeSz.x - 10.0f));
                st.pos.y = std::clamp(st.pos.y + d.y, 10.0f, std::max(40.0f, size.y - nodeSz.y - 10.0f));
            }
            ImGui::PopID();
        }
    }

    void DrawLogicGraphDetails(const S2DAnimAnimComponent* liveZD) {
        ImGui::TextColored(ImVec4(0.65f, 0.85f, 1.0f, 1.0f), "S2D Inspector");
        ImGui::Separator();

        if (liveZD) {
            ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.55f, 1.0f), "Live Play State: %s", liveZD->activeStateName.c_str());
            ImGui::Text("Seq: %s | Sector: %u | F: %u", liveZD->activeSequenceName.c_str(), liveZD->activeSector, liveZD->currentFrame);
            if (liveZD->overrideActive) ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "Override: %s", liveZD->overrideSequenceName.c_str());
            if (liveZD->hitboxWindowActive) ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "[NotifyState: HITBOX ACTIVE]");
            ImGui::Separator();
        }

        if (activeSubTab_ == 0 || (selectedStateId_ == 0u && selectedTransitionId_ == 0u)) {
            ImGui::TextDisabled("Controller Defaults");
            ImGui::Checkbox("Ignore Time Dilation", &bp_.ignoreTimeDilation);
            ImGui::Checkbox("Allow Transitional States", &bp_.allowTransitionalStates);
            ImGui::Checkbox("Use Directionality", &bp_.useDirectionality);
            ImGui::DragFloat("Playback Rate", &bp_.playbackRate, 0.05f, 0.1f, 4.0f);
            char slotBuf[64]{};
            std::strncpy(slotBuf, bp_.overrideSlotName.c_str(), sizeof(slotBuf) - 1);
            if (ImGui::InputText("Override Slot", slotBuf, sizeof(slotBuf))) bp_.overrideSlotName = slotBuf;
            return;
        }

        auto& sm = bp_.stateMachine;
        if (selectedStateId_ != 0u) {
            for (size_t i = 0; i < sm.states.size(); ++i) {
                auto& st = sm.states[i];
                if (st.id != selectedStateId_) continue;
                ImGui::TextDisabled("State Node");
                char nbuf[64]{};
                std::strncpy(nbuf, st.name.c_str(), sizeof(nbuf) - 1);
                if (ImGui::InputText("Name", nbuf, sizeof(nbuf))) st.name = nbuf;

                int kind = static_cast<int>(st.kind);
                if (ImGui::Combo("Kind", &kind, "State\0Conduit\0JumpTarget\0")) {
                    st.kind = static_cast<S2DAnim::StateNodeKind>(kind);
                }

                if (st.kind != S2DAnim::StateNodeKind::Conduit) {
                    if (ImGui::BeginCombo("Sequence", st.sequenceName.c_str())) {
                        for (const auto& s : source_.sequences) {
                            if (ImGui::Selectable(s.name.c_str(), s.name == st.sequenceName)) st.sequenceName = s.name;
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::DragFloat("Play Rate", &st.playRate, 0.05f, 0.1f, 4.0f);
                    ImGui::Checkbox("Loop", &st.loop);
                }
                if (ImGui::Button("Set as Entry State")) sm.entryStateId = st.id;
                ImGui::SameLine();
                if (sm.states.size() > 1 && ImGui::Button("Delete State")) {
                    const u32 delId = st.id;
                    sm.states.erase(sm.states.begin() + static_cast<ptrdiff_t>(i));
                    sm.transitions.erase(std::remove_if(sm.transitions.begin(), sm.transitions.end(),
                        [delId](const S2DAnim::TransitionRule& r) { return r.fromStateId == delId || r.toStateId == delId; }),
                        sm.transitions.end());
                    selectedStateId_ = 0u;
                }
                return;
            }
        }

        if (selectedTransitionId_ != 0u) {
            for (size_t i = 0; i < sm.transitions.size(); ++i) {
                auto& tr = sm.transitions[i];
                if (tr.id != selectedTransitionId_) continue;
                ImGui::TextDisabled("Transition Rule");
                int ck = static_cast<int>(tr.condKind);
                if (ImGui::Combo("Condition", &ck,
                    "Speed >\0Speed <=\0VelY >\0VelY <\0IsGrounded\0!IsGrounded\0AnimFinished\0ActionPressed\0Always\0")) {
                    tr.condKind = static_cast<S2DAnim::TransitionCondKind>(ck);
                }
                ImGui::DragFloat("Threshold", &tr.threshold, 0.05f, -50.0f, 50.0f);
                char pbuf[64]{};
                std::strncpy(pbuf, tr.param.c_str(), sizeof(pbuf) - 1);
                if (ImGui::InputText("Action / Param", pbuf, sizeof(pbuf))) tr.param = pbuf;

                const char* curTrans = tr.transitionalSequence.empty() ? "<None>" : tr.transitionalSequence.c_str();
                if (ImGui::BeginCombo("Transitional State", curTrans)) {
                    if (ImGui::Selectable("<None>", tr.transitionalSequence.empty())) tr.transitionalSequence.clear();
                    for (const auto& s : source_.sequences) {
                        if (ImGui::Selectable(s.name.c_str(), s.name == tr.transitionalSequence)) {
                            tr.transitionalSequence = s.name;
                        }
                    }
                    ImGui::EndCombo();
                }

                if (ImGui::Button("Delete Transition")) {
                    sm.transitions.erase(sm.transitions.begin() + static_cast<ptrdiff_t>(i));
                    selectedTransitionId_ = 0u;
                }
                return;
            }
        }
    }

    S2DAnim::AnimSourceAsset    source_{};
    S2DAnim::AnimLogicGraphAsset bp_{};
    std::string                 sourcePath_;
    std::string                 bpPath_;

    size_t selectedSeqIdx_       = 0;
    u32    previewSector_        = 0u;
    u32    previewFrame_         = 0u;
    f32    previewTimer_         = 0.0f;
    bool   previewPlaying_       = true;

    int    requestedTab_         = -1;
    int    activeSubTab_         = 0;
    u32    selectedStateId_      = 1u;
    u32    selectedTransitionId_ = 0u;
    u32    linkFromStateId_      = 0u;
};

} // namespace StrataEngine
