#pragma once

#include "Core/PathResolver.hpp"
#include "Renderer/Baking/StrataBake.hpp"
#include "Renderer/OpenWorld/AtmosphereSettings.hpp"
#include "Renderer/OpenWorld/WorldPartition.hpp"
#include "Renderer/SceneRenderer.hpp"

#include <nlohmann/json.hpp>
#include <filesystem>
#include <string>

namespace StrataEngine::Renderer {

// Serializes all Renderer / Atmosphere / WorldPartition / StrataBake / Viewport Lighting & GI settings
// into root["sceneSettings"] so both Editor and Standalone Runtime reproduce the exact visual state.
inline void SerializeRendererSceneSettings(
    nlohmann::json& sceneSettings,
    const SceneRenderer* renderer,
    const std::string& sceneFilePath = "")
{
    if (!sceneSettings.is_object()) {
        sceneSettings = nlohmann::json::object();
    }

    // 1. Open World Atmosphere & Height Fog
    {
        const auto& atmo = GetGlobalAtmosphereSettings();
        sceneSettings["atmosphere"] = {
            {"physicalSkyEnabled",   atmo.physicalSkyEnabled},
            {"sunDiskIntensity",     atmo.sunDiskIntensity},
            {"starfieldIntensity",   atmo.starfieldIntensity},
            {"sunAzimuthDeg",        atmo.sunAzimuthDeg},
            {"autoCycleDayNight",    atmo.autoCycleDayNight},
            {"dayCycleHoursPerSec",  atmo.dayCycleHoursPerSec},
            {"fogEnabled",           atmo.fogEnabled},
            {"fogDensity",           atmo.fogDensity},
            {"fogHeightFalloff",     atmo.fogHeightFalloff},
            {"fogStartDistance",     atmo.fogStartDistance},
            {"fogMieAnisotropy",     atmo.fogMieAnisotropy},
            {"fogInScatterStrength", atmo.fogInScatterStrength}
        };
    }

    // 2. World Partition & Open-World Streaming
    {
        const auto& wps = WorldPartitionSystem::Get().GetSettings();
        sceneSettings["worldPartition"] = {
            {"enabled",             wps.enabled},
            {"cellSize",            wps.cellSize},
            {"streamRadiusCells",   wps.streamRadiusCells},
            {"streamBakeBricks",    wps.streamBakeBricks},
            {"cullOutOfRangeCells", wps.cullOutOfRangeCells}
        };
    }

    // 3. StrataBake (Offline Path-Traced GI config, runtime relighting & companion .sbake volume)
    {
        auto& bake = StrataBakeSystem::Get();
        const auto& cfg = bake.GetConfig();
        const auto& rt  = bake.GetSettings();

        std::string savedBakePath;
        if (bake.GetStats().hasBakedData && !sceneFilePath.empty()) {
            namespace fs = std::filesystem;
            fs::path sp(sceneFilePath);
            std::string stem = sp.filename().string();
            const std::string suffix = ".strata.json";
            if (stem.size() > suffix.size() && stem.compare(stem.size() - suffix.size(), suffix.size(), suffix) == 0) {
                stem = stem.substr(0, stem.size() - suffix.size());
            } else {
                stem = sp.stem().string();
            }
            fs::path bakeFile = sp.parent_path() / (stem + ".sbake");
            if (bake.SaveToFile(bakeFile.string())) {
                savedBakePath = bakeFile.generic_string();
            }
        }

        sceneSettings["strataBake"] = {
            {"config", {
                {"gridX",           cfg.gridX},
                {"gridY",           cfg.gridY},
                {"gridZ",           cfg.gridZ},
                {"samplesPerProbe", cfg.samplesPerProbe},
                {"maxBounces",      cfg.maxBounces},
                {"boundsPadding",   cfg.boundsPadding},
                {"autoFitBounds",   cfg.autoFitBounds},
                {"customBoundsMin", { cfg.customBoundsMin.x, cfg.customBoundsMin.y, cfg.customBoundsMin.z }},
                {"customBoundsMax", { cfg.customBoundsMax.x, cfg.customBoundsMax.y, cfg.customBoundsMax.z }},
                {"sunDirection",    { cfg.sunDirection.x,    cfg.sunDirection.y,    cfg.sunDirection.z }},
                {"sunColor",        { cfg.sunColor.x,        cfg.sunColor.y,        cfg.sunColor.z }},
                {"sunIntensity",    cfg.sunIntensity},
                {"skyColor",        { cfg.skyColor.x,        cfg.skyColor.y,        cfg.skyColor.z }}
            }},
            {"runtime", {
                {"enabled",                rt.enabled},
                {"indirectIntensity",      rt.indirectIntensity},
                {"skyRelightIntensity",    rt.skyRelightIntensity},
                {"sunBounceIntensity",     rt.sunBounceIntensity},
                {"specularOcclusion",      rt.specularOcclusion},
                {"chebyshevAntiLeak",      rt.chebyshevAntiLeak},
                {"enableTimeOfDayRelight", rt.enableTimeOfDayRelight},
                {"timeOfDayHours",         rt.timeOfDayHours}
            }},
            {"bakeFilePath", savedBakePath}
        };
    }

    // 4. Viewport SceneRenderer GI & Lighting Popup settings
    if (renderer) {
        sceneSettings["renderer"] = {
            {"strataGiEnabled",            renderer->strataGiEnabled},
            {"strataGi15HzBayer",          renderer->strataGi15HzBayer},
            {"strataGiDebugOnly",          renderer->strataGiDebugOnly},
            {"strataGiIntensity",          renderer->strataGiIntensity},
            {"strataGiRadius",             renderer->strataGiRadius},
            {"useDifferentialShadowCache", renderer->useDifferentialShadowCache},
            {"useClusteredLighting",       renderer->useClusteredLighting},
            {"shadowsEnabled",             renderer->shadowsEnabled},
            {"lightDir",                   { renderer->lightDir.x, renderer->lightDir.y, renderer->lightDir.z }},
            {"lightDiffuse",               renderer->lightDiffuse},
            {"lightAmbient",               renderer->lightAmbient},
            {"globalRainWetness",          renderer->globalRainWetness}
        };
    }
}

inline void DeserializeRendererSceneSettings(
    const nlohmann::json& sceneSettings,
    SceneRenderer* renderer,
    const std::string& sceneFilePath = "")
{
    if (!sceneSettings.is_object()) {
        if (renderer) renderer->InvalidateStaticShadowCache();
        return;
    }

    if (sceneSettings.contains("atmosphere") && sceneSettings["atmosphere"].is_object()) {
        const auto& j = sceneSettings["atmosphere"];
        auto& atmo = GetGlobalAtmosphereSettings();
        atmo.physicalSkyEnabled   = j.value("physicalSkyEnabled",   atmo.physicalSkyEnabled);
        atmo.sunDiskIntensity     = j.value("sunDiskIntensity",     atmo.sunDiskIntensity);
        atmo.starfieldIntensity   = j.value("starfieldIntensity",   atmo.starfieldIntensity);
        atmo.sunAzimuthDeg        = j.value("sunAzimuthDeg",        atmo.sunAzimuthDeg);
        atmo.autoCycleDayNight    = j.value("autoCycleDayNight",    atmo.autoCycleDayNight);
        atmo.dayCycleHoursPerSec  = j.value("dayCycleHoursPerSec",  atmo.dayCycleHoursPerSec);
        atmo.fogEnabled           = j.value("fogEnabled",           atmo.fogEnabled);
        atmo.fogDensity           = j.value("fogDensity",           atmo.fogDensity);
        atmo.fogHeightFalloff     = j.value("fogHeightFalloff",     atmo.fogHeightFalloff);
        atmo.fogStartDistance     = j.value("fogStartDistance",     atmo.fogStartDistance);
        atmo.fogMieAnisotropy     = j.value("fogMieAnisotropy",     atmo.fogMieAnisotropy);
        atmo.fogInScatterStrength = j.value("fogInScatterStrength", atmo.fogInScatterStrength);
    }

    if (sceneSettings.contains("worldPartition") && sceneSettings["worldPartition"].is_object()) {
        const auto& j = sceneSettings["worldPartition"];
        auto& wps = WorldPartitionSystem::Get().GetSettings();
        wps.enabled             = j.value("enabled",             wps.enabled);
        wps.cellSize            = j.value("cellSize",            wps.cellSize);
        wps.streamRadiusCells   = j.value("streamRadiusCells",   wps.streamRadiusCells);
        wps.streamBakeBricks    = j.value("streamBakeBricks",    wps.streamBakeBricks);
        wps.cullOutOfRangeCells = j.value("cullOutOfRangeCells", wps.cullOutOfRangeCells);
    }

    if (sceneSettings.contains("strataBake") && sceneSettings["strataBake"].is_object()) {
        const auto& j = sceneSettings["strataBake"];
        auto& bake = StrataBakeSystem::Get();
        if (j.contains("config") && j["config"].is_object()) {
            const auto& c = j["config"];
            auto& cfg = bake.GetConfig();
            cfg.gridX           = c.value("gridX",           cfg.gridX);
            cfg.gridY           = c.value("gridY",           cfg.gridY);
            cfg.gridZ           = c.value("gridZ",           cfg.gridZ);
            cfg.samplesPerProbe = c.value("samplesPerProbe", cfg.samplesPerProbe);
            cfg.maxBounces      = c.value("maxBounces",      cfg.maxBounces);
            cfg.boundsPadding   = c.value("boundsPadding",   cfg.boundsPadding);
            cfg.autoFitBounds   = c.value("autoFitBounds",   cfg.autoFitBounds);
            if (c.contains("customBoundsMin") && c["customBoundsMin"].size() == 3) {
                cfg.customBoundsMin = Vec3(c["customBoundsMin"][0], c["customBoundsMin"][1], c["customBoundsMin"][2]);
            }
            if (c.contains("customBoundsMax") && c["customBoundsMax"].size() == 3) {
                cfg.customBoundsMax = Vec3(c["customBoundsMax"][0], c["customBoundsMax"][1], c["customBoundsMax"][2]);
            }
            if (c.contains("sunDirection") && c["sunDirection"].size() == 3) {
                cfg.sunDirection = Vec3(c["sunDirection"][0], c["sunDirection"][1], c["sunDirection"][2]);
            }
            if (c.contains("sunColor") && c["sunColor"].size() == 3) {
                cfg.sunColor = Vec3(c["sunColor"][0], c["sunColor"][1], c["sunColor"][2]);
            }
            cfg.sunIntensity = c.value("sunIntensity", cfg.sunIntensity);
            if (c.contains("skyColor") && c["skyColor"].size() == 3) {
                cfg.skyColor = Vec3(c["skyColor"][0], c["skyColor"][1], c["skyColor"][2]);
            }
        }
        if (j.contains("runtime") && j["runtime"].is_object()) {
            const auto& r = j["runtime"];
            auto& rt = bake.GetSettings();
            rt.enabled                = r.value("enabled",                rt.enabled);
            rt.indirectIntensity      = r.value("indirectIntensity",      rt.indirectIntensity);
            rt.skyRelightIntensity    = r.value("skyRelightIntensity",    rt.skyRelightIntensity);
            rt.sunBounceIntensity     = r.value("sunBounceIntensity",     rt.sunBounceIntensity);
            rt.specularOcclusion      = r.value("specularOcclusion",      rt.specularOcclusion);
            rt.chebyshevAntiLeak      = r.value("chebyshevAntiLeak",      rt.chebyshevAntiLeak);
            rt.enableTimeOfDayRelight = r.value("enableTimeOfDayRelight", rt.enableTimeOfDayRelight);
            rt.timeOfDayHours         = r.value("timeOfDayHours",         rt.timeOfDayHours);
        }

        const std::string bakeFile = j.value("bakeFilePath", std::string(""));
        if (!bakeFile.empty()) {
            namespace fs = std::filesystem;
            std::error_code ec;
            std::string resolvedBake = bakeFile;
            if (!fs::exists(fs::path(resolvedBake), ec)) {
                resolvedBake = Core::PathResolver::Resolve(bakeFile);
            }
            if (!fs::exists(fs::path(resolvedBake), ec) && !sceneFilePath.empty()) {
                fs::path sibling = fs::path(sceneFilePath).parent_path() / fs::path(bakeFile).filename();
                if (fs::exists(sibling, ec)) resolvedBake = sibling.string();
            }
            if (fs::exists(fs::path(resolvedBake), ec)) {
                (void)bake.LoadFromFile(resolvedBake);
            }
        }
    }

    if (renderer && sceneSettings.contains("renderer") && sceneSettings["renderer"].is_object()) {
        const auto& j = sceneSettings["renderer"];
        renderer->strataGiEnabled            = j.value("strataGiEnabled",            renderer->strataGiEnabled);
        renderer->strataGi15HzBayer          = j.value("strataGi15HzBayer",          renderer->strataGi15HzBayer);
        renderer->strataGiDebugOnly          = j.value("strataGiDebugOnly",          renderer->strataGiDebugOnly);
        renderer->strataGiIntensity          = j.value("strataGiIntensity",          renderer->strataGiIntensity);
        renderer->strataGiRadius             = j.value("strataGiRadius",             renderer->strataGiRadius);
        renderer->useDifferentialShadowCache = j.value("useDifferentialShadowCache", renderer->useDifferentialShadowCache);
        renderer->useClusteredLighting       = j.value("useClusteredLighting",       renderer->useClusteredLighting);
        renderer->shadowsEnabled             = j.value("shadowsEnabled",             renderer->shadowsEnabled);
        if (j.contains("lightDir") && j["lightDir"].size() == 3) {
            renderer->lightDir = Vec3(j["lightDir"][0], j["lightDir"][1], j["lightDir"][2]);
        }
        renderer->lightDiffuse               = j.value("lightDiffuse",               renderer->lightDiffuse);
        renderer->lightAmbient               = j.value("lightAmbient",               renderer->lightAmbient);
        renderer->globalRainWetness          = j.value("globalRainWetness",          renderer->globalRainWetness);
    }

    if (renderer) {
        renderer->InvalidateStaticShadowCache();
    }
}

} // namespace StrataEngine::Renderer
