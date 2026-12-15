#include "EditorUI/panels/TimelinePanel.hpp"
#include "Core/ECS.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"

#include <algorithm>
#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"

namespace StrataEngine {

namespace {

Vec3 LerpVec3(const Vec3& a, const Vec3& b, f32 t) noexcept {
    return Vec3(
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t
    );
}

void EvaluateAnimation(const AnimationComponent& anim, TransformComponent& tr) noexcept {
    if (anim.keyframes.empty()) return;
    if (anim.keyframes.size() == 1 || anim.currentTime <= anim.keyframes.front().time) {
        tr.position = anim.keyframes.front().position;
        tr.rotation = anim.keyframes.front().rotation;
        tr.scale    = anim.keyframes.front().scale;
        return;
    }
    if (anim.currentTime >= anim.keyframes.back().time) {
        tr.position = anim.keyframes.back().position;
        tr.rotation = anim.keyframes.back().rotation;
        tr.scale    = anim.keyframes.back().scale;
        return;
    }

    for (size_t i = 0; i + 1 < anim.keyframes.size(); ++i) {
        const auto& k0 = anim.keyframes[i];
        const auto& k1 = anim.keyframes[i + 1];
        if (anim.currentTime >= k0.time && anim.currentTime <= k1.time) {
            f32 span = k1.time - k0.time;
            f32 t = (span > 1e-5f) ? ((anim.currentTime - k0.time) / span) : 0.0f;
            tr.position = LerpVec3(k0.position, k1.position, t);
            tr.rotation = LerpVec3(k0.rotation, k1.rotation, t);
            tr.scale    = LerpVec3(k0.scale,    k1.scale,    t);
            return;
        }
    }
}

} // namespace

void TimelinePanel::Render() noexcept {
    if (ImGui::Begin("Timeline")) {
        auto* reg = EditorContext::GetRegistry();
        entt::entity sel = EditorContext::GetSelectedEntity();

        if (!reg || sel == entt::null || !reg->valid(sel) || !reg->all_of<TransformComponent>(sel)) {
            ImGui::TextDisabled("Selecciona una entidad para animar sus keyframes.");
            ImGui::End();
            return;
        }

        auto* anim = reg->try_get<AnimationComponent>(sel);
        if (!anim) {
            if (ImGui::Button("+ Add Animation Timeline")) {
                EditorContext::PushUndoSnapshot();
                reg->emplace<AnimationComponent>(sel);
            }
            ImGui::End();
            return;
        }

        auto& tr = reg->get<TransformComponent>(sel);

        if (ImGui::Button(anim->playing ? "Pause" : "Play")) {
            anim->playing = !anim->playing;
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop")) {
            anim->playing = false;
            anim->currentTime = 0.0f;
            EvaluateAnimation(*anim, tr);
        }
        ImGui::SameLine();
        ImGui::Checkbox("Loop", &anim->loop);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70.0f);
        ImGui::DragFloat("Duration", &anim->duration, 0.1f, 0.5f, 60.0f, "%.1fs");
        ImGui::SameLine();
        if (ImGui::Button("+ Add Keyframe")) {
            EditorContext::PushUndoSnapshot();
            TransformKeyframe kf{ anim->currentTime, tr.position, tr.rotation, tr.scale };
            anim->keyframes.push_back(kf);
            std::sort(anim->keyframes.begin(), anim->keyframes.end(),
                [](const TransformKeyframe& a, const TransformKeyframe& b) { return a.time < b.time; });
            ConsolePanel::LogInfo("Keyframe agregado en t=" + std::to_string(kf.time) + "s");
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Keys")) {
            EditorContext::PushUndoSnapshot();
            anim->keyframes.clear();
        }

        // Scrubbing slider
        if (StrataUI::SliderFloat("Time (s)", &anim->currentTime, 0.0f, anim->duration, "%.2f s")) {
            EvaluateAnimation(*anim, tr);
        }

        ImGui::Separator();
        ImGui::Text("Keyframes (%zu):", anim->keyframes.size());
        for (size_t i = 0; i < anim->keyframes.size(); ++i) {
            const auto& kf = anim->keyframes[i];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::SmallButton("Go")) {
                anim->currentTime = kf.time;
                EvaluateAnimation(*anim, tr);
            }
            ImGui::SameLine();
            ImGui::Text("t=%.2fs | Pos(%.1f, %.1f, %.1f)", kf.time, kf.position.x, kf.position.y, kf.position.z);
            ImGui::PopID();
        }
    }
    ImGui::End();
}

} // namespace StrataEngine
