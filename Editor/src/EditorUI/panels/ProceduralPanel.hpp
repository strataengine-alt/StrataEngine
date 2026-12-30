#pragma once

#include "Core/ECS.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "Procedural/ProceduralTerrainAndPCG.hpp"
#include "Procedural/StrataOceanSystem.hpp"

#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <string>
#include <vector>

namespace StrataEngine {

inline Procedural::TerrainConfig& GetGlobalTerrainConfig() noexcept {
    static Procedural::TerrainConfig s_cfg{};
    return s_cfg;
}

inline Procedural::PCGConfig& GetGlobalPCGConfig() noexcept {
    static Procedural::PCGConfig s_cfg{};
    return s_cfg;
}

class ProceduralPanel {
public:
    void Render() noexcept {
        if (!ImGui::Begin("Terrain & Scatter")) {
            ImGui::End();
            return;
        }

        auto& terrainCfg_ = GetGlobalTerrainConfig();
        auto& pcgCfg_     = GetGlobalPCGConfig();

        ImGui::TextUnformatted("Fox-Strata v7 â€” Terreno Procedural (fBm)");
        ImGui::Separator();

        int res = static_cast<int>(terrainCfg_.gridResolution);
        if (StrataUI::SliderInt("Resolution", &res, 16, 96)) {
            terrainCfg_.gridResolution = static_cast<u32>(res);
        }
        ImGui::DragFloat("World Size (m)", &terrainCfg_.worldSize, 0.5f, 8.0f, 80.0f);
        ImGui::DragFloat("Height Scale", &terrainCfg_.heightScale, 0.1f, 0.2f, 12.0f);
        StrataUI::SliderFloat("Noise Frequency", &terrainCfg_.noiseFrequency, 0.04f, 0.60f);
        int tSeed = static_cast<int>(terrainCfg_.seed);
        if (ImGui::InputInt("Terrain Seed", &tSeed)) {
            terrainCfg_.seed = static_cast<u32>(std::max(1, tSeed));
        }

        if (ImGui::Button("Generate Procedural Terrain")) {
            if (auto* reg = EditorContext::GetRegistry()) {
                EditorContext::PushUndoSnapshot();
                ClearByTag(*reg, "Terrain");
                auto e = Procedural::BuildProceduralTerrainEntity(*reg, terrainCfg_);
                EditorContext::SetSelectedEntity(e);
                ConsolePanel::LogInfo("[PCG] Terreno procedural generado (" +
                                      std::to_string(terrainCfg_.gridResolution) + "x" +
                                      std::to_string(terrainCfg_.gridResolution) + ").");
            }
        }

        ImGui::Spacing();
        ImGui::TextUnformatted("PCG Graph â€” Surface Sampler + Poisson Pruning");
        ImGui::Separator();

        int samples = static_cast<int>(pcgCfg_.candidateSamples);
        if (StrataUI::SliderInt("Candidate Samples", &samples, 20, 500)) {
            pcgCfg_.candidateSamples = static_cast<u32>(samples);
        }
        StrataUI::SliderFloat("Min Spacing (Poisson)", &pcgCfg_.minSpacing, 0.5f, 5.0f);
        ImGui::DragFloat("Min Altitude", &pcgCfg_.minAltitude, 0.05f, -5.0f, 10.0f);
        ImGui::DragFloat("Max Altitude", &pcgCfg_.maxAltitude, 0.05f, -5.0f, 15.0f);
        StrataUI::SliderFloat("Max Slope (deg)", &pcgCfg_.maxSlopeDeg, 5.0f, 75.0f);
        int pSeed = static_cast<int>(pcgCfg_.seed);
        if (ImGui::InputInt("PCG Seed", &pSeed)) {
            pcgCfg_.seed = static_cast<u32>(std::max(1, pSeed));
        }

        if (ImGui::Button("Run PCG Biome Scatter")) {
            if (auto* reg = EditorContext::GetRegistry()) {
                EditorContext::PushUndoSnapshot();
                ClearByTag(*reg, "PCG");
                const auto& ocean = Procedural::StrataOceanSystem::Get();
                const bool hasOcean = (ocean.oceanEntity != entt::null && reg->valid(ocean.oceanEntity));
                u32 count = Procedural::ScatterPCGBiome(*reg, terrainCfg_, pcgCfg_, hasOcean, ocean.config.waterLevelY);
                lastSpawnedCount_ = count;
                ConsolePanel::LogInfo("[PCG] Bioma generado: " + std::to_string(count) + " instancias (Poisson Pruning" +
                                      (hasOcean ? " + Ocean Shoreline Aware)." : ")."));
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear PCG Props")) {
            if (auto* reg = EditorContext::GetRegistry()) {
                EditorContext::PushUndoSnapshot();
                ClearByTag(*reg, "PCG");
                lastSpawnedCount_ = 0;
                ConsolePanel::LogInfo("[PCG] Props procedurales eliminados.");
            }
        }

        ImGui::TextDisabled("Ultimas instancias PCG generadas: %u", lastSpawnedCount_);

        // Mathematical Spectral Ocean (Tessendorf / JONSWAP + 16-Wave Gerstner + Buoyancy)
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.30f, 0.85f, 1.0f, 1.0f), "Mathematical Ocean (JONSWAP + 16-Wave Gerstner)");
        {
            auto& ocean = Procedural::StrataOceanSystem::Get();
            auto& ocfg  = ocean.config;

            if (ImGui::SmallButton("Calm Tropical")) { ocean.ApplyPreset(0); }
            ImGui::SameLine();
            if (ImGui::SmallButton("Open Ocean"))    { ocean.ApplyPreset(1); }
            ImGui::SameLine();
            if (ImGui::SmallButton("Stormy Gale"))   { ocean.ApplyPreset(2); }
            ImGui::SameLine();
            if (ImGui::SmallButton("Tsunami Swell")) { ocean.ApplyPreset(3); }

            int oRes = static_cast<int>(ocfg.gridResolution);
            if (StrataUI::SliderInt("Ocean Resolution", &oRes, 24, 96)) {
                ocfg.gridResolution = static_cast<u32>(oRes);
            }
            ImGui::DragFloat("Ocean Size (m)", &ocfg.worldSize, 1.0f, 16.0f, 160.0f);
            ImGui::DragFloat("Water Level Y", &ocfg.waterLevelY, 0.1f, -20.0f, 20.0f);

            bool specDirty = false;
            specDirty |= StrataUI::SliderFloat("Wind Speed (m/s)", &ocfg.windSpeed, 2.0f, 32.0f);
            specDirty |= StrataUI::SliderFloat("Wind Direction (deg)", &ocfg.windDirectionDeg, 0.0f, 360.0f);
            specDirty |= StrataUI::SliderFloat("Choppiness (Gerstner Q)", &ocfg.choppiness, 0.0f, 0.96f);
            specDirty |= StrataUI::SliderFloat("Wave Amplitude", &ocfg.amplitudeScale, 0.1f, 3.0f);
            StrataUI::SliderFloat("Wave Time Scale", &ocfg.timeScale, 0.1f, 3.0f);
            if (specDirty) ocean.RebuildSpectrum();

            ImGui::Checkbox("Animate Waves", &ocfg.animateInEditor);
            ImGui::SameLine();
            ImGui::Checkbox("Buoyancy Physics", &ocfg.enableBuoyancy);

            if (ImGui::Button("Spawn / Rebuild Ocean")) {
                if (auto* reg = EditorContext::GetRegistry()) {
                    EditorContext::PushUndoSnapshot();
                    ClearByTag(*reg, "Ocean");
                    auto e = ocean.SpawnOrRebuildOcean(*reg);
                    EditorContext::SetSelectedEntity(e);
                    ConsolePanel::LogInfo("[StrataOcean] Mathematical Ocean spawned (" +
                        std::to_string(ocfg.gridResolution) + "x" + std::to_string(ocfg.gridResolution) +
                        ", 16 JONSWAP/Gerstner waves).");
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("+ Buoyant Crate")) {
                if (auto* reg = EditorContext::GetRegistry()) {
                    auto e = ocean.SpawnBuoyantProp(*reg, 0.0f, 0.0f);
                    EditorContext::SetSelectedEntity(e);
                    ConsolePanel::LogInfo("[StrataOcean] Spawned Buoyant_Crate (tag='Buoyant').");
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Remove Ocean")) {
                if (auto* reg = EditorContext::GetRegistry()) {
                    ocean.DestroyOceanEntity(*reg);
                    ClearByTag(*reg, "Ocean");
                    ConsolePanel::LogInfo("[StrataOcean] Ocean removed.");
                }
            }
        }

        ImGui::End();
    }

private:
    static void ClearByTag(entt::registry& reg, const std::string& targetTag) {
        std::vector<entt::entity> toDestroy;
        for (auto [e, tag] : reg.view<TagComponent>().each()) {
            if (tag.tag == targetTag) toDestroy.push_back(e);
        }
        for (auto e : toDestroy) {
            if (reg.valid(e)) reg.destroy(e);
        }
    }

    u32 lastSpawnedCount_ = 0;
};

} // namespace StrataEngine
