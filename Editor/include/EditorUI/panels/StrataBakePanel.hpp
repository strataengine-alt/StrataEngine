#pragma once

#include "Assets/StaticMeshCache.hpp"
#include "Core/PathResolver.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "Renderer/Baking/StrataBake.hpp"

#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <cstdio>
#include <filesystem>
#include <string>

namespace StrataEngine {

class StrataBakePanel {
public:
    void Render() noexcept {
        if (!ImGui::Begin("StrataBake (GI Baker)")) {
            ImGui::End();
            return;
        }

        auto& bake = Renderer::StrataBakeSystem::Get();
        auto& cfg  = bake.GetConfig();
        auto& rt   = bake.GetSettings();
        const auto& st = bake.GetStats();

        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "Offline Path-Traced GI & Open-World Probe Relighting");
        ImGui::TextDisabled("0%% RT en tiempo real | SH L1 + Sky Visibility + Chebyshev + Bent Normals");
        ImGui::Separator();

        // Bake quality presets
        ImGui::TextUnformatted("Presets de Bake:");
        if (ImGui::Button("Rapido (6x4x6, 48 spp)")) {
            cfg.gridX = 6; cfg.gridY = 4; cfg.gridZ = 6; cfg.samplesPerProbe = 48; cfg.maxBounces = 2;
        }
        ImGui::SameLine();
        if (ImGui::Button("Medio (10x6x10, 96 spp)")) {
            cfg.gridX = 10; cfg.gridY = 6; cfg.gridZ = 10; cfg.samplesPerProbe = 96; cfg.maxBounces = 3;
        }
        ImGui::SameLine();
        if (ImGui::Button("Alto (14x8x14, 192 spp)")) {
            cfg.gridX = 14; cfg.gridY = 8; cfg.gridZ = 14; cfg.samplesPerProbe = 192; cfg.maxBounces = 3;
        }

        int dims[3] = { static_cast<int>(cfg.gridX), static_cast<int>(cfg.gridY), static_cast<int>(cfg.gridZ) };
        if (ImGui::DragInt3("Grid Probes (X,Y,Z)", dims, 1, 2, 32)) {
            cfg.gridX = static_cast<u32>(std::clamp(dims[0], 2, 32));
            cfg.gridY = static_cast<u32>(std::clamp(dims[1], 2, 24));
            cfg.gridZ = static_cast<u32>(std::clamp(dims[2], 2, 32));
        }

        int spp = static_cast<int>(cfg.samplesPerProbe);
        if (StrataUI::SliderInt("Samples / Probe", &spp, 16, 512)) {
            cfg.samplesPerProbe = static_cast<u32>(spp);
        }
        int bounces = static_cast<int>(cfg.maxBounces);
        if (StrataUI::SliderInt("Max Bounces (Path Tracing)", &bounces, 1, 5)) {
            cfg.maxBounces = static_cast<u32>(bounces);
        }
        ImGui::Checkbox("Auto-Fit Bounds de Escena", &cfg.autoFitBounds);
        if (cfg.autoFitBounds) {
            ImGui::DragFloat("Padding (m)", &cfg.boundsPadding, 0.25f, 0.5f, 20.0f);
        } else {
            ImGui::DragFloat3("Bounds Min", &cfg.customBoundsMin.x, 0.5f);
            ImGui::DragFloat3("Bounds Max", &cfg.customBoundsMax.x, 0.5f);
        }

