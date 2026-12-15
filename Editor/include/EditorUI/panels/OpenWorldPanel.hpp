#pragma once

#include "Assets/StaticMeshCache.hpp"
#include "Core/PathResolver.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "Renderer/Baking/StrataBake.hpp"
#include "Renderer/OpenWorld/AtmosphereSettings.hpp"
#include "Renderer/OpenWorld/WorldPartition.hpp"

#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

namespace StrataEngine {

class OpenWorldPanel {
public:
    void Render() noexcept {
        if (!ImGui::Begin("Sky & Streaming")) {
            ImGui::End();
            return;
        }

        auto& atmo = Renderer::GetGlobalAtmosphereSettings();
        auto& bake = Renderer::StrataBakeSystem::Get();
        auto& rt   = bake.GetSettings();
        auto& wp   = Renderer::WorldPartitionSystem::Get();
        auto& wps  = wp.GetSettings();

        // 1. Physical Sky Atmosphere (Hillaire 2020-style, 0% RT)
        ImGui::TextColored(ImVec4(0.40f, 0.82f, 1.0f, 1.0f), "Atmosfera Fisica & Ciclo Dia/Noche (0%% RT)");
        ImGui::Checkbox("Cielo Fisico (Rayleigh + Mie + Sol + Estrellas)", &atmo.physicalSkyEnabled);
        StrataUI::SliderFloat("Hora del Dia (h)", &rt.timeOfDayHours, 0.0f, 24.0f, "%.2f h");
        if (ImGui::Button("Amanecer 06:30"))  rt.timeOfDayHours = 6.5f;
        ImGui::SameLine();
        if (ImGui::Button("Mediodia 12:00"))  rt.timeOfDayHours = 12.0f;
        ImGui::SameLine();
        if (ImGui::Button("Golden 17:45"))    rt.timeOfDayHours = 17.75f;
        ImGui::SameLine();
        if (ImGui::Button("Noche 23:00"))     rt.timeOfDayHours = 23.0f;

        ImGui::Checkbox("Ciclo Dia/Noche Automatico", &atmo.autoCycleDayNight);
        if (atmo.autoCycleDayNight) {
            StrataUI::SliderFloat("Velocidad (horas/seg)", &atmo.dayCycleHoursPerSec, 0.05f, 4.0f);
        }
        StrataUI::SliderFloat("Azimuth Solar (deg)", &atmo.sunAzimuthDeg, 0.0f, 360.0f);
        StrataUI::SliderFloat("Intensidad Disco Solar", &atmo.sunDiskIntensity, 0.0f, 20.0f);
        StrataUI::SliderFloat("Estrellas Nocturnas", &atmo.starfieldIntensity, 0.0f, 2.0f);

        ImGui::Separator();

        // 2. Exponential Height Fog + Mie Solar In-Scattering
        ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.45f, 1.0f), "Niebla de Altura + In-Scattering Solar (Mie)");
        ImGui::Checkbox("Habilitar Niebla Atmosferica", &atmo.fogEnabled);
        if (atmo.fogEnabled) {
            StrataUI::SliderFloat("Densidad Niebla", &atmo.fogDensity, 0.0f, 0.05f, "%.4f");
            StrataUI::SliderFloat("Caida por Altura", &atmo.fogHeightFalloff, 0.005f, 0.5f);
            StrataUI::SliderFloat("Distancia Inicial (m)", &atmo.fogStartDistance, 0.0f, 80.0f);
            StrataUI::SliderFloat("Anisotropia Mie (g)", &atmo.fogMieAnisotropy, 0.0f, 0.94f);
            StrataUI::SliderFloat("Fuerza Halo Solar", &atmo.fogInScatterStrength, 0.0f, 2.5f);
        }

        ImGui::Separator();

