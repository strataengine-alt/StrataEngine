#include "EditorUI/panels/TimelinePanel.hpp"
#include "Animation/StrataAnimClip.hpp"
#include "Animation/StrataAutoRigger.hpp"
#include "Assets/AnimationExporter.hpp"
#include "Assets/StrataRetargeter.hpp"
#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Editor/EditorContext.hpp"
#include "Gameplay/AnimationRuntimeSystem.hpp"
#include "Editor/EditorHistory.hpp"
#include "EditorUI/core/EditableWidgets.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <commdlg.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <imgui.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine {

namespace {

struct TimelineStudioState {
    Animation::StrataAnimClip              clip{};
    std::vector<Animation::StrataAnimClip> undoStack;
    std::vector<Animation::StrataAnimClip> redoStack;

    f32  currentTime     = 0.0f;
    bool playing         = false;
    bool autoKey         = false;
    bool exportWithMesh  = true;
    int  activeTab       = 0; // 0 = Dope Sheet, 1 = Graph Editor
    int  selectedTrack   = 0;

    // Graph Editor state (Timing & Spacing F-Curves)
    std::array<bool, 9> channelVisible = { false, false, false, true, true, true, false, false, false }; // Default: Rot X/Y/Z
    f32  viewMinTime     = -0.05f;
    f32  viewMaxTime     = 2.15f;
    f32  viewMinVal      = -2.2f;
    f32  viewMaxVal      =  2.2f;

    int  selChannel      = 3; // Active channel in Graph Editor
    int  selKeyIdx       = -1;
    int  dragMode        = 0; // 0=none, 1=moveKey, 2=inTangent, 3=outTangent, 4=panGraph, 5=dopeKey
    int  dopeDragTrack   = -1;
    f32  dopeDragOrigT   = 0.0f;

    char clipNameBuf[96] = "Character_Anim01";
    std::string statusMsg;

    // Retarget Pose Calibration (live additive rotation offsets in degrees per bone)
    std::unordered_map<std::string, Vec3> retargetOffsetsDeg;
    bool mirrorLR = true;
    int  calibBoneIdx = 0;

    static TimelineStudioState& Get() noexcept {
        static TimelineStudioState s;
        return s;
    }

    void PushUndo() {
        undoStack.push_back(clip);
        if (undoStack.size() > 48) undoStack.erase(undoStack.begin());
        redoStack.clear();
    }

    void Undo() {
        if (undoStack.empty()) return;
        redoStack.push_back(clip);
        clip = std::move(undoStack.back());
        undoStack.pop_back();
        selKeyIdx = -1;
    }

    void Redo() {
        if (redoStack.empty()) return;
        undoStack.push_back(clip);
        clip = std::move(redoStack.back());
        redoStack.pop_back();
        selKeyIdx = -1;
    }
};

entt::entity FindEntityByName(entt::registry* reg, const std::string& name) noexcept {
    if (!reg || name.empty()) return entt::null;
    for (auto [e, tag] : reg->view<TagComponent>().each()) {
        if (tag.name == name) return e;
    }
    return entt::null;
}

void ApplyClipAtTime(entt::registry* reg, const Animation::StrataAnimClip& clip, f32 time,
                     const std::unordered_map<std::string, Vec3>* offsetsDeg = nullptr) noexcept {
    if (!reg) return;
    for (const auto& track : clip.tracks) {
        entt::entity e = FindEntityByName(reg, track.targetName);
        if (e == entt::null || !reg->valid(e) || !reg->all_of<TransformComponent>(e)) continue;
        auto& tr = reg->get<TransformComponent>(e);
        track.EvaluateTransform(time, tr.position, tr.rotation, tr.scale);
        if (offsetsDeg) {
            auto it = offsetsDeg->find(track.boneName);
            if (it != offsetsDeg->end() && it->second.Length() > 1e-3f) {
                const Vec3 offRad(DegToRad(it->second.x), DegToRad(it->second.y), DegToRad(it->second.z));
                const auto qCur = Assets::StrataRetargeter::QuatFromEulerZYX(tr.rotation);
                const auto qOff = Assets::StrataRetargeter::QuatFromEulerZYX(offRad);
                tr.rotation = Assets::StrataRetargeter::QuatToEulerZYX((qCur * qOff).Normalized());
            }
        }
        tr.shadowCacheDirty = true;
    }
}

std::string FindMirrorBoneName(const std::string& boneName) {
    if (boneName.rfind("Left", 0) == 0)  return "Right" + boneName.substr(4);
    if (boneName.rfind("Right", 0) == 0) return "Left"  + boneName.substr(5);
    return {};
}

void DrawRetargetCalibrationTab(entt::registry* reg, TimelineStudioState& st) noexcept {
    ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "Retarget Pose Calibration (Live Additive Bone Offsets)");
    ImGui::TextDisabled("Fix T-Pose / A-Pose arm crossing, shoulder roll, or axis mismatches on any imported clip, then Bake permanently.");

    if (st.clip.tracks.empty()) {
        ImGui::Spacing();
        ImGui::TextWrapped("No animation clip loaded in Timeline yet.");
        if (reg) {
            entt::entity sel = EditorContext::GetSelectedEntity();
            if (sel != entt::null && reg->valid(sel)) {
                if (const auto* ac = reg->try_get<AnimConstructComponent>(sel); ac && !ac->directClipPath.empty()) {
                    if (ImGui::Button("Load Selected Character's Clip into Timeline")) {
                        if (st.clip.LoadFromFile(ac->directClipPath)) {
                            st.clip.linkedPath = ac->directClipPath;
                            std::snprintf(st.clipNameBuf, sizeof(st.clipNameBuf), "%s", st.clip.name.c_str());
                            st.statusMsg = "Loaded clip for calibration: " + st.clip.name;
                        }
                    }
                }
            }
        }
        return;
    }

    bool changed = false;

    // Row 1: 1-Click Quick Fix Presets
    ImGui::Spacing();
    ImGui::TextDisabled("1-Click Quick Presets:");
    if (ImGui::Button("Fix Crossed Arms (+35 deg Out)")) {
        st.retargetOffsetsDeg["LeftUpperArm"].z  += 35.0f;
        st.retargetOffsetsDeg["RightUpperArm"].z -= 35.0f;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("T-Pose -> A-Pose (+45 deg)")) {
        st.retargetOffsetsDeg["LeftUpperArm"].z  += 45.0f;
        st.retargetOffsetsDeg["RightUpperArm"].z -= 45.0f;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("A-Pose -> T-Pose (-35 deg)")) {
        st.retargetOffsetsDeg["LeftUpperArm"].z  -= 35.0f;
        st.retargetOffsetsDeg["RightUpperArm"].z += 35.0f;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Relax Shoulders (+12 deg)")) {
        st.retargetOffsetsDeg["LeftShoulder"].z  += 12.0f;
        st.retargetOffsetsDeg["RightShoulder"].z -= 12.0f;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset All Offsets")) {
        st.retargetOffsetsDeg.clear();
        changed = true;
    }