        ImGui::Spacing();
        const bool baking = bake.IsBaking();
        if (baking) ImGui::BeginDisabled();
        if (ImGui::Button("Bake Path-Traced GI Ahora", ImVec2(-1.0f, 30.0f))) {
            if (auto* reg = EditorContext::GetRegistry()) {
                auto resolver = [](const MeshComponent& mc, Renderer::BakeMeshInput& out) -> bool {
                    if (mc.sourcePath.empty()) return false;
                    const std::string p = std::filesystem::exists(mc.sourcePath)
                        ? mc.sourcePath
                        : Core::PathResolver::Resolve(mc.sourcePath);
                    const Assets::SceneAsset* scene = nullptr;
                    i32 meshIdx = mc.meshIndex;
                    if (p.size() >= 11 && p.compare(p.size() - 11, 11, ".smesh.json") == 0) {
                        StaticMeshAsset sm{};
                        if (!LoadStaticMeshFromFile(p, sm)) return false;
                        scene = Assets::StaticMeshCache::Get().GetOrLoadScene(sm.sourceModelPath);
                        meshIdx = sm.meshIndex;
                    } else {
                        scene = Assets::StaticMeshCache::Get().GetOrLoadScene(p);
                    }
                    if (!scene || scene->meshes.empty()) return false;
                    if (meshIdx < 0 || static_cast<size_t>(meshIdx) >= scene->meshes.size()) meshIdx = 0;
                    const auto& ma = scene->meshes[static_cast<size_t>(meshIdx)];
                    out.positions.reserve(ma.vertices.size());
                    for (const auto& v : ma.vertices) out.positions.push_back(v.position);
                    out.indices = ma.indices;
                    return !out.positions.empty() && !out.indices.empty();
                };

                if (bake.BakeScene(reg, resolver)) {
                    const auto& res = bake.GetStats();
                    char buf[192]{};
                    std::snprintf(buf, sizeof(buf), "[StrataBake] Bake PT completado en %.1f ms | %u probes | %u tris | %llu rayos",
                                  res.durationMs, res.totalProbes, res.totalTriangles, static_cast<unsigned long long>(res.totalRays));
                    ConsolePanel::LogInfo(buf);
                }
            }
        }
        if (baking) ImGui::EndDisabled();

        if (st.hasBakedData) {
            ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f),
                "Activo en VRAM: %u probes | %u tris | %.1f ms (%llu rayos)",
                st.totalProbes, st.totalTriangles, st.durationMs, static_cast<unsigned long long>(st.totalRays));
        } else {
            ImGui::TextDisabled("Sin datos bakeados aun (pulsa 'Bake Path-Traced GI Ahora').");
        }

        ImGui::Separator();
        ImGui::TextUnformatted("Relighting en Tiempo Real (Mundos Abiertos sin RT)");
        ImGui::Checkbox("Habilitar GI Bakeado", &rt.enabled);
        ImGui::SameLine();
        ImGui::Checkbox("Chebyshev Anti-Leak", &rt.chebyshevAntiLeak);
        ImGui::Checkbox("Relighting Dinamico Dia / Noche", &rt.enableTimeOfDayRelight);
        if (rt.enableTimeOfDayRelight) {
            StrataUI::SliderFloat("Hora del Dia (h)", &rt.timeOfDayHours, 0.0f, 24.0f, "%.2f h");
            if (ImGui::Button("Amanecer"))  rt.timeOfDayHours = 6.5f;
            ImGui::SameLine();
            if (ImGui::Button("Mediodia"))  rt.timeOfDayHours = 12.0f;
            ImGui::SameLine();
            if (ImGui::Button("Atardecer")) rt.timeOfDayHours = 17.6f;
            ImGui::SameLine();
            if (ImGui::Button("Noche"))     rt.timeOfDayHours = 23.0f;
        }

        StrataUI::SliderFloat("Indirect Bounce", &rt.indirectIntensity, 0.0f, 3.0f);
        StrataUI::SliderFloat("Sky Relight", &rt.skyRelightIntensity, 0.0f, 2.5f);
        StrataUI::SliderFloat("Sun Bounce Transfer", &rt.sunBounceIntensity, 0.0f, 2.5f);
        StrataUI::SliderFloat("Bent-Normal Spec Occ", &rt.specularOcclusion, 0.0f, 1.0f);

        ImGui::Separator();
        const std::string defaultBakePath = (Core::PathResolver::GetContentDir() / "Baked" / "scene_gi.sbake").generic_string();
        if (ImGui::Button("Guardar .sbake")) {
            if (bake.SaveToFile(defaultBakePath)) {
                ConsolePanel::LogInfo("[StrataBake] Guardado: " + defaultBakePath);
            } else {
                ConsolePanel::LogWarning("[StrataBake] No hay datos bakeados para guardar.");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cargar .sbake")) {
            if (bake.LoadFromFile(defaultBakePath)) {
                ConsolePanel::LogInfo("[StrataBake] Cargado en VRAM: " + defaultBakePath);
            } else {
                ConsolePanel::LogWarning("[StrataBake] No se encontro: " + defaultBakePath);
            }
        }

        ImGui::End();
    }
};

} // namespace StrataEngine
