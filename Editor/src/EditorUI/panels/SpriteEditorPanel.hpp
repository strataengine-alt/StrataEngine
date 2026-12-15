#pragma once

#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Core/SpriteAsset.hpp"
#include "Core/Types.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "RHI/TextureLoader.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace StrataEngine {

class SpriteEditorPanel {
public:
    SpriteEditorPanel() {
        ResetDefaultAsset();
    }

    void Render() noexcept {
        ProcessPendingRequests();

        if (!ImGui::Begin("2D Sprite Studio")) {
            ImGui::End();
            return;
        }

        DrawToolbar();
        ImGui::Separator();

        const f32 leftW  = 255.0f;
        const f32 rightW = 240.0f;
        const f32 availW = ImGui::GetContentRegionAvail().x;
        const f32 midW   = std::max(220.0f, availW - leftW - rightW - 16.0f);

        // Left: Sheet / Slicer & Clips
        if (ImGui::BeginChild("SpriteLeftCol", ImVec2(leftW, 0.0f), true)) {
            DrawSheetAndClipControls();
        }
        ImGui::EndChild();

        ImGui::SameLine();

        // Center: Interactive Sprite Sheet Grid Preview
        if (ImGui::BeginChild("SpriteSheetCanvas", ImVec2(midW, 0.0f), true)) {
            DrawSheetCanvas();
        }
        ImGui::EndChild();

        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                std::string dropped(static_cast<const char*>(payload->Data));
                HandleDroppedAsset(dropped);
            }
            ImGui::EndDragDropTarget();
        }

        ImGui::SameLine();

        // Right: Live Animated Flipbook Preview
        if (ImGui::BeginChild("SpriteAnimPreview", ImVec2(0.0f, 0.0f), true)) {
            DrawLivePreview();
        }
        ImGui::EndChild();

        ImGui::End();
    }