    ImGui::Separator();

    // Row 2: Per-Bone Additive Rotation Sliders (Pitch / Yaw / Roll) with L/R Mirror Symmetry
    const f32 availW = ImGui::GetContentRegionAvail().x;
    const f32 availH = std::max(110.0f, ImGui::GetContentRegionAvail().y - 36.0f);
    const f32 leftW  = std::clamp(availW * 0.28f, 160.0f, 240.0f);

    ImGui::BeginChild("##CalibBoneList", ImVec2(leftW, availH), true);
    ImGui::TextDisabled("Target Bones (%zu)", st.clip.tracks.size());
    ImGui::Separator();
    st.calibBoneIdx = std::clamp(st.calibBoneIdx, 0, static_cast<int>(st.clip.tracks.size()) - 1);
    for (int i = 0; i < static_cast<int>(st.clip.tracks.size()); ++i) {
        const std::string& bName = st.clip.tracks[static_cast<size_t>(i)].boneName;
        auto it = st.retargetOffsetsDeg.find(bName);
        const bool hasOff = (it != st.retargetOffsetsDeg.end() && it->second.Length() > 0.05f);
        std::string label = hasOff ? ("* " + bName) : bName;
        ImGui::PushID(i);
        if (ImGui::Selectable(label.c_str(), st.calibBoneIdx == i)) {
            st.calibBoneIdx = i;
        }
        ImGui::PopID();
    }
    ImGui::EndChild();

    ImGui::SameLine();

    ImGui::BeginChild("##CalibBoneSliders", ImVec2(0.0f, availH), true);
    const std::string& selBone = st.clip.tracks[static_cast<size_t>(st.calibBoneIdx)].boneName;
    Vec3& off = st.retargetOffsetsDeg[selBone];

    ImGui::Text("Selected Bone: %s", selBone.c_str());
    ImGui::SameLine(0.0f, 18.0f);
    ImGui::Checkbox("Mirror L/R Symmetry", &st.mirrorLR);
    ImGui::SameLine();
    if (ImGui::SmallButton("Zero Bone")) {
        off = Vec3::Zero();
        if (st.mirrorLR) {
            const std::string mName = FindMirrorBoneName(selBone);
            if (!mName.empty()) st.retargetOffsetsDeg[mName] = Vec3::Zero();
        }
        changed = true;
    }

    ImGui::Spacing();
    bool boneChanged = false;
    boneChanged |= StrataUI::SliderFloat("Pitch X (Forward/Back)", &off.x, -180.0f, 180.0f, "%.1f deg");
    boneChanged |= StrataUI::SliderFloat("Yaw Y (Twist/In-Out)",   &off.y, -180.0f, 180.0f, "%.1f deg");
    boneChanged |= StrataUI::SliderFloat("Roll Z (Raise/Lower)",   &off.z, -180.0f, 180.0f, "%.1f deg");

    if (boneChanged) {
        changed = true;
        if (st.mirrorLR) {
            const std::string mName = FindMirrorBoneName(selBone);
            if (!mName.empty()) {
                // Mirroring across YZ plane keeps Pitch (X) equal and negates Yaw (Y) & Roll (Z)
                st.retargetOffsetsDeg[mName] = Vec3(off.x, -off.y, -off.z);
            }
        }
    }

    ImGui::Spacing();
    ImGui::Separator();

    // Bake & Save button
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.54f, 0.28f, 1.0f));
    if (ImGui::Button("Apply & Bake Offsets Permanently to Clip (.sanim.json)")) {
        st.PushUndo();
        int bakedCount = 0;
        for (auto& track : st.clip.tracks) {
            auto it = st.retargetOffsetsDeg.find(track.boneName);
            if (it != st.retargetOffsetsDeg.end() && it->second.Length() > 0.05f) {
                Assets::StrataRetargeter::ApplyAdditiveRotationOffsetToTrack(track, it->second);
                bakedCount++;
            }
        }
        st.retargetOffsetsDeg.clear();
        if (bakedCount > 0) {
            std::string savePath = st.clip.linkedPath;
            if (savePath.empty()) {
                std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                savePath = (dir / (st.clip.name + ".sanim.json")).generic_string();
            }
            if (st.clip.SaveToFile(savePath)) {
                st.clip.linkedPath = savePath;
                if (reg) {
                    // Refresh any entity using AnimationRuntimeSystem so the baked fix plays immediately
                    for (auto [e, ac] : reg->view<AnimConstructComponent>().each()) {
                        Gameplay::AnimationRuntimeSystem::Get().InvalidateEntity(e);
                    }
                }
            }
            ApplyClipAtTime(reg, st.clip, st.currentTime, &st.retargetOffsetsDeg);
            st.statusMsg = "Baked pose offsets into " + std::to_string(bakedCount) + " bone(s) and saved " +
                           std::filesystem::path(savePath).filename().string();
            ConsolePanel::LogInfo("[RetargetCalib] " + st.statusMsg);
        } else {
            st.statusMsg = "No non-zero offsets to bake.";
        }
    }
    ImGui::PopStyleColor();
    ImGui::EndChild();

    if (changed) {
        ApplyClipAtTime(reg, st.clip, st.currentTime, &st.retargetOffsetsDeg);
    }
}

void KeySingleEntity(entt::registry* reg, TimelineStudioState& st, entt::entity e) {
    if (!reg || e == entt::null || !reg->valid(e) || !reg->all_of<TransformComponent>(e)) return;
    const auto* tag = reg->try_get<TagComponent>(e);
    const std::string name = tag ? tag->name : ("Entity_" + std::to_string(static_cast<u32>(entt::to_integral(e))));
    const auto& tr = reg->get<TransformComponent>(e);
    auto& track = st.clip.GetOrCreateTrack(name);
    track.KeyTransform(st.currentTime, tr.position, tr.rotation, tr.scale);
    for (size_t i = 0; i < st.clip.tracks.size(); ++i) {
        if (st.clip.tracks[i].targetName == name) { st.selectedTrack = static_cast<int>(i); break; }
    }
}

