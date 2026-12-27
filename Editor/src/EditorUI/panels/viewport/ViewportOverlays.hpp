#pragma once

#include "Core/ECS.hpp"
#include "Gameplay/EnemyAISystem.hpp"
#include "Gameplay/NavMeshSystem.hpp"
#include "Core/Types.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "Renderer/CinematicCameraSettings.hpp"
#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <cmath>
#include <string>

namespace StrataEngine::ViewportDetail {

inline void RenderFramingGuides(
    const Renderer::CinematicCameraSettings& cineCam,
    ImVec2 imgMin,
    ImVec2 imgMax) noexcept
{
    if (!cineCam.enabled) return;

    f32 imageWidth  = imgMax.x - imgMin.x;
    f32 imageHeight = imgMax.y - imgMin.y;
    if (imageWidth <= 1.0f || imageHeight <= 1.0f) return;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    f32 targetAspect = cineCam.GetTargetAspectRatio();
    ImVec2 frameMin = imgMin;
    ImVec2 frameMax = imgMax;

    if (targetAspect > 0.1f) {
        f32 currentAspect = imageWidth / imageHeight;
        ImU32 barCol = IM_COL32(0, 0, 0, 215);
        if (currentAspect < targetAspect) {
            f32 desiredH = imageWidth / targetAspect;
            f32 barH = (imageHeight - desiredH) * 0.5f;
            dl->AddRectFilled(imgMin, ImVec2(imgMax.x, imgMin.y + barH), barCol);
            dl->AddRectFilled(ImVec2(imgMin.x, imgMax.y - barH), imgMax, barCol);
            frameMin.y += barH;
            frameMax.y -= barH;
        } else if (currentAspect > targetAspect) {
            f32 desiredW = imageHeight * targetAspect;
            f32 barW = (imageWidth - desiredW) * 0.5f;
            dl->AddRectFilled(imgMin, ImVec2(imgMin.x + barW, imgMax.y), barCol);
            dl->AddRectFilled(ImVec2(imgMax.x - barW, imgMin.y), imgMax, barCol);
            frameMin.x += barW;
            frameMax.x -= barW;
        }
        dl->AddRect(frameMin, frameMax, IM_COL32(255, 255, 255, 95), 0.0f, 0, 1.0f);
    }

    if (cineCam.ruleOfThirds) {
        f32 fw = frameMax.x - frameMin.x;
        f32 fh = frameMax.y - frameMin.y;
        ImU32 gridCol = IM_COL32(255, 255, 255, 75);
        dl->AddLine(ImVec2(frameMin.x + fw * (1.0f / 3.0f), frameMin.y), ImVec2(frameMin.x + fw * (1.0f / 3.0f), frameMax.y), gridCol);
        dl->AddLine(ImVec2(frameMin.x + fw * (2.0f / 3.0f), frameMin.y), ImVec2(frameMin.x + fw * (2.0f / 3.0f), frameMax.y), gridCol);
        dl->AddLine(ImVec2(frameMin.x, frameMin.y + fh * (1.0f / 3.0f)), ImVec2(frameMax.x, frameMin.y + fh * (1.0f / 3.0f)), gridCol);
        dl->AddLine(ImVec2(frameMin.x, frameMin.y + fh * (2.0f / 3.0f)), ImVec2(frameMax.x, frameMin.y + fh * (2.0f / 3.0f)), gridCol);
    }
}

inline void RenderGiPopup(
    bool& strataGiEnabled,
    int& strataGiMode,
    bool& strataGi15HzBayer,
    bool& strataGiDebugOnly,
    f32& strataGiIntensity,
    f32& strataGiRadius) noexcept
{
    if (ImGui::BeginPopup("ViewportGiPopup")) {
        ImGui::TextUnformatted("Global Illumination (GI)");
        ImGui::Separator();
        ImGui::Checkbox("Enable GI", &strataGiEnabled);

        const char* giModes[] = {
            "Legacy (2.5D Radiance Cascades)",
            "CWBVH Software RT GI (New)"
        };
        ImGui::SetNextItemWidth(220.0f);
        ImGui::Combo("GI Method", &strataGiMode, giModes, 2);
        if (strataGiMode == 1) {
            ImGui::TextColored(ImVec4(0.45f, 0.90f, 1.0f, 1.0f), "CWBVH 8-wide Compute Traversal (4-6GB GPU)");
        }

        ImGui::Separator();
        ImGui::Checkbox("15 Hz Bayer 2x2 Mode", &strataGi15HzBayer);
        ImGui::Checkbox("Debug: GI Only", &strataGiDebugOnly);
        StrataUI::SliderFloat("GI Intensity", &strataGiIntensity, 0.0f, 2.5f);
        StrataUI::SliderFloat("GI Radius (m)", &strataGiRadius, 0.5f, 8.0f);
        ImGui::EndPopup();
    }
}

inline void RenderLightPopup(
    f32& globalRainWetness,
    bool& useClusteredLighting,
    bool& shadowsEnabled,
    bool& useDifferentialShadowCache,
    bool& staticShadowCacheValid,
    Vec3& lightDir,
    f32& lightDiffuse,
    f32& lightAmbient) noexcept
{
    if (ImGui::BeginPopup("ViewportLightPopup")) {
        ImGui::TextUnformatted("Clustered (128) + Shadow Atlas 16x");
        ImGui::Separator();
        StrataUI::SliderFloat("Rain / Wetness", &globalRainWetness, 0.0f, 1.0f);
        ImGui::Checkbox("Clustered Compute (128 Lights)", &useClusteredLighting);
        ImGui::Checkbox("Enable Shadows", &shadowsEnabled);
        if (ImGui::Checkbox("Differential Shadow Cache", &useDifferentialShadowCache)) {
            staticShadowCacheValid = false;
        }
        if (ImGui::SmallButton("Rebake Static Shadows")) {
            staticShadowCacheValid = false;
            if (auto* reg = EditorContext::GetRegistry()) {
                for (auto [e, tr] : reg->view<TransformComponent>().each()) {
                    tr.shadowCacheDirty = true;
                }
            }
            ConsolePanel::LogInfo("[Shadows] Cache de sombras estaticas invalidado y re-horneado.");
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Spawn Cloth Flag")) {
            if (auto* reg = EditorContext::GetRegistry()) {
                EditorContext::PushUndoSnapshot();
                auto e = reg->create();
                reg->emplace<TagComponent>(e).name = "XPBD Cloth Flag";
                auto& tr = reg->emplace<TransformComponent>(e);
                tr.position = Vec3(-2.5f, 3.2f, 0.0f);
                auto& mat = reg->emplace<MaterialComponent>(e);
                mat.lobeModel = MaterialComponent::LobeModel::CharlieSheen;
                mat.albedo = Vec3(0.82f, 0.16f, 0.18f);
                mat.sheenColor = Vec3(1.0f, 0.75f, 0.75f);
                reg->emplace<ClothComponent>(e);
                EditorContext::SetSelectedEntity(e);
            }
        }
        if (ImGui::SmallButton("Spawn 64 Demo Lights")) {
            if (auto* reg = EditorContext::GetRegistry()) {
                EditorContext::PushUndoSnapshot();

                auto spawnSpot = [&](const char* name, Vec3 pos, Vec3 rotDeg, Vec3 color) {
                    auto e = reg->create();
                    auto& tag = reg->emplace<TagComponent>(e);
                    tag.name = name;
                    auto& tr = reg->emplace<TransformComponent>(e);
                    tr.position = pos;
                    tr.rotation = Vec3(DegToRad(rotDeg.x), DegToRad(rotDeg.y), DegToRad(rotDeg.z));
                    tr.scale = Vec3(0.28f, 0.28f, 0.28f);
                    auto& lc = reg->emplace<LightComponent>(e);
                    lc.type = LightComponent::Type::Spot;
                    lc.color = color;
                    lc.intensity = 2.6f;
                    lc.radius = 25.0f;
                    lc.spotAngle = 65.0f;
                    lc.spotInnerAngle = 40.0f;
                    lc.castShadow = true;
                };
                spawnSpot("DemoSpot_Warm", Vec3(5.5f, 6.5f, 5.5f),  Vec3(-40.0f,  45.0f, 0.0f), Vec3(1.0f, 0.88f, 0.72f));
                spawnSpot("DemoSpot_Cool", Vec3(-5.5f, 6.5f, 5.5f), Vec3(-40.0f, -45.0f, 0.0f), Vec3(0.68f, 0.85f, 1.0f));

                for (int i = 0; i < 64; ++i) {
                    int gx = i % 8;
                    int gz = i / 8;
                    auto e = reg->create();
                    auto& tag = reg->emplace<TagComponent>(e);
                    tag.name = "ClusterLight_" + std::to_string(i);
                    auto& tr = reg->emplace<TransformComponent>(e);
                    tr.position = Vec3((gx - 3.5f) * 2.2f, 1.2f + (i % 3) * 0.6f, (gz - 3.5f) * 2.2f);
                    tr.scale = Vec3(0.18f, 0.18f, 0.18f);
                    auto& lc = reg->emplace<LightComponent>(e);
                    lc.type = LightComponent::Type::Point;
                    lc.color = Vec3(
                        0.35f + 0.65f * std::abs(std::sin(i * 1.1f)),
                        0.35f + 0.65f * std::abs(std::sin(i * 2.3f + 1.0f)),
                        0.35f + 0.65f * std::abs(std::sin(i * 3.7f + 2.0f))
                    );
                    lc.intensity = 0.75f;
                    lc.radius = 3.8f;
                    lc.castShadow = false;
                }
                staticShadowCacheValid = false;
            }
        }
        ImGui::Separator();
        ImGui::DragFloat3("Default Dir", &lightDir.x, 0.05f, -1.0f, 1.0f);
        StrataUI::SliderFloat("Default Diffuse", &lightDiffuse, 0.0f, 3.0f);
        StrataUI::SliderFloat("Ambient", &lightAmbient, 0.0f, 1.0f);
        ImGui::EndPopup();
    }
}

inline void DrawAIDebugOverlay(
    entt::registry* reg,
    const Mat4& viewProj,
    ImVec2 imgMin,
    ImVec2 imgMax) noexcept
{
    if (!reg) return;
    const auto& dbg = Gameplay::NavMeshDebugSettings::Get();
    if (!dbg.showNavMesh && !dbg.showVisionCones && !dbg.showPaths && !dbg.showStateLabels) return;

    const f32 w = imgMax.x - imgMin.x;
    const f32 h = imgMax.y - imgMin.y;
    if (w < 8.0f || h < 8.0f) return;

    auto project = [&](const Vec3& p, ImVec2& out) -> bool {
        const f32 cx = viewProj.m[0]*p.x + viewProj.m[4]*p.y + viewProj.m[8]*p.z  + viewProj.m[12];
        const f32 cy = viewProj.m[1]*p.x + viewProj.m[5]*p.y + viewProj.m[9]*p.z  + viewProj.m[13];
        const f32 cw = viewProj.m[3]*p.x + viewProj.m[7]*p.y + viewProj.m[11]*p.z + viewProj.m[15];
        if (cw <= 0.05f) return false;
        const f32 nx = cx / cw;
        const f32 ny = cy / cw;
        if (nx < -1.4f || nx > 1.4f || ny < -1.4f || ny > 1.4f) return false;
        out.x = imgMin.x + (nx * 0.5f + 0.5f) * w;
        out.y = imgMin.y + (0.5f - ny * 0.5f) * h;
        return true;
    };

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(imgMin, imgMax, true);

    if (dbg.showNavMesh) {
        const auto& nav = Gameplay::NavMeshManager::Get().grid;
        if (nav.IsBaked()) {
            const u32 stride = (nav.gridW > 64 || nav.gridH > 64) ? 2u : 1u;
            for (u32 gz = 0; gz < nav.gridH; gz += stride) {
                for (u32 gx = 0; gx < nav.gridW; gx += stride) {
                    if (!nav.IsCellWalkable(static_cast<int>(gx), static_cast<int>(gz))) continue;
                    ImVec2 sp;
                    if (project(nav.CellToWorld(gx, gz) + Vec3(0.0f, 0.06f, 0.0f), sp)) {
                        dl->AddCircleFilled(sp, 2.2f, IM_COL32(65, 220, 255, 115));
                    }
                }
            }
        }
    }

    for (auto [e, tr, ai] : reg->view<TransformComponent, AIAgentComponent>().each()) {
        if (!ai.enabled) continue;
        const Vec3 origin = tr.position + Vec3(0.0f, 0.15f, 0.0f);
        const ImU32 stateCol = (ai.state == 4u) ? IM_COL32(255, 65, 65, 225)
                             : (ai.state == 3u) ? IM_COL32(255, 165, 45, 225)
                             : (ai.state == 2u) ? IM_COL32(245, 230, 70, 220)
                             : IM_COL32(75, 235, 130, 195);

        if (dbg.showVisionCones) {
            ImVec2 o2;
            if (project(origin, o2)) {
                const f32 halfRad = DegToRad(std::clamp(ai.sightFovDeg, 15.0f, 360.0f) * 0.5f);
                const f32 yaw = tr.rotation.y;
                ImVec2 prev{};
                bool hasPrev = false;
                constexpr int kSegs = 12;
                for (int i = 0; i <= kSegs; ++i) {
                    const f32 a = yaw - halfRad + (2.0f * halfRad) * (static_cast<f32>(i) / static_cast<f32>(kSegs));
                    const Vec3 tip(origin.x + std::sin(a) * ai.sightRange, origin.y, origin.z + std::cos(a) * ai.sightRange);
                    ImVec2 p2;
                    if (project(tip, p2)) {
                        if (i == 0 || i == kSegs) dl->AddLine(o2, p2, stateCol, 1.5f);
                        if (hasPrev) dl->AddLine(prev, p2, stateCol, 1.5f);
                        prev = p2;
                        hasPrev = true;
                    } else {
                        hasPrev = false;
                    }
                }
            }
        }

        if (dbg.showPaths && !ai.currentPath.empty()) {
            ImVec2 prev{};
            bool hasPrev = project(origin, prev);
            for (size_t i = ai.pathIndex; i < ai.currentPath.size(); ++i) {
                ImVec2 p2;
                if (project(ai.currentPath[i] + Vec3(0.0f, 0.15f, 0.0f), p2)) {
                    if (hasPrev) dl->AddLine(prev, p2, IM_COL32(255, 215, 75, 230), 2.0f);
                    dl->AddCircleFilled(p2, 3.5f, IM_COL32(255, 215, 75, 240));
                    prev = p2;
                    hasPrev = true;
                } else {
                    hasPrev = false;
                }
            }
        }

        if (dbg.showStateLabels) {
            ImVec2 lblPos;
            if (project(tr.position + Vec3(0.0f, 2.0f, 0.0f), lblPos)) {
                char txt[64];
                std::snprintf(txt, sizeof(txt), "[%s %.0f%%]",
                    Gameplay::EnemyAISystem::StateName(ai.state), ai.alertLevel * 100.0f);
                const ImVec2 ts = ImGui::CalcTextSize(txt);
                dl->AddRectFilled(ImVec2(lblPos.x - ts.x * 0.5f - 4, lblPos.y - 2),
                                  ImVec2(lblPos.x + ts.x * 0.5f + 4, lblPos.y + ts.y + 2), IM_COL32(18, 20, 26, 205), 3.0f);
                dl->AddText(ImVec2(lblPos.x - ts.x * 0.5f, lblPos.y), stateCol, txt);
            }
        }
    }

    dl->PopClipRect();
}

} // namespace StrataEngine::ViewportDetail