private:
    void ResetDefaultAsset() {
        asset_ = Sprites::FlipbookAsset{};
        asset_.name     = "HeroSprite";
        asset_.gridCols = 4u;
        asset_.gridRows = 1u;
        Sprites::FlipbookClip idle{};
        idle.name   = "Idle";
        idle.fps    = 8.0f;
        idle.loop   = true;
        idle.frames = Sprites::SliceGridFrames(asset_.gridCols, asset_.gridRows, 0u, 4u, idle.fps);
        asset_.clips.push_back(std::move(idle));
        selectedClipIdx_ = 0;
        currentFilePath_.clear();
        previewFrame_ = 0;
        previewTimer_ = 0.0f;
    }

    void ProcessPendingRequests() {
        auto& req = Sprites::SpriteEditorRequest::Get();
        if (!req.pendingFlipbookPath.empty()) {
            const std::string p = req.pendingFlipbookPath;
            req.pendingFlipbookPath.clear();
            LoadFlipbook(p);
        } else if (!req.pendingTexturePath.empty()) {
            asset_.texturePath = req.pendingTexturePath;
            req.pendingTexturePath.clear();
        }
    }

    void HandleDroppedAsset(const std::string& path) {
        std::string low = path;
        std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (low.size() >= 11 && low.substr(low.size() - 11) == ".sflip.json") {
            LoadFlipbook(path);
            return;
        }
        const std::string ext = std::filesystem::path(low).extension().string();
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp") {
            if (selectedClipIdx_ < asset_.clips.size()) {
                asset_.clips[selectedClipIdx_].texturePath = path;
                if (asset_.texturePath.empty()) asset_.texturePath = path;
            } else {
                asset_.texturePath = path;
            }
            ConsolePanel::LogInfo("Sprite Sheet cargado: " + std::filesystem::path(path).filename().string());
        }
    }

    // Effective sheet / grid for the selected clip (falls back to the asset default)
    const Sprites::FlipbookClip* CurClip() const noexcept {
        return (selectedClipIdx_ < asset_.clips.size()) ? &asset_.clips[selectedClipIdx_] : nullptr;
    }
    const std::string& CurTex() const noexcept  { return asset_.TextureForClip(CurClip()); }
    u32 CurCols() const noexcept                { return asset_.ColsForClip(CurClip()); }
    u32 CurRows() const noexcept                { return asset_.RowsForClip(CurClip()); }

    void LoadFlipbook(const std::string& path) {
        Sprites::FlipbookAsset loaded{};
        if (Sprites::LoadFlipbookFromFile(path, loaded)) {
            asset_           = std::move(loaded);
            currentFilePath_ = path;
            selectedClipIdx_ = 0;
            previewFrame_    = 0;
            previewTimer_    = 0.0f;
            ConsolePanel::LogInfo("Flipbook cargado: " + std::filesystem::path(path).filename().string());
        } else {
            ConsolePanel::LogWarning("No se pudo cargar Flipbook: " + path);
        }
    }

    static std::string OpenTextureDialog() {
        char buf[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize     = sizeof(OPENFILENAMEA);
        ofn.lpstrFilter     = "Sprite Sheets (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile       = buf;
        ofn.nMaxFile        = MAX_PATH;
        const std::string initDir = (Core::PathResolver::GetContentDir() / "Textures").make_preferred().string();
        ofn.lpstrInitialDir = initDir.c_str();
        ofn.lpstrTitle      = "Seleccionar Sprite Sheet";
        ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        return GetOpenFileNameA(&ofn) ? std::string(buf) : std::string{};
    }

    static std::string OpenFlipbookDialog() {
        char buf[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize     = sizeof(OPENFILENAMEA);
        ofn.lpstrFilter     = "Strata Flipbook (*.sflip.json)\0*.sflip.json\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile       = buf;
        ofn.nMaxFile        = MAX_PATH;
        const std::string initDir = (Core::PathResolver::GetContentDir() / "Sprites").make_preferred().string();
        ofn.lpstrInitialDir = initDir.c_str();
        ofn.lpstrTitle      = "Cargar Flipbook (.sflip.json)";
        ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        return GetOpenFileNameA(&ofn) ? std::string(buf) : std::string{};
    }

    static std::string SaveFlipbookDialog(const std::string& defName) {
        char buf[MAX_PATH] = {};
        std::strncpy(buf, defName.c_str(), MAX_PATH - 1);
        OPENFILENAMEA ofn{};
        ofn.lStructSize     = sizeof(OPENFILENAMEA);
        ofn.lpstrFilter     = "Strata Flipbook (*.sflip.json)\0*.sflip.json\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile       = buf;
        ofn.nMaxFile        = MAX_PATH;
        const std::string initDir = (Core::PathResolver::GetContentDir() / "Sprites").make_preferred().string();
        std::error_code ec;
        std::filesystem::create_directories(initDir, ec);
        ofn.lpstrInitialDir = initDir.c_str();
        ofn.lpstrTitle      = "Guardar Flipbook (.sflip.json)";
        ofn.lpstrDefExt     = "json";
        ofn.Flags           = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetSaveFileNameA(&ofn)) {
            std::string res(buf);
            if (res.size() < 11 || res.substr(res.size() - 11) != ".sflip.json") res += ".sflip.json";
            return res;
        }
        return {};
    }

    void SpawnInScene() {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;
        EditorContext::PushUndoSnapshot();
        auto e = reg->create();
        auto& tag = reg->emplace<TagComponent>(e);
        tag.name = asset_.name.empty() ? "Sprite2D" : asset_.name;
        tag.tag  = "Sprite2D";
        auto& tr = reg->emplace<TransformComponent>(e);
        tr.position = Vec3(0.0f, 0.0f, 0.0f);

        auto& sp = reg->emplace<Sprite2DComponent>(e);
        sp.texturePath  = CurTex();
        sp.flipbookPath = currentFilePath_;
        sp.gridCols     = CurCols();
        sp.gridRows     = CurRows();
        sp.pivot        = asset_.pivot;
        sp.size         = asset_.worldSize;
        if (selectedClipIdx_ < asset_.clips.size()) {
            sp.activeClip = asset_.clips[selectedClipIdx_].name;
            sp.fps        = asset_.clips[selectedClipIdx_].fps;
            sp.loop       = asset_.clips[selectedClipIdx_].loop;
        }
        EditorContext::SetSelectedEntity(e);
        ConsolePanel::LogInfo("Sprite 2D spawneado en la escena: " + tag.name);
    }

    void ApplyToSelected() {
        auto* reg = EditorContext::GetRegistry();
        const auto& sel = EditorContext::GetSelectedEntities();
        if (!reg || sel.empty()) {
            ConsolePanel::LogWarning("Selecciona al menos una entidad para aplicar el Sprite/Flipbook.");
            return;
        }
        for (auto e : sel) {
            if (!reg->valid(e)) continue;
            auto& sp = reg->get_or_emplace<Sprite2DComponent>(e);
            sp.texturePath  = CurTex();
            sp.flipbookPath = currentFilePath_;
            sp.gridCols     = CurCols();
            sp.gridRows     = CurRows();
            sp.pivot        = asset_.pivot;
            sp.size         = asset_.worldSize;
            if (selectedClipIdx_ < asset_.clips.size()) {
                sp.activeClip = asset_.clips[selectedClipIdx_].name;
                sp.fps        = asset_.clips[selectedClipIdx_].fps;
                sp.loop       = asset_.clips[selectedClipIdx_].loop;
            }
            sp.currentFrame = 0u;
            sp.animTimer    = 0.0f;
        }
        ConsolePanel::LogInfo("Flipbook aplicado a " + std::to_string(sel.size()) + " entidad(es).");
    }

    void DrawToolbar() {
        if (ImGui::Button("New")) ResetDefaultAsset();
        ImGui::SameLine();
        if (ImGui::Button("Load .sflip")) {
            std::string p = OpenFlipbookDialog();
            if (!p.empty()) LoadFlipbook(p);
        }
        ImGui::SameLine();
        if (ImGui::Button("Save .sflip")) {
            std::string p = currentFilePath_;
            if (p.empty()) p = SaveFlipbookDialog((asset_.name.empty() ? "Flipbook" : asset_.name) + ".sflip.json");
            if (!p.empty() && Sprites::SaveFlipbookToFile(asset_, p)) {
                currentFilePath_ = p;
                Sprites::FlipbookCache::Get().Invalidate(p);
                ConsolePanel::LogInfo("Flipbook guardado: " + std::filesystem::path(p).filename().string());
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Spawn Sprite 2D")) SpawnInScene();
        ImGui::SameLine();
        if (ImGui::Button("Apply to Selected")) ApplyToSelected();
        if (!currentFilePath_.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("[%s]", std::filesystem::path(currentFilePath_).filename().string().c_str());
        }
    }

    void DrawSheetAndClipControls() {
        ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.72f, 1.0f), "Sprite Sheet & Slicer");

        char nameBuf[128] = {};
        std::strncpy(nameBuf, asset_.name.c_str(), sizeof(nameBuf) - 1);
        if (ImGui::InputText("Asset Name", nameBuf, sizeof(nameBuf))) asset_.name = nameBuf;

        const std::string texLbl = asset_.texturePath.empty()
            ? "<Arrastra o selecciona PNG>"
            : std::filesystem::path(asset_.texturePath).filename().string();
        ImGui::TextWrapped("Default Sheet: %s", texLbl.c_str());
        if (ImGui::Button("Browse Default Texture...")) {
            std::string t = OpenTextureDialog();
            if (!t.empty()) asset_.texturePath = t;
        }

        int cols = static_cast<int>(asset_.gridCols);
        int rows = static_cast<int>(asset_.gridRows);
        if (StrataUI::SliderInt("Default Cols", &cols, 1, 64)) asset_.gridCols = static_cast<u32>(std::max(1, cols));
        if (StrataUI::SliderInt("Default Rows", &rows, 1, 64)) asset_.gridRows = static_cast<u32>(std::max(1, rows));
        StrataUI::DragFloat("Pixels Per Unit (PPU)", &asset_.pixelsPerUnit, 0.5f, 1.0f, 256.0f, "%.1f px/m");
        ImGui::DragFloat2("World Size (m)", &asset_.worldSize.x, 0.05f, 0.1f, 20.0f, "%.2f");
        StrataUI::SliderFloat2("Pivot (X,Y)", &asset_.pivot.x, 0.0f, 1.0f, "%.2f");

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.35f, 1.0f), "Animation Clips");

        if (ImGui::Button("+ Add Clip")) {
            Sprites::FlipbookClip c{};
            c.name   = "Clip_" + std::to_string(asset_.clips.size() + 1);
            c.fps    = 10.0f;
            c.loop   = true;
            c.frames = Sprites::SliceGridFrames(asset_.gridCols, asset_.gridRows, 0u, asset_.gridCols, c.fps);
            asset_.clips.push_back(std::move(c));
            selectedClipIdx_ = asset_.clips.size() - 1;
            previewFrame_    = 0;
        }

        for (size_t i = 0; i < asset_.clips.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            const bool sel = (i == selectedClipIdx_);
            if (ImGui::Selectable(asset_.clips[i].name.c_str(), sel)) {
                selectedClipIdx_ = i;
                previewFrame_    = 0;
                previewTimer_    = 0.0f;
            }
            ImGui::PopID();
        }

        if (selectedClipIdx_ < asset_.clips.size()) {
            auto& clip = asset_.clips[selectedClipIdx_];
            ImGui::Separator();
            char cBuf[64] = {};
            std::strncpy(cBuf, clip.name.c_str(), sizeof(cBuf) - 1);
            if (ImGui::InputText("Clip Name", cBuf, sizeof(cBuf))) clip.name = cBuf;
            if (StrataUI::SliderFloat("FPS", &clip.fps, 1.0f, 60.0f, "%.1f")) {
                for (auto& f : clip.frames) f.duration = 1.0f / std::max(clip.fps, 0.1f);
            }
            ImGui::Checkbox("Loop", &clip.loop);

            // Per-clip Sprite Sheet: every state (Idle / Walk / Attack...) can use its own image + grid
            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.72f, 1.0f), "Clip Sprite Sheet");
            const std::string clipTexLbl = clip.texturePath.empty()
                ? ("<Default> " + std::filesystem::path(asset_.texturePath).filename().string())
                : std::filesystem::path(clip.texturePath).filename().string();
            ImGui::TextWrapped("%s", clipTexLbl.c_str());
            if (ImGui::Button("Browse Clip Texture...")) {
                std::string t = OpenTextureDialog();
                if (!t.empty()) { clip.texturePath = t; previewFrame_ = 0; }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Use Default")) { clip.texturePath.clear(); clip.gridCols = 0u; clip.gridRows = 0u; }
            int ccols = static_cast<int>(asset_.ColsForClip(&clip));
            int crows = static_cast<int>(asset_.RowsForClip(&clip));
            if (StrataUI::SliderInt("Clip Cols", &ccols, 1, 64)) clip.gridCols = static_cast<u32>(std::max(1, ccols));
            if (StrataUI::SliderInt("Clip Rows", &crows, 1, 64)) clip.gridRows = static_cast<u32>(std::max(1, crows));

            ImGui::Checkbox("Keep Character Scale (Auto)", &clip.autoPixelScale);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Calcula automaticamente el tamano en mundo desde los pixeles reales del frame y Pixels Per Unit.");
            }
            if (!clip.autoPixelScale) {
                Vec2 ws = (clip.worldSize.x > 0.01f && clip.worldSize.y > 0.01f) ? clip.worldSize : asset_.worldSize;
                if (ImGui::DragFloat2("Clip World Size (m)", &ws.x, 0.05f, 0.05f, 20.0f, "%.2f")) {
                    clip.worldSize = ws;
                }
            }
            if (ImGui::SmallButton("Recalcular desde pixeles")) {
                u32 tw = 0u, th = 0u;
                (void)RHI::TextureLoader::Get().GetOrLoadSrv(CurTex(), false);
                if (RHI::TextureLoader::Get().GetTextureSize(CurTex(), tw, th)) {
                    const f32 ppu = std::max(1.0f, asset_.pixelsPerUnit);
                    clip.worldSize = Vec2(
                        std::max(0.05f, (static_cast<f32>(tw) / static_cast<f32>(CurCols())) / ppu),
                        std::max(0.05f, (static_cast<f32>(th) / static_cast<f32>(CurRows())) / ppu));
                    ConsolePanel::LogInfo("Clip World Size recalculado: " + std::to_string(clip.worldSize.x) + " x " + std::to_string(clip.worldSize.y) + " m");
                }
            }

            ImGui::Separator();
            ImGui::TextDisabled("Auto-Slice Clip from Grid:");
            const int maxCell = std::max(1, static_cast<int>(CurCols() * CurRows()));
            StrataUI::SliderInt("Start Cell", &sliceStartCell_, 0, maxCell - 1);
            StrataUI::SliderInt("Frame Count", &sliceFrameCount_, 1, maxCell);
            if (ImGui::Button("Slice Clip Frames", ImVec2(-1.0f, 0.0f))) {
                clip.frames = Sprites::SliceGridFrames(
                    CurCols(), CurRows(),
                    static_cast<u32>(std::max(0, sliceStartCell_)),
                    static_cast<u32>(std::max(1, sliceFrameCount_)),
                    clip.fps);
                previewFrame_ = 0;
                previewTimer_ = 0.0f;
            }
            if (asset_.clips.size() > 1 && ImGui::SmallButton("Delete Clip")) {
                asset_.clips.erase(asset_.clips.begin() + static_cast<ptrdiff_t>(selectedClipIdx_));
                if (selectedClipIdx_ >= asset_.clips.size()) selectedClipIdx_ = asset_.clips.size() - 1;
            }
        }
    }

    void DrawSheetCanvas() {
        ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "Sprite Sheet Grid Overlay (%ux%u)", CurCols(), CurRows());
        ImGui::Separator();

        if (CurTex().empty()) {
            ImGui::TextDisabled("Arrastra una textura (.png/.jpg) desde el Asset Browser o pulsa 'Browse Texture...'.");
            return;
        }

        const auto srv = RHI::TextureLoader::Get().GetOrLoadSrv(CurTex(), false);
        if (!srv.Valid()) {
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.40f, 1.0f), "No se pudo cargar la textura en GPU.");
            return;
        }

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const f32 side = std::max(64.0f, std::min(avail.x, avail.y) - 8.0f);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 p1(p0.x + side, p0.y + side);

        ImGui::Image(static_cast<ImTextureID>(srv.gpuPtr), ImVec2(side, side));

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const u32 cols = std::max(1u, CurCols());
        const u32 rows = std::max(1u, CurRows());
        const f32 cw   = side / static_cast<f32>(cols);
        const f32 ch   = side / static_cast<f32>(rows);

        for (u32 c = 0; c <= cols; ++c) {
            f32 x = p0.x + static_cast<f32>(c) * cw;
            dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), IM_COL32(80, 220, 255, 130), 1.0f);
        }
        for (u32 r = 0; r <= rows; ++r) {
            f32 y = p0.y + static_cast<f32>(r) * ch;
            dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), IM_COL32(80, 220, 255, 130), 1.0f);
        }

        // Highlight active clip frames and current playing frame
        if (selectedClipIdx_ < asset_.clips.size()) {
            const auto& clip = asset_.clips[selectedClipIdx_];
            for (size_t i = 0; i < clip.frames.size(); ++i) {
                const auto& fr = clip.frames[i];
                ImVec2 fMin(p0.x + fr.uvMin.x * side, p0.y + fr.uvMin.y * side);
                ImVec2 fMax(p0.x + fr.uvMax.x * side, p0.y + fr.uvMax.y * side);
                const bool isCur = (i == previewFrame_);
                dl->AddRect(fMin, fMax, isCur ? IM_COL32(255, 220, 65, 255) : IM_COL32(85, 245, 150, 175), 0.0f, 0, isCur ? 2.5f : 1.2f);
            }
        }
    }

    void DrawLivePreview() {
        ImGui::TextColored(ImVec4(0.98f, 0.72f, 0.40f, 1.0f), "Live Flipbook Preview");
        ImGui::Separator();

        if (ImGui::SmallButton(previewPlaying_ ? "Pause" : "Play")) previewPlaying_ = !previewPlaying_;
        ImGui::SameLine();
        ImGui::Checkbox("Flip X", &previewFlipX_);

        if (selectedClipIdx_ >= asset_.clips.size() || asset_.clips[selectedClipIdx_].frames.empty()) {
            ImGui::TextDisabled("Sin frames en el clip.");
            return;
        }

        const auto& clip = asset_.clips[selectedClipIdx_];
        const u32 count  = static_cast<u32>(clip.frames.size());
        if (previewFrame_ >= count) previewFrame_ = 0u;

        if (previewPlaying_ && count > 1u) {
            const f32 dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);
            const f32 dur = (clip.frames[previewFrame_].duration > 1e-4f)
                ? clip.frames[previewFrame_].duration
                : (1.0f / std::max(clip.fps, 0.1f));
            previewTimer_ += dt;
            if (previewTimer_ >= dur) {
                previewTimer_ -= dur;
                previewFrame_ = (previewFrame_ + 1u < count) ? (previewFrame_ + 1u) : (clip.loop ? 0u : count - 1u);
            }
        }

        int fIdx = static_cast<int>(previewFrame_);
        if (StrataUI::SliderInt("Frame", &fIdx, 0, static_cast<int>(count) - 1)) {
            previewFrame_ = static_cast<u32>(fIdx);
        }

        if (!CurTex().empty()) {
            const auto srv = RHI::TextureLoader::Get().GetOrLoadSrv(CurTex(), false);
            if (srv.Valid()) {
                const auto& fr = clip.frames[previewFrame_];
                const ImVec2 uv0(previewFlipX_ ? fr.uvMax.x : fr.uvMin.x, fr.uvMin.y);
                const ImVec2 uv1(previewFlipX_ ? fr.uvMin.x : fr.uvMax.x, fr.uvMax.y);
                const f32 sz = std::min(ImGui::GetContentRegionAvail().x - 8.0f, 210.0f);
                ImGui::Image(static_cast<ImTextureID>(srv.gpuPtr), ImVec2(sz, sz), uv0, uv1);
            }
        }
        ImGui::TextDisabled("Clip: %s (%u frames @ %.1f FPS)", clip.name.c_str(), count, clip.fps);
    }

    Sprites::FlipbookAsset asset_;
    std::string            currentFilePath_;
    size_t                 selectedClipIdx_ = 0;
    int                    sliceStartCell_  = 0;
    int                    sliceFrameCount_ = 4;
    bool                   previewPlaying_  = true;
    bool                   previewFlipX_    = false;
    u32                    previewFrame_    = 0;
    f32                    previewTimer_    = 0.0f;
};

} // namespace StrataEngine