void KeyAllRigBones(entt::registry* reg, TimelineStudioState& st) {
    if (!reg) return;
    st.PushUndo();
    u32 count = 0;
    for (auto [e, tag, tr] : reg->view<TagComponent, TransformComponent>().each()) {
        if (tag.tag == "AutoRigBone") {
            auto& track = st.clip.GetOrCreateTrack(tag.name);
            track.KeyTransform(st.currentTime, tr.position, tr.rotation, tr.scale);
            count++;
        }
    }
    if (count == 0) {
        entt::entity sel = EditorContext::GetSelectedEntity();
        if (sel != entt::null) {
            KeySingleEntity(reg, st, sel);
            count = 1;
        }
    }
    st.statusMsg = "Keyed " + std::to_string(count) + " track(s) at t=" + std::to_string(st.currentTime).substr(0, 4) + "s";
    ConsolePanel::LogInfo("[Timeline] " + st.statusMsg);
}

ImU32 ChannelColor(int ch, bool bright = false) noexcept {
    const int axis = ch % 3;
    const u8 a = bright ? 255 : 220;
    if (axis == 0) return IM_COL32(245, 85,  85,  a); // X = Red
    if (axis == 1) return IM_COL32(85,  235, 115, a); // Y = Green
    return                IM_COL32(85,  165, 255, a); // Z = Blue
}

void FitGraphViewToTrack(TimelineStudioState& st) noexcept {
    st.viewMinTime = -0.05f;
    st.viewMaxTime = std::max(0.5f, st.clip.duration + 0.10f);
    f32 lo = 1e9f, hi = -1e9f;
    if (st.selectedTrack >= 0 && st.selectedTrack < static_cast<int>(st.clip.tracks.size())) {
        const auto& tr = st.clip.tracks[static_cast<size_t>(st.selectedTrack)];
        for (int c = 0; c < 9; ++c) {
            if (!st.channelVisible[c]) continue;
            for (const auto& k : tr.channels[c].keys) {
                lo = std::min(lo, k.value);
                hi = std::max(hi, k.value);
            }
        }
    }
    if (lo <= hi) {
        const f32 pad = std::max(0.35f, (hi - lo) * 0.25f);
        st.viewMinVal = lo - pad;
        st.viewMaxVal = hi + pad;
    } else {
        st.viewMinVal = -2.0f;
        st.viewMaxVal =  2.0f;
    }
}

void DrawDopeSheet(entt::registry* reg, TimelineStudioState& st) noexcept {
    const f32 availW = ImGui::GetContentRegionAvail().x;
    const f32 availH = std::max(140.0f, ImGui::GetContentRegionAvail().y - 24.0f);
    const f32 leftW  = std::clamp(availW * 0.24f, 150.0f, 230.0f);
    const f32 rightW = std::max(180.0f, availW - leftW - 6.0f);

    // Left column: Track list (bones / entities)
    ImGui::BeginChild("##DopeTrackList", ImVec2(leftW, availH), true);
    ImGui::TextDisabled("Animated Tracks (%zu)", st.clip.tracks.size());
    ImGui::Separator();
    for (int i = 0; i < static_cast<int>(st.clip.tracks.size()); ++i) {
        const auto& tr = st.clip.tracks[static_cast<size_t>(i)];
        const bool isSel = (st.selectedTrack == i);
        ImGui::PushID(i);
        if (ImGui::Selectable(tr.boneName.c_str(), isSel)) {
            st.selectedTrack = i;
            entt::entity e = FindEntityByName(reg, tr.targetName);
            if (e != entt::null) EditorContext::SetSelectedEntity(e);
        }
        ImGui::PopID();
    }
    if (st.clip.tracks.empty()) {
        ImGui::TextWrapped("Pose a bone or object and press 'K' or 'Key All Bones' to start animating.");
    }
    ImGui::EndChild();

    ImGui::SameLine();

    // Right column: Interactive timeline ruler & draggable diamond keyframes
    ImGui::BeginChild("##DopeGrid", ImVec2(rightW, availH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 sz = ImGui::GetContentRegionAvail();
    const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);

    dl->AddRectFilled(p0, p1, IM_COL32(20, 23, 30, 255));
    const f32 rulerH = 24.0f;
    dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + rulerH), IM_COL32(30, 35, 45, 255));

    const f32 dur = std::max(0.1f, st.clip.duration);
    auto timeToX = [&](f32 t) -> f32 { return p0.x + 12.0f + (t / dur) * std::max(20.0f, sz.x - 24.0f); };
    auto xToTime = [&](f32 x) -> f32 {
        return std::clamp(((x - (p0.x + 12.0f)) / std::max(20.0f, sz.x - 24.0f)) * dur, 0.0f, dur);
    };

    // Frame / second ticks
    const int totalFrames = std::max(1, static_cast<int>(std::round(dur * st.clip.fps)));
    const int stepF = std::max(1, totalFrames / 16);
    for (int f = 0; f <= totalFrames; f += stepF) {
        const f32 t = static_cast<f32>(f) / st.clip.fps;
        const f32 x = timeToX(t);
        dl->AddLine(ImVec2(x, p0.y + rulerH), ImVec2(x, p1.y), IM_COL32(45, 52, 65, 110));
        char fb[16];
        std::snprintf(fb, sizeof(fb), "F%d", f);
        dl->AddText(ImVec2(x + 2.0f, p0.y + 4.0f), IM_COL32(175, 190, 210, 220), fb);
    }

    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##dopeCanvas", sz);
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 mp = ImGui::GetMousePos();

    // Scrubbing on ruler click/drag
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && mp.y <= p0.y + rulerH) {
        st.playing = false;
        st.currentTime = xToTime(mp.x);
        ApplyClipAtTime(reg, st.clip, st.currentTime);
    } else if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && st.dragMode == 0 && mp.y <= p0.y + rulerH + 10.0f) {
        st.playing = false;
        st.currentTime = xToTime(mp.x);
        ApplyClipAtTime(reg, st.clip, st.currentTime);
    }

    // Track rows & diamond keyframes
    const f32 rowH = 22.0f;
    for (int i = 0; i < static_cast<int>(st.clip.tracks.size()); ++i) {
        const f32 yMid = p0.y + rulerH + 10.0f + static_cast<f32>(i) * rowH;
        if (yMid > p1.y) break;
        if (i == st.selectedTrack) {
            dl->AddRectFilled(ImVec2(p0.x, yMid - rowH * 0.5f), ImVec2(p1.x, yMid + rowH * 0.5f), IM_COL32(45, 78, 120, 75));
        }
        dl->AddLine(ImVec2(p0.x, yMid + rowH * 0.5f), ImVec2(p1.x, yMid + rowH * 0.5f), IM_COL32(38, 44, 56, 120));

        auto times = st.clip.tracks[static_cast<size_t>(i)].GatherUniqueKeyTimes();
        for (f32 kt : times) {
            const f32 kx = timeToX(kt);
            const bool isNear = hovered && std::abs(mp.x - kx) < 7.0f && std::abs(mp.y - yMid) < 8.0f;
            const ImU32 col = isNear ? IM_COL32(255, 245, 120, 255) : IM_COL32(245, 185, 55, 240);
            const f32 r = isNear ? 6.0f : 4.8f;
            ImVec2 pts[4] = { {kx, yMid - r}, {kx + r, yMid}, {kx, yMid + r}, {kx - r, yMid} };
            dl->AddConvexPolyFilled(pts, 4, col);
            dl->AddPolyline(pts, 4, IM_COL32(20, 20, 20, 255), ImDrawFlags_Closed, 1.2f);

            if (isNear && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                st.PushUndo();
                st.selectedTrack = i;
                st.dragMode      = 5;
                st.dopeDragTrack = i;
                st.dopeDragOrigT = kt;
            }
            if (isNear && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                // Right-click diamond deletes keyframe at that time across all channels of track
                st.PushUndo();
                auto& tr = st.clip.tracks[static_cast<size_t>(i)];
                for (auto& ch : tr.channels) {
                    ch.keys.erase(std::remove_if(ch.keys.begin(), ch.keys.end(),
                        [kt](const Animation::CurveKey& k) { return std::abs(k.time - kt) < 0.008f; }), ch.keys.end());
                    ch.RecomputeAutoTangents();
                }
                ApplyClipAtTime(reg, st.clip, st.currentTime);
            }
        }
    }

    // Drag diamond horizontally to retime keyframe
    if (st.dragMode == 5) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
            st.dopeDragTrack >= 0 && st.dopeDragTrack < static_cast<int>(st.clip.tracks.size())) {
            const f32 newT = xToTime(mp.x);
            auto& tr = st.clip.tracks[static_cast<size_t>(st.dopeDragTrack)];
            for (auto& ch : tr.channels) {
                for (auto& k : ch.keys) {
                    if (std::abs(k.time - st.dopeDragOrigT) < 0.008f) k.time = newT;
                }
                ch.RecomputeAutoTangents();
            }
            st.dopeDragOrigT = newT;
            st.currentTime   = newT;
            ApplyClipAtTime(reg, st.clip, st.currentTime);
        } else {
            st.dragMode = 0;
        }
    }

    // Red playhead line
    const f32 playX = timeToX(st.currentTime);
    dl->AddLine(ImVec2(playX, p0.y), ImVec2(playX, p1.y), IM_COL32(255, 75, 75, 240), 2.0f);

    ImGui::EndChild();
}