        // 3. Open-World Spatial World Partition & Per-Cell .sbake Bricks
        ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.55f, 1.0f), "World Grid Streaming (.sbake Bricks)");
        ImGui::Checkbox("Enable World Grid Streaming", &wps.enabled);
        StrataUI::SliderFloat("Tamano de Celda (m)", &wps.cellSize, 16.0f, 256.0f, "%.0f m");
        StrataUI::SliderInt("Radio Streaming (celdas)", &wps.streamRadiusCells, 1, 6);
        ImGui::Checkbox("Streaming Automatico de Bricks .sbake", &wps.streamBakeBricks);
        ImGui::SameLine();
        ImGui::Checkbox("Culling por Celda", &wps.cullOutOfRangeCells);

        const auto camCell = wp.GetCameraCell();
        ImGui::Text("Celda Camara: (%d, %d) | Celdas Activas: %u | Entidades: %u vis / %u culled",
                    camCell.x, camCell.z, wp.GetLoadedCellCount(),
                    wp.GetStreamedEntitiesCount(), wp.GetCulledEntitiesCount());

        if (wp.HasActiveBrick()) {
            const auto bc = wp.GetActiveBrickCell();
            ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f), "Brick GI Activo en VRAM: (%d, %d)", bc.x, bc.z);
        }

        // Mini-grid visualization of loaded cells around camera
        const ImVec2 gridOrigin = ImGui::GetCursorScreenPos();
        constexpr f32 kCellPx = 20.0f;
        constexpr int kHalfView = 3; // 7x7 minimap
        const f32 mapSize = kCellPx * (kHalfView * 2 + 1);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const auto& cellMap = wp.GetCells();

        for (int dz = -kHalfView; dz <= kHalfView; ++dz) {
            for (int dx = -kHalfView; dx <= kHalfView; ++dx) {
                Renderer::WorldCellCoord cc{ camCell.x + dx, camCell.z + dz };
                ImVec2 p0(gridOrigin.x + (dx + kHalfView) * kCellPx, gridOrigin.y + (dz + kHalfView) * kCellPx);
                ImVec2 p1(p0.x + kCellPx - 2.0f, p0.y + kCellPx - 2.0f);

                ImU32 fill = IM_COL32(34, 38, 46, 255);
                if (auto it = cellMap.find(cc); it != cellMap.end()) {
                    if (it->second.hasBakedBrick) fill = IM_COL32(45, 165, 95, 255);
                    else if (it->second.loaded)   fill = IM_COL32(55, 105, 175, 255);
                    else                          fill = IM_COL32(90, 55, 55, 255);
                }
                if (dx == 0 && dz == 0) {
                    dl->AddRectFilled(p0, p1, fill, 2.0f);
                    dl->AddRect(p0, p1, IM_COL32(255, 220, 70, 255), 2.0f, 0, 2.0f);
                } else {
                    dl->AddRectFilled(p0, p1, fill, 2.0f);
                }
            }
        }
        ImGui::Dummy(ImVec2(mapSize, mapSize + 4.0f));
        ImGui::TextDisabled("Amarillo: Camara | Verde: Brick .sbake | Azul: Cargada | Rojo: Fuera de rango");

        ImGui::Spacing();
        if (ImGui::Button("Bake Brick de Celda Actual")) {
            if (auto* reg = EditorContext::GetRegistry()) {
                if (wp.BakeCellBrick(reg, camCell)) {
                    ConsolePanel::LogInfo("[WorldPartition] Brick .sbake horneado para celda (" +
                        std::to_string(camCell.x) + ", " + std::to_string(camCell.z) + ").");
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Spawn Open-World Test Vista")) {
            SpawnOpenWorldTestVista();
        }

        ImGui::End();
    }

private:
    static void SpawnOpenWorldTestVista() {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;

        EditorContext::PushUndoSnapshot();

        auto makeBox = [&](const std::string& name, const std::string& tagName, Vec3 pos, Vec3 scale, Vec3 albedo,
                           f32 metallic = 0.05f, f32 roughness = 0.65f, Vec3 emissive = Vec3::Zero(), f32 emInt = 0.0f) {
            auto e = reg->create();
            auto& tg = reg->emplace<TagComponent>(e);
            tg.name = name; tg.tag = tagName;
            auto& tr = reg->emplace<TransformComponent>(e);
            tr.position = pos; tr.scale = scale; tr.shadowCacheDirty = true;
            auto& mat = reg->emplace<MaterialComponent>(e);
            mat.albedo = albedo; mat.metallic = metallic; mat.roughness = roughness;
            mat.emissive = emissive; mat.emissiveIntensity = emInt;
            auto& rb = reg->emplace<RigidBodyComponent>(e);
            rb.isStatic = true;
            auto& col = reg->emplace<ColliderComponent>(e);
            col.boxSize = Vec3::One();
            return e;
        };

        // Broad sunlit open-world terrain base
        makeBox("OW_Terrain_Base", "Terrain", Vec3(0.0f, -0.5f, 0.0f), Vec3(180.0f, 1.0f, 180.0f), Vec3(0.36f, 0.42f, 0.30f), 0.0f, 0.90f);

        // Architectural colonnade / sanctuary pillars for strong indirect bounce & shadow play
        for (int i = -3; i <= 3; ++i) {
            const f32 z = static_cast<f32>(i) * 5.0f;
            makeBox("OW_Pillar_L_" + std::to_string(i), "Static", Vec3(-6.0f, 3.0f, z), Vec3(1.1f, 6.0f, 1.1f), Vec3(0.84f, 0.78f, 0.68f), 0.02f, 0.72f);
            makeBox("OW_Pillar_R_" + std::to_string(i), "Static", Vec3( 6.0f, 3.0f, z), Vec3(1.1f, 6.0f, 1.1f), Vec3(0.84f, 0.78f, 0.68f), 0.02f, 0.72f);
        }
        // Roof lintels (creates shadowed interior bounce corridor for Path-Traced GI!)
        makeBox("OW_Sanctuary_Roof", "Static", Vec3(0.0f, 6.3f, 0.0f), Vec3(14.5f, 0.7f, 32.0f), Vec3(0.75f, 0.55f, 0.42f), 0.05f, 0.80f);
        // Colored bounce wall (red terracotta -> produces visible warm bounce light in StrataBake!)
        makeBox("OW_Terracotta_Wall", "Static", Vec3(-9.5f, 3.0f, 0.0f), Vec3(0.8f, 6.0f, 22.0f), Vec3(0.88f, 0.22f, 0.14f), 0.0f, 0.85f);
        // Reflective chrome monolith (shows analytic sky specular + bent-normal specular occlusion!)
        makeBox("OW_Chrome_Monolith", "Static", Vec3(0.0f, 2.2f, -4.0f), Vec3(1.6f, 4.4f, 1.6f), Vec3(0.95f, 0.96f, 0.98f), 0.96f, 0.12f);
        // Emissive crystal lantern (contributes real indirect bounce light inside the Path Tracer!)
        makeBox("OW_Emissive_Crystal", "Static", Vec3(3.2f, 1.4f, 2.0f), Vec3(0.7f, 2.2f, 0.7f), Vec3(0.25f, 0.85f, 1.0f), 0.1f, 0.2f, Vec3(0.15f, 0.85f, 1.0f), 8.0f);

        // Distant mountain / monolith silhouettes across neighboring World Partition cells (for Height Fog + Streaming!)
        makeBox("OW_Distant_Spire_N", "Static", Vec3( 22.0f, 14.0f, -75.0f), Vec3(14.0f, 28.0f, 14.0f), Vec3(0.42f, 0.44f, 0.48f), 0.05f, 0.85f);
        makeBox("OW_Distant_Spire_W", "Static", Vec3(-72.0f, 11.0f, -48.0f), Vec3(18.0f, 22.0f, 16.0f), Vec3(0.45f, 0.42f, 0.39f), 0.05f, 0.85f);
        makeBox("OW_Distant_Arch_E",  "Static", Vec3( 78.0f,  9.0f,  25.0f), Vec3(12.0f, 18.0f, 12.0f), Vec3(0.50f, 0.46f, 0.42f), 0.05f, 0.85f);

        // Sun Directional Light
        auto sun = reg->create();
        auto& stg = reg->emplace<TagComponent>(sun);
        stg.name = "OW_Directional_Sun"; stg.tag = "Light";
        auto& str = reg->emplace<TransformComponent>(sun);
        str.position = Vec3(0.0f, 20.0f, 0.0f);
        str.rotation = Vec3(-0.75f, 0.55f, 0.0f);
        auto& sl = reg->emplace<LightComponent>(sun);
        sl.type = LightComponent::Type::Directional;
        sl.color = Vec3(1.0f, 0.94f, 0.84f);
        sl.intensity = 3.2f;
        sl.castShadow = true;

        auto& wp = Renderer::WorldPartitionSystem::Get();
        wp.GetSettings().enabled = true;
        auto& atmo = Renderer::GetGlobalAtmosphereSettings();
        atmo.physicalSkyEnabled = true;
        atmo.fogEnabled = true;

        ConsolePanel::LogInfo("[OpenWorld] Vista de prueba creada! Pulsa 'Bake Path-Traced GI Ahora' o 'Bake Brick de Celda Actual' para ver rebote PT + Atmosfera + Niebla.");
    }
};

} // namespace StrataEngine
