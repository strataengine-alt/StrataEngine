#pragma once

#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "Occlusion/OcclusionSettings.hpp"
#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <string>

namespace StrataEngine {

class OcclusionPanel {
public:
    void Render() noexcept {
        if (!ImGui::Begin("Occlusion & Visibility")) {
            ImGui::End();
            return;
        }

        auto& settings     = Renderer::GetGlobalOcclusionSettings();
        const auto& stats  = Renderer::GetGlobalOcclusionStats();
        const auto& rStats = EditorContext::GetRenderStats();

        ImGui::TextUnformatted("Fox-Strata v8 â€” Sistema de Oclusion Dual");
        ImGui::Separator();

        const char* visModes[] = {
            "Disabled (Frustum Only)",
            "Fox Engine (CPU Software SIMD + PVS)",
            "Decima Engine (GPU Two-Pass Hi-Z)",
            "Hybrid Auto (Fox Macro + Decima GPU)"
        };
        int vIdx = static_cast<int>(settings.visibilityMode);
        if (ImGui::Combo("Visibility Mode", &vIdx, visModes, 4)) {
            settings.visibilityMode = static_cast<Renderer::OcclusionMode>(vIdx);
        }

        const char* aoModes[] = {
            "Off",
            "Fox Fast SSAO (Performance / iGPU)",
            "Decima Multi-Scale GTAO"
        };
        int aoIdx = static_cast<int>(settings.aoMode);
        if (ImGui::Combo("Ambient Occlusion", &aoIdx, aoModes, 3)) {
            settings.aoMode = static_cast<Renderer::AmbientOcclusionMode>(aoIdx);
        }

        if (settings.aoMode != Renderer::AmbientOcclusionMode::Off) {
            ImGui::Checkbox("Debug AO Only (Grayscale)", &settings.debugAoOnly);
            StrataUI::SliderFloat("AO Radius (px)",   &settings.aoRadiusPx,  4.0f, 48.0f, "%.1f px");
            StrataUI::SliderFloat("AO Intensity",     &settings.aoIntensity, 0.2f, 3.0f,  "%.2f");
            StrataUI::SliderFloat("AO Depth Bias",    &settings.aoBias,      0.005f, 0.15f, "%.3f");
        }

        ImGui::Separator();
        ImGui::Checkbox("Freeze Occlusion (Move Camera to Inspect)", &settings.freezeOcclusion);
        if (ImGui::SmallButton("Spawn Occlusion Test Wall")) {
            if (auto* reg = EditorContext::GetRegistry()) {
                EditorContext::PushUndoSnapshot();

                auto wall = reg->create();
                reg->emplace<TagComponent>(wall).name = "Occlusion_Wall";
                auto& wtr = reg->emplace<TransformComponent>(wall);
                wtr.position = Vec3(0.0f, 2.0f, 1.5f);
                wtr.scale    = Vec3(7.0f, 4.0f, 0.6f);
                wtr.shadowCacheDirty = true;
                auto& wmat = reg->emplace<MaterialComponent>(wall);
                wmat.albedo = Vec3(0.42f, 0.44f, 0.48f);

                for (int i = 0; i < 12; ++i) {
                    int gx = i % 4;
                    int gz = i / 4;
                    auto box = reg->create();
                    reg->emplace<TagComponent>(box).name = "Hidden_Cube_" + std::to_string(i);
                    auto& btr = reg->emplace<TransformComponent>(box);
                    btr.position = Vec3((gx - 1.5f) * 1.4f, 1.0f, -1.5f - gz * 1.8f);
                    btr.scale    = Vec3(0.85f, 0.85f, 0.85f);
                    btr.shadowCacheDirty = true;
                    auto& bmat = reg->emplace<MaterialComponent>(box);
                    bmat.albedo = Vec3(0.20f + 0.18f * gx, 0.72f, 0.90f - 0.22f * gz);
                }

                EditorContext::SetSelectedEntity(wall);
                ConsolePanel::LogInfo("[Occlusion] Muro oclusor + 12 cubos ocultos creados. Activa 'Freeze Occlusion' y mueve la camara para ver el descarte.");
            }
        }

        ImGui::Separator();
        if (ImGui::CollapsingHeader("Fox Engine (CPU Software Occlusion)", ImGuiTreeNodeFlags_DefaultOpen)) {
            const char* resLabels[] = { "128 x 72 (Ultra Fast)", "256 x 144 (Default)", "320 x 180 (High Precision)" };
            int resIdx = 1;
            if (settings.foxSoftwareWidth <= 128u)      resIdx = 0;
            else if (settings.foxSoftwareWidth >= 320u) resIdx = 2;

            if (ImGui::Combo("Software Z-Buffer", &resIdx, resLabels, 3)) {
                if (resIdx == 0)      { settings.foxSoftwareWidth = 128; settings.foxSoftwareHeight = 72; }
                else if (resIdx == 1) { settings.foxSoftwareWidth = 256; settings.foxSoftwareHeight = 144; }
                else                  { settings.foxSoftwareWidth = 320; settings.foxSoftwareHeight = 180; }
            }

            int maxOcc = static_cast<int>(settings.foxMaxOccluders);
            if (StrataUI::SliderInt("Max Occluder Proxies", &maxOcc, 4, 128)) {
                settings.foxMaxOccluders = static_cast<u32>(maxOcc);
            }
            StrataUI::SliderFloat("Min Occluder Size (m)", &settings.foxMinOccluderSize, 0.5f, 5.0f, "%.2f m");
        }

        if (ImGui::CollapsingHeader("Decima Engine (GPU Two-Pass Hi-Z)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Enable Pass 2 Rescue (Zero Popping)", &settings.decimaEnablePass2);
            ImGui::Checkbox("Use 3D Morton StaticTiles (64 inst/tile)", &settings.decimaUseStaticTiles);
            ImGui::TextDisabled("Nota: GPU Two-Pass Hi-Z completo se conecta en parche p2d.");
        }

        ImGui::Separator();
        if (ImGui::CollapsingHeader("Live Culling Telemetry", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Text("Total Entities:       %u", rStats.totalEntities);
            ImGui::Text("Visible Rendered:     %u", rStats.visibleEntities);
            ImGui::Text("Frustum Culled:       %u", rStats.culledEntities);
            ImGui::Text("Fox CPU Occluded:     %u (Occluders: %u)", stats.foxOcclusionCulled, stats.activeOccluders);
            ImGui::Text("Decima Pass1 Culled:  %u (Rescued P2: %u)", stats.decimaPass1Culled, stats.decimaPass2Rescued);
            ImGui::TextDisabled("Occlusion CPU: %.3f ms | GPU: %.3f ms", stats.cpuTimeMs, stats.gpuTimeMs);
        }

        ImGui::End();
    }
};

} // namespace StrataEngine