void DrawGraphEditor(entt::registry* reg, TimelineStudioState& st) noexcept {
    if (st.clip.tracks.empty()) {
        ImGui::TextDisabled("No tracks yet. Pose a bone/object and click 'Key Selected (K)' or 'Key All Bones' to edit F-Curves.");
        return;
    }
    st.selectedTrack = std::clamp(st.selectedTrack, 0, static_cast<int>(st.clip.tracks.size()) - 1);
    auto& track = st.clip.tracks[static_cast<size_t>(st.selectedTrack)];

    // Top controls: Track picker + Channel toggles + Tangent Presets
    ImGui::SetNextItemWidth(160.0f);
    if (ImGui::BeginCombo("##GraphTrackCombo", track.boneName.c_str())) {
        for (int i = 0; i < static_cast<int>(st.clip.tracks.size()); ++i) {
            if (ImGui::Selectable(st.clip.tracks[static_cast<size_t>(i)].boneName.c_str(), st.selectedTrack == i)) {
                st.selectedTrack = i;
                st.selKeyIdx = -1;
                FitGraphViewToTrack(st);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    for (int c = 0; c < 9; ++c) {
        if (c > 0) ImGui::SameLine(0.0f, 3.0f);
        const bool on = st.channelVisible[c];
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ChannelColor(c, false));
        if (ImGui::SmallButton(Animation::AnimTrack::ChannelName(c))) {
            st.channelVisible[c] = !st.channelVisible[c];
            if (st.channelVisible[c]) st.selChannel = c;
        }
        if (on) ImGui::PopStyleColor();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Fit View")) FitGraphViewToTrack(st);

    // Tangent / Spacing Presets for selected key (or all visible keys if none selected)
    auto applyMode = [&](Animation::KeyInterpMode m) {
        st.PushUndo();
        if (st.selKeyIdx >= 0 && st.selChannel >= 0 && st.selChannel < 9 &&
            st.selKeyIdx < static_cast<int>(track.channels[st.selChannel].keys.size())) {
            track.channels[st.selChannel].keys[static_cast<size_t>(st.selKeyIdx)].mode = m;
            track.channels[st.selChannel].RecomputeAutoTangents();
        } else {
            for (int c = 0; c < 9; ++c) {
                if (!st.channelVisible[c]) continue;
                for (auto& k : track.channels[c].keys) k.mode = m;
                track.channels[c].RecomputeAutoTangents();
            }
        }
        ApplyClipAtTime(reg, st.clip, st.currentTime);
    };

    ImGui::TextDisabled("Spacing / Tangent:");
    ImGui::SameLine();
    if (ImGui::SmallButton("Auto-Smooth")) applyMode(Animation::KeyInterpMode::AutoSmooth);
    ImGui::SameLine();
    if (ImGui::SmallButton("Linear"))      applyMode(Animation::KeyInterpMode::Linear);
    ImGui::SameLine();
    if (ImGui::SmallButton("Flat (Ease)")) applyMode(Animation::KeyInterpMode::FlatEase);
    ImGui::SameLine();
    if (ImGui::SmallButton("Stepped"))     applyMode(Animation::KeyInterpMode::Stepped);
    ImGui::SameLine();
    if (ImGui::SmallButton("Free Handle")) applyMode(Animation::KeyInterpMode::FreeBezier);

    // Interactive F-Curve Canvas
    const f32 canvasH = std::max(150.0f, ImGui::GetContentRegionAvail().y - 24.0f);
    ImGui::BeginChild("##GraphCurveCanvas", ImVec2(0.0f, canvasH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 sz = ImGui::GetContentRegionAvail();
    const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);

    dl->AddRectFilled(p0, p1, IM_COL32(16, 19, 26, 255));

    const f32 spanT = std::max(0.05f, st.viewMaxTime - st.viewMinTime);
    const f32 spanV = std::max(0.05f, st.viewMaxVal  - st.viewMinVal);
    auto tvToScreen = [&](f32 t, f32 v) -> ImVec2 {
        return ImVec2(
            p0.x + ((t - st.viewMinTime) / spanT) * sz.x,
            p1.y - ((v - st.viewMinVal)  / spanV) * sz.y);
    };
    auto screenToTV = [&](const ImVec2& s, f32& outT, f32& outV) {
        outT = st.viewMinTime + ((s.x - p0.x) / std::max(1.0f, sz.x)) * spanT;
        outV = st.viewMinVal  + ((p1.y - s.y) / std::max(1.0f, sz.y)) * spanV;
    };

    // Grid lines
    for (int gx = 0; gx <= 10; ++gx) {
        const f32 t = st.viewMinTime + (spanT * static_cast<f32>(gx) / 10.0f);
        const f32 x = tvToScreen(t, 0.0f).x;
        dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), IM_COL32(38, 44, 56, 120));
        char tb[16]; std::snprintf(tb, sizeof(tb), "%.2fs", t);
        dl->AddText(ImVec2(x + 2.0f, p0.y + 2.0f), IM_COL32(130, 145, 165, 180), tb);
    }
    for (int gy = 0; gy <= 6; ++gy) {
        const f32 v = st.viewMinVal + (spanV * static_cast<f32>(gy) / 6.0f);
        const f32 y = tvToScreen(0.0f, v).y;
        dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), IM_COL32(38, 44, 56, 120));
        char vb[16]; std::snprintf(vb, sizeof(vb), "%.2f", v);
        dl->AddText(ImVec2(p0.x + 4.0f, y - 12.0f), IM_COL32(130, 145, 165, 180), vb);
    }
    // Zero value line
    const f32 zeroY = tvToScreen(0.0f, 0.0f).y;
    if (zeroY >= p0.y && zeroY <= p1.y) {
        dl->AddLine(ImVec2(p0.x, zeroY), ImVec2(p1.x, zeroY), IM_COL32(95, 105, 125, 170), 1.4f);
    }

    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##fcurveArea", sz);
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 mp = ImGui::GetMousePos();

    // Zoom with mouse wheel & Pan with Middle/Right drag
    if (hovered) {
        const f32 wheel = ImGui::GetIO().MouseWheel;
        if (std::abs(wheel) > 0.01f) {
            const f32 zoom = (wheel > 0.0f) ? 0.86f : 1.16f;
            f32 mt, mv; screenToTV(mp, mt, mv);
            st.viewMinTime = mt + (st.viewMinTime - mt) * zoom;
            st.viewMaxTime = mt + (st.viewMaxTime - mt) * zoom;
            st.viewMinVal  = mv + (st.viewMinVal  - mv) * zoom;
            st.viewMaxVal  = mv + (st.viewMaxVal  - mv) * zoom;
        }
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
            const ImVec2 d = ImGui::GetIO().MouseDelta;
            const f32 dt = -(d.x / std::max(1.0f, sz.x)) * spanT;
            const f32 dv =  (d.y / std::max(1.0f, sz.y)) * spanV;
            st.viewMinTime += dt; st.viewMaxTime += dt;
            st.viewMinVal  += dv; st.viewMaxVal  += dv;
        }
    }

    const f32 handleDt = std::max(0.05f, spanT * 0.08f);

    // Hit-test tangent handles first, then keyframes
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        bool hitSomething = false;
        if (st.selKeyIdx >= 0 && st.selChannel >= 0 && st.selChannel < 9 && st.channelVisible[st.selChannel]) {
            auto& ch = track.channels[st.selChannel];
            if (st.selKeyIdx < static_cast<int>(ch.keys.size())) {
                const auto& k = ch.keys[static_cast<size_t>(st.selKeyIdx)];
                const ImVec2 inH  = tvToScreen(k.time - handleDt, k.value - k.inTangent  * handleDt);
                const ImVec2 outH = tvToScreen(k.time + handleDt, k.value + k.outTangent * handleDt);
                if (std::hypot(mp.x - inH.x, mp.y - inH.y) < 10.0f) {
                    st.PushUndo(); st.dragMode = 2; hitSomething = true;
                } else if (std::hypot(mp.x - outH.x, mp.y - outH.y) < 10.0f) {
                    st.PushUndo(); st.dragMode = 3; hitSomething = true;
                }
            }
        }
        if (!hitSomething) {
            f32 bestD = 11.0f;
            for (int c = 0; c < 9; ++c) {
                if (!st.channelVisible[c]) continue;
                const auto& ch = track.channels[c];
                for (int ki = 0; ki < static_cast<int>(ch.keys.size()); ++ki) {
                    const ImVec2 ks = tvToScreen(ch.keys[static_cast<size_t>(ki)].time, ch.keys[static_cast<size_t>(ki)].value);
                    const f32 d = std::hypot(mp.x - ks.x, mp.y - ks.y);
                    if (d < bestD) {
                        bestD = d;
                        st.selChannel = c;
                        st.selKeyIdx  = ki;
                        hitSomething  = true;
                    }
                }
            }
            if (hitSomething) {
                st.PushUndo();
                st.dragMode = 1;
            } else {
                // Click empty space scrubs playhead
                f32 nt, nv; screenToTV(mp, nt, nv);
                st.playing = false;
                st.currentTime = std::clamp(nt, 0.0f, st.clip.duration);
                ApplyClipAtTime(reg, st.clip, st.currentTime);
            }
        }
    }

    // Active drag handling (move key or shape Bézier tangents for Timing & Spacing!)
    if (st.dragMode >= 1 && st.dragMode <= 3) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
            st.selChannel >= 0 && st.selChannel < 9 &&
            st.selKeyIdx >= 0 && st.selKeyIdx < static_cast<int>(track.channels[st.selChannel].keys.size())) {
            auto& ch = track.channels[st.selChannel];
            auto& k  = ch.keys[static_cast<size_t>(st.selKeyIdx)];
            f32 mt, mv; screenToTV(mp, mt, mv);
            if (st.dragMode == 1) {
                k.time  = std::clamp(mt, 0.0f, st.clip.duration);
                k.value = mv;
                ch.RecomputeAutoTangents();
                st.currentTime = k.time;
            } else if (st.dragMode == 2) {
                k.mode = Animation::KeyInterpMode::FreeBezier;
                const f32 dx = std::max(0.01f, k.time - mt);
                k.inTangent = (k.value - mv) / dx;
            } else if (st.dragMode == 3) {
                k.mode = Animation::KeyInterpMode::FreeBezier;
                const f32 dx = std::max(0.01f, mt - k.time);
                k.outTangent = (mv - k.value) / dx;
            }
            ApplyClipAtTime(reg, st.clip, st.currentTime);
        } else {
            st.dragMode = 0;
        }
    }

    // Draw F-Curves
    for (int c = 0; c < 9; ++c) {
        if (!st.channelVisible[c]) continue;
        const auto& ch = track.channels[c];
        if (ch.keys.empty()) continue;

        const ImU32 col = ChannelColor(c, c == st.selChannel);
        const f32 thick = (c == st.selChannel) ? 2.4f : 1.5f;

        constexpr int kCurveSamples = 140;
        ImVec2 prevPt{};
        for (int s = 0; s <= kCurveSamples; ++s) {
            const f32 t = st.viewMinTime + (spanT * static_cast<f32>(s) / static_cast<f32>(kCurveSamples));
            const f32 v = ch.Evaluate(t, 0.0f);
            const ImVec2 pt = tvToScreen(t, v);
            if (s > 0) dl->AddLine(prevPt, pt, col, thick);
            prevPt = pt;
        }

        // Draw key points & Bézier tangent handles on selected key
        for (int ki = 0; ki < static_cast<int>(ch.keys.size()); ++ki) {
            const auto& k = ch.keys[static_cast<size_t>(ki)];
            const ImVec2 ks = tvToScreen(k.time, k.value);
            const bool isSel = (c == st.selChannel && ki == st.selKeyIdx);

            if (isSel) {
                const ImVec2 inH  = tvToScreen(k.time - handleDt, k.value - k.inTangent  * handleDt);
                const ImVec2 outH = tvToScreen(k.time + handleDt, k.value + k.outTangent * handleDt);
                dl->AddLine(inH,  ks, IM_COL32(255, 225, 95, 220), 1.6f);
                dl->AddLine(outH, ks, IM_COL32(95,  235, 255, 220), 1.6f);
                dl->AddCircleFilled(inH,  4.8f, IM_COL32(255, 225, 95, 255));
                dl->AddCircleFilled(outH, 4.8f, IM_COL32(95,  235, 255, 255));
            }
            dl->AddCircleFilled(ks, isSel ? 5.8f : 4.2f, isSel ? IM_COL32(255, 255, 255, 255) : col);
            dl->AddCircle(ks, isSel ? 6.2f : 4.6f, IM_COL32(15, 18, 22, 255), 12, 1.3f);
        }
    }

    // Playhead vertical line
    const f32 playX = tvToScreen(st.currentTime, 0.0f).x;
    dl->AddLine(ImVec2(playX, p0.y), ImVec2(playX, p1.y), IM_COL32(255, 75, 75, 235), 2.0f);

    ImGui::EndChild();
}

} // namespace

void TimelinePanel::Render() noexcept {
    auto& st = TimelineStudioState::Get();
    auto* reg = EditorContext::GetRegistry();

    // Advance playback smoothly every frame even while user interacts with viewport
    if (st.playing && reg && !st.clip.tracks.empty()) {
        const f32 dt = std::clamp(ImGui::GetIO().DeltaTime, 0.0f, 0.05f);
        st.currentTime += dt;
        if (st.currentTime > st.clip.duration) {
            if (st.clip.loop) st.currentTime = std::fmod(st.currentTime, std::max(0.05f, st.clip.duration));
            else { st.currentTime = st.clip.duration; st.playing = false; }
        }
        ApplyClipAtTime(reg, st.clip, st.currentTime, &st.retargetOffsetsDeg);
    }

    if (!ImGui::Begin("Timeline")) {
        ImGui::End();
        return;
    }

    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        EditorHistoryRouter::Get().SetActivePanel(
            "Timeline",
            []() { TimelineStudioState::Get().Undo(); },
            []() { TimelineStudioState::Get().Redo(); },
            []() { return !TimelineStudioState::Get().undoStack.empty(); },
            []() { return !TimelineStudioState::Get().redoStack.empty(); });
    }

    // Global 'K' shortcut to key selected bone/entity while Timeline or Viewport is active
    if (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_K, false) && reg) {
        entt::entity sel = EditorContext::GetSelectedEntity();
        if (sel != entt::null) {
            st.PushUndo();
            KeySingleEntity(reg, st, sel);
            st.statusMsg = "Keyed selected entity at t=" + std::to_string(st.currentTime).substr(0, 4) + "s";
        }
    }

    // Row 1: Transport + Keying + Auto-Key
    if (ImGui::Button(st.playing ? "Pause" : "Play")) st.playing = !st.playing;
    ImGui::SameLine();
    if (ImGui::Button("Stop")) {
        st.playing = false;
        st.currentTime = 0.0f;
        ApplyClipAtTime(reg, st.clip, st.currentTime, &st.retargetOffsetsDeg);
    }
    ImGui::SameLine();
    ImGui::Checkbox("Loop", &st.clip.loop);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(62.0f);
    if (ImGui::DragFloat("Dur(s)", &st.clip.duration, 0.1f, 0.2f, 60.0f, "%.1f")) {
        st.viewMaxTime = std::max(st.viewMaxTime, st.clip.duration + 0.1f);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(52.0f);
    ImGui::DragFloat("FPS", &st.clip.fps, 1.0f, 12.0f, 60.0f, "%.0f");
    ImGui::SameLine();
    if (ImGui::Button("Key Selected (K)")) {
        if (reg) {
            entt::entity sel = EditorContext::GetSelectedEntity();
            if (sel != entt::null) {
                st.PushUndo();
                KeySingleEntity(reg, st, sel);
                st.statusMsg = "Keyed selected bone/entity.";
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Key All Bones")) {
        KeyAllRigBones(reg, st);
    }
    ImGui::SameLine();
    ImGui::Checkbox("Auto-Key", &st.autoKey);

    // Row 2: Linked Animation File (.sanim.json) + Export (.glb / .fbx)
    ImGui::SetNextItemWidth(155.0f);
    if (ImGui::InputText("##ClipName", st.clipNameBuf, sizeof(st.clipNameBuf))) {
        st.clip.name = st.clipNameBuf;
    }
    ImGui::SameLine();
    if (ImGui::Button("Save .sanim.json")) {
        st.clip.name = st.clipNameBuf;
        std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const std::string outPath = (dir / (st.clip.name + ".sanim.json")).generic_string();
        if (st.clip.SaveToFile(outPath)) {
            st.clip.linkedPath = outPath;
            st.statusMsg = "Saved & linked: " + outPath;
            ConsolePanel::LogInfo("[Timeline] " + st.statusMsg);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Load / Link Clip")) {
        ImGui::OpenPopup("##LoadAnimClipPopup");
    }
    if (ImGui::BeginPopup("##LoadAnimClipPopup")) {
        std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
        std::error_code ec;
        bool foundAny = false;
        if (std::filesystem::exists(dir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                if (entry.is_regular_file() && entry.path().filename().string().ends_with(".sanim.json")) {
                    foundAny = true;
                    if (ImGui::MenuItem(entry.path().filename().string().c_str())) {
                        st.PushUndo();
                        if (st.clip.LoadFromFile(entry.path().generic_string())) {
                            std::snprintf(st.clipNameBuf, sizeof(st.clipNameBuf), "%s", st.clip.name.c_str());
                            FitGraphViewToTrack(st);
                            ApplyClipAtTime(reg, st.clip, st.currentTime);
                            st.statusMsg = "Linked clip: " + entry.path().filename().string();
                        }
                    }
                }
            }
        }
        if (!foundAny) ImGui::TextDisabled("No .sanim.json files in Content/Animations yet.");
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    ImGui::Checkbox("With Mesh", &st.exportWithMesh);
    ImGui::SameLine();
    if (ImGui::Button("Export .glb (Blender/UE5)")) {
        st.clip.name = st.clipNameBuf;
        const auto& ar = Animation::AutoRigLivePreviewState::Get();
        const Animation::SkeletonAsset skel = ar.skeleton.bones.empty()
            ? Animation::SkeletonAsset::CreateDefaultStrataHumanoid()
            : ar.skeleton;
        std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const std::string outPath = (dir / (st.clip.name + ".glb")).generic_string();
        const bool ok = Assets::AnimationExporter::ExportGlb(
            outPath, st.clip, skel,
            ar.bindVerticesWS.empty() ? nullptr : &ar.bindVerticesWS,
            ar.bindUVs.empty()        ? nullptr : &ar.bindUVs,
            ar.bindIndices.empty()    ? nullptr : &ar.bindIndices,
            ar.vertexWeights.empty()  ? nullptr : &ar.vertexWeights,
            st.exportWithMesh);
        st.statusMsg = ok ? ("Exported GLB 2.0 -> " + outPath) : "Failed to export .glb";
        ConsolePanel::LogInfo("[AnimationExporter] " + st.statusMsg);
    }
    ImGui::SameLine();
    if (ImGui::Button("Export .fbx (UE5/Maya)")) {
        st.clip.name = st.clipNameBuf;
        const auto& ar = Animation::AutoRigLivePreviewState::Get();
        const Animation::SkeletonAsset skel = ar.skeleton.bones.empty()
            ? Animation::SkeletonAsset::CreateDefaultStrataHumanoid()
            : ar.skeleton;
        std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const std::string outPath = (dir / (st.clip.name + ".fbx")).generic_string();
        const bool ok = Assets::AnimationExporter::ExportFbxAscii(outPath, st.clip, skel);
        st.statusMsg = ok ? ("Exported FBX 7.4 ASCII -> " + outPath) : "Failed to export .fbx";
        ConsolePanel::LogInfo("[AnimationExporter] " + st.statusMsg);
    }
    ImGui::SameLine();
    if (ImGui::Button("Import & Retarget (.fbx/.bvh/.glb)")) {
        char fileBuf[MAX_PATH] = "";
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = "Animation Files (*.glb;*.gltf;*.fbx;*.bvh)\0*.glb;*.gltf;*.fbx;*.bvh\0glTF / GLB (*.glb;*.gltf)\0*.glb;*.gltf\0FBX Animation (*.fbx)\0*.fbx\0BVH Mocap (*.bvh)\0*.bvh\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile   = fileBuf;
        ofn.nMaxFile    = MAX_PATH;
        ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) {
            const Animation::SkeletonAsset skel = Gameplay::AnimationRuntimeSystem::Get().ResolveCharacterSkeleton(reg, EditorContext::GetSelectedEntity());
            Animation::StrataAnimClip retargeted{};
            auto rep = Assets::StrataRetargeter::RetargetFile(fileBuf, skel, retargeted, 30.0f);
            if (rep.success) {
                Assets::StrataRetargeter::ApplyOneEuroFilterToClip(retargeted, 1.4f, 0.08f);
                st.PushUndo();
                st.clip = std::move(retargeted);
                std::snprintf(st.clipNameBuf, sizeof(st.clipNameBuf), "%s", st.clip.name.c_str());
                st.currentTime = 0.0f;
                st.playing     = true;
                FitGraphViewToTrack(st);
                ApplyClipAtTime(reg, st.clip, 0.0f);

                // Auto-save retargeted .sanim.json in Content/Animations/
                std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                const std::string savedPath = (dir / (st.clip.name + ".sanim.json")).generic_string();
                if (st.clip.SaveToFile(savedPath)) {
                    st.clip.linkedPath = savedPath;
                    // Also bind directly to the currently selected character entity so it animates IMMEDIATELY!
                    entt::entity sel = EditorContext::GetSelectedEntity();
                    if (reg && sel != entt::null && reg->valid(sel)) {
                        auto& ac = reg->get_or_emplace<AnimConstructComponent>(sel);
                        ac.enabled        = true;
                        ac.playInEditor   = true;
                        ac.directClipPath = savedPath;
                        Gameplay::AnimationRuntimeSystem::Get().InvalidateEntity(sel);
                    }
                }

                st.statusMsg = rep.message;
                ConsolePanel::LogInfo("[StrataRetargeter] " + rep.message);
            } else {
                st.statusMsg = "Retarget failed: " + rep.message;
                ConsolePanel::LogWarning("[StrataRetargeter] " + rep.message);
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Import from Video (.mp4)")) {
        char vidBuf[MAX_PATH] = "";
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = "Video Files (*.mp4;*.mov;*.avi;*.webm)\0*.mp4;*.mov;*.avi;*.webm\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile   = vidBuf;
        ofn.nMaxFile    = MAX_PATH;
        ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) {
            std::filesystem::path scriptPath = Core::PathResolver::GetEngineRoot() / "Tools" / "VideoMocap" / "video_to_bvh.py";
            std::filesystem::path animDir    = Core::PathResolver::GetContentDir() / "Animations";
            std::error_code ec;
            std::filesystem::create_directories(animDir, ec);
            const std::string stem    = std::filesystem::path(vidBuf).stem().string();
            const std::string outBvh  = (animDir / (stem + "_video.bvh")).generic_string();
            const std::string cmd     = "python \"" + scriptPath.string() + "\" \"" + std::string(vidBuf) + "\" \"" + outBvh + "\" --fps 30";

            ConsolePanel::LogInfo("[VideoMocap] Extracting 3D pose from video: " + std::string(vidBuf));
            const int rc = std::system(cmd.c_str());
            if (rc == 0 && std::filesystem::exists(outBvh, ec)) {
                const auto& ar = Animation::AutoRigLivePreviewState::Get();
                const Animation::SkeletonAsset skel = ar.skeleton.bones.empty()
                    ? Animation::SkeletonAsset::CreateDefaultStrataHumanoid()
                    : ar.skeleton;
                Animation::StrataAnimClip retargeted{};
                auto rep = Assets::StrataRetargeter::RetargetFromBvh(outBvh, skel, retargeted, 30.0f);
                if (rep.success) {
                    Assets::StrataRetargeter::ApplyOneEuroFilterToClip(retargeted, 1.1f, 0.06f);
                    const auto gait = Assets::StrataRetargeter::ExtractProceduralGaitMetrics(retargeted);
                    st.PushUndo();
                    st.clip = std::move(retargeted);
                    std::snprintf(st.clipNameBuf, sizeof(st.clipNameBuf), "%s", st.clip.name.c_str());
                    st.currentTime = 0.0f;
                    st.playing     = true;
                    FitGraphViewToTrack(st);
                    ApplyClipAtTime(reg, st.clip, 0.0f);
                    const std::string savedPath = (animDir / (st.clip.name + ".sanim.json")).generic_string();
                    if (st.clip.SaveToFile(savedPath)) st.clip.linkedPath = savedPath;

                    char gBuf[160];
                    std::snprintf(gBuf, sizeof(gBuf),
                        "%s | Procedural Gait: %.2fHz, HipBob=%.3fm, ArmSwing=%.2frad",
                        rep.message.c_str(), gait.strideFrequencyHz, gait.hipBobAmplitude, gait.armSwingAmplitude);
                    st.statusMsg = gBuf;
                    ConsolePanel::LogInfo("[VideoMocap] " + st.statusMsg);
                } else {
                    st.statusMsg = "Video BVH retarget failed: " + rep.message;
                    ConsolePanel::LogWarning("[VideoMocap] " + st.statusMsg);
                }
            } else {
                st.statusMsg = "VideoMocap failed (code " + std::to_string(rc) + "). Run: pip install mediapipe opencv-python numpy";
                ConsolePanel::LogWarning("[VideoMocap] " + st.statusMsg);
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Smooth (1-Euro)")) {
        if (!st.clip.tracks.empty()) {
            st.PushUndo();
            Assets::StrataRetargeter::ApplyOneEuroFilterToClip(st.clip, 1.2f, 0.08f);
            ApplyClipAtTime(reg, st.clip, st.currentTime);
            st.statusMsg = "Applied One-Euro adaptive anti-jitter filter to all tracks.";
            ConsolePanel::LogInfo("[Timeline] " + st.statusMsg);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Extract Procedural Gait")) {
        const auto gait = Assets::StrataRetargeter::ExtractProceduralGaitMetrics(st.clip);
        if (gait.valid) {
            char gBuf[180];
            std::snprintf(gBuf, sizeof(gBuf),
                "Procedural Gait Extracted -> Stride=%.2fHz | HipBob=%.3fm | ArmSwing=%.2frad | LegSwing=%.2frad | SpineLean=%.2frad",
                gait.strideFrequencyHz, gait.hipBobAmplitude, gait.armSwingAmplitude, gait.legSwingAmplitude, gait.spineLeanAvgRad);
            st.statusMsg = gBuf;
            ConsolePanel::LogInfo("[ProceduralRig] " + st.statusMsg);
        } else {
            st.statusMsg = "No animated tracks to extract procedural gait from.";
        }
    }
    {
        auto& ar = Animation::AutoRigLivePreviewState::Get();
        ImGui::SameLine();
        const bool flOn = ar.procRigSettings.enableFootLockIK;
        if (flOn) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.56f, 0.30f, 1.0f));
        if (ImGui::Button(flOn ? "Foot-Lock IK: ON" : "Foot-Lock IK")) {
            ar.procRigSettings.enableFootLockIK = !ar.procRigSettings.enableFootLockIK;
            ar.procRigState.leftFoot = {};
            ar.procRigState.rightFoot = {};
        }
        if (flOn) ImGui::PopStyleColor();

        ImGui::SameLine();
        const bool spOn = ar.procRigSettings.enableSpringInertia;
        if (spOn) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.72f, 1.0f));
        if (ImGui::Button(spOn ? "Spring Inertia: ON" : "Spring Inertia")) {
            ar.procRigSettings.enableSpringInertia = !ar.procRigSettings.enableSpringInertia;
            ar.procRigState.initialized = false;
        }
        if (spOn) ImGui::PopStyleColor();
    }

    // Time scrubber slider
    if (StrataUI::SliderFloat("Time (s)", &st.currentTime, 0.0f, std::max(0.1f, st.clip.duration), "%.2f s")) {
        st.playing = false;
        ApplyClipAtTime(reg, st.clip, st.currentTime, &st.retargetOffsetsDeg);
    }

    if (ImGui::BeginTabBar("##TimelineViewTabs")) {
        if (ImGui::BeginTabItem("Dope Sheet")) {
            DrawDopeSheet(reg, st);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Graph Editor (Timing & Spacing)")) {
            DrawGraphEditor(reg, st);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Retarget Calibration (Pose Offsets)")) {
            DrawRetargetCalibrationTab(reg, st);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    if (!st.statusMsg.empty()) {
        ImGui::TextDisabled("%s", st.statusMsg.c_str());
    }

    ImGui::End();
}

} // namespace StrataEngine
