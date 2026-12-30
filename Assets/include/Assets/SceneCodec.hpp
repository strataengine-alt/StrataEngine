#pragma once

#include "Animation/StrataAnimConstruct.hpp"
#include "Assets/AssetRegistry.hpp"
#include "Assets/StaticMeshCache.hpp"
#include "Audio/AudioDSPSystem.hpp"
#include "Core/ConstructAsset.hpp"
#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Procedural/ProceduralTerrainAndPCG.hpp"
#include "Procedural/StrataOceanSystem.hpp"
#include "Core/Types.hpp"
#include "Occlusion/OcclusionSettings.hpp"
#include "Renderer/CinematicCameraSettings.hpp"
#include "Renderer/EnvironmentSettings.hpp"
#include "Renderer/PostProcessSettings.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace StrataEngine::Assets::SceneCodec {

inline std::string& CurrentMissionGraphPath() noexcept {
    static std::string s_missionGraphPath;
    return s_missionGraphPath;
}

inline std::string ResolveSceneAssetPath(const std::string& savedPath) {
    if (savedPath.empty()) return {};
    namespace fs = std::filesystem;
    std::error_code ec;

    fs::path direct(savedPath);
    if (fs::exists(direct, ec)) return direct.lexically_normal().string();

    const std::string resolved = Core::PathResolver::Resolve(savedPath);
    if (!resolved.empty() && fs::exists(fs::path(resolved), ec)) {
        return fs::path(resolved).lexically_normal().string();
    }

    // Fallback: look up by filename inside Content/Models or Content/Textures if project moved
    const fs::path fname = direct.filename();
    if (!fname.empty()) {
        fs::path inModels = Core::PathResolver::GetModelsDir() / fname;
        if (fs::exists(inModels, ec)) return inModels.lexically_normal().string();

        fs::path inContent = Core::PathResolver::GetContentDir() / "Textures" / fname;
        if (fs::exists(inContent, ec)) return inContent.lexically_normal().string();
    }
    return resolved.empty() ? savedPath : resolved;
}

inline std::string NormalizeModelMapKey(const std::string& path) {
    namespace fs = std::filesystem;
    std::string s = fs::path(path).lexically_normal().generic_string();
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

inline bool EndsWithCI(const std::string& text, const std::string& suffix) {
    if (suffix.size() > text.size()) return false;
    for (size_t i = 0; i < suffix.size(); ++i) {
        const unsigned char a = static_cast<unsigned char>(text[text.size() - suffix.size() + i]);
        const unsigned char b = static_cast<unsigned char>(suffix[i]);
        if (std::tolower(a) != std::tolower(b)) return false;
    }
    return true;
}

// =============================================================================
// Core Global Menu Settings Serialization (PostProcess, CineCamera, Environment, Occlusion, AudioDSP)
// =============================================================================
inline nlohmann::json SerializeCoreSceneSettings() {
    nlohmann::json s = nlohmann::json::object();

    {
        const auto& pp = Renderer::GetGlobalPostProcessSettings();
        s["postProcess"] = {
            {"enabled",             pp.enabled},
            {"enableACES",          pp.enableACES},
            {"toneMapper",          static_cast<u32>(pp.toneMapper)},
            {"exposure",            pp.exposure},
            {"bloomThreshold",      pp.bloomThreshold},
            {"bloomIntensity",      pp.bloomIntensity},
            {"bloomRadius",         pp.bloomRadius},
            {"vignette",            pp.vignette},
            {"saturation",          pp.saturation},
            {"contrast",            pp.contrast},
            {"temperature",         pp.temperature},
            {"chromaticAberration", pp.chromaticAberration},
            {"gamma",               pp.gamma},
            {"aaMode",              static_cast<u32>(pp.aaMode)},
            {"aaEdgeThreshold",     pp.aaEdgeThreshold},
            {"aaSubpixelQuality",   pp.aaSubpixelQuality},
            {"aaSharpness",         pp.aaSharpness},
            {"ssaaScale",           pp.ssaaScale},
            {"msaaSamples",         pp.msaaSamples},
            {"bloomSamples",        pp.bloomSamples},
            {"giRaySamples",        pp.giRaySamples},
            {"shadowPcfSamples",    pp.shadowPcfSamples},
            {"dofSamples",          pp.dofSamples},
            {"motionBlurSamples",   pp.motionBlurSamples}
        };
    }

    {
        const auto& cc = Renderer::GetGlobalCineCameraSettings();
        s["cineCamera"] = {
            {"enabled",                cc.enabled},
            {"sensorPreset",           static_cast<u32>(cc.sensorPreset)},
            {"sensorWidthMm",          cc.sensorWidthMm},
            {"sensorHeightMm",         cc.sensorHeightMm},
            {"focalLengthMm",          cc.focalLengthMm},
            {"nearClip",               cc.nearClip},
            {"farClip",                cc.farClip},
            {"anamorphicSqueeze",      cc.anamorphicSqueeze},
            {"usePhysicalExposure",    cc.usePhysicalExposure},
            {"apertureFStop",          cc.apertureFStop},
            {"shutterSpeedInv",        cc.shutterSpeedInv},
            {"shutterAngleDeg",        cc.shutterAngleDeg},
            {"iso",                    cc.iso},
            {"exposureCompensationEV", cc.exposureCompensationEV},
            {"autoExposure",           cc.autoExposure},
            {"enableDoF",              cc.enableDoF},
            {"dofMethod",              static_cast<u32>(cc.dofMethod)},
            {"depthAwareDoF",          cc.depthAwareDoF},
            {"autoFocusSelected",      cc.autoFocusSelected},
            {"focusDistance",          cc.focusDistance},
            {"maxCoCRadiusPx",         cc.maxCoCRadiusPx},
            {"bokehBlades",            cc.bokehBlades},
            {"bokehHighlightBoost",    cc.bokehHighlightBoost},
            {"focusPeaking",           cc.focusPeaking},
            {"enableMotionBlur",       cc.enableMotionBlur},
            {"motionBlurIntensity",    cc.motionBlurIntensity},
            {"maxVelocityClamp",       cc.maxVelocityClamp},
            {"filmGrainIntensity",     cc.filmGrainIntensity},
            {"linkGrainToISO",         cc.linkGrainToISO},
            {"aspectGuide",            static_cast<u32>(cc.aspectGuide)},
            {"ruleOfThirds",           cc.ruleOfThirds}
        };
    }

    {
        const auto& env = Renderer::GetGlobalEnvironmentSettings();
        s["environment"] = {
            {"hdrPath",     env.hdrPath},
            {"enabled",     env.enabled},
            {"showSkybox",  env.showSkybox},
            {"skyboxBlur",  env.skyboxBlur},
            {"intensity",   env.intensity},
            {"rotationDeg", env.rotationDeg}
        };
    }

    {
        const auto& occ = Renderer::GetGlobalOcclusionSettings();
        s["occlusion"] = {
            {"visibilityMode",       static_cast<u32>(occ.visibilityMode)},
            {"aoMode",               static_cast<u32>(occ.aoMode)},
            {"aoRadiusPx",           occ.aoRadiusPx},
            {"aoIntensity",          occ.aoIntensity},
            {"aoBias",               occ.aoBias},
            {"debugAoOnly",          occ.debugAoOnly},
            {"foxSoftwareWidth",     occ.foxSoftwareWidth},
            {"foxSoftwareHeight",    occ.foxSoftwareHeight},
            {"foxMaxOccluders",      occ.foxMaxOccluders},
            {"foxMinOccluderSize",   occ.foxMinOccluderSize},
            {"decimaEnablePass2",    occ.decimaEnablePass2},
            {"decimaUseStaticTiles", occ.decimaUseStaticTiles},
            {"freezeOcclusion",      occ.freezeOcclusion},
            {"debugVisualizeDepth",  occ.debugVisualizeDepth},
            {"debugShowStats",       occ.debugShowStats}
        };
    }

    {
        const auto& aud = Audio::AudioDSPSystem::Get().GetSettings();
        s["audioMixer"] = {
            {"masterVolume",   aud.masterVolume},
            {"sfxVolume",      aud.sfxVolume},
            {"ambienceVolume", aud.ambienceVolume},
            {"uiVolume",       aud.uiVolume},
            {"muted",          aud.muted},
            {"reverbEnabled",  aud.reverbEnabled},
            {"reverbWetMix",   aud.reverbWetMix},
            {"reverbRoomSize", aud.reverbRoomSize},
            {"reverbDamping",  aud.reverbDamping},
            {"minDistance",    aud.minDistance},
            {"maxDistance",    aud.maxDistance},
            {"rolloffFactor",  aud.rolloffFactor},
            {"airAbsorption",  aud.airAbsorption}
        };
    }

    return s;
}

inline void DeserializeCoreSceneSettings(const nlohmann::json& s) {
    if (!s.is_object()) return;

    if (s.contains("postProcess") && s["postProcess"].is_object()) {
        const auto& j = s["postProcess"];
        auto& pp = Renderer::GetGlobalPostProcessSettings();
        pp.enabled             = j.value("enabled",             pp.enabled);
        pp.enableACES          = j.value("enableACES",          pp.enableACES);
        pp.toneMapper          = static_cast<Renderer::ToneMapper>(j.value("toneMapper", static_cast<u32>(pp.toneMapper)));
        pp.exposure            = j.value("exposure",            pp.exposure);
        pp.bloomThreshold      = j.value("bloomThreshold",      pp.bloomThreshold);
        pp.bloomIntensity      = j.value("bloomIntensity",      pp.bloomIntensity);
        pp.bloomRadius         = j.value("bloomRadius",         pp.bloomRadius);
        pp.vignette            = j.value("vignette",            pp.vignette);
        pp.saturation          = j.value("saturation",          pp.saturation);
        pp.contrast            = j.value("contrast",            pp.contrast);
        pp.temperature         = j.value("temperature",         pp.temperature);
        pp.chromaticAberration = j.value("chromaticAberration", pp.chromaticAberration);
        pp.gamma               = j.value("gamma",               pp.gamma);
        pp.aaMode              = static_cast<Renderer::AntiAliasingMode>(j.value("aaMode", static_cast<u32>(pp.aaMode)));
        pp.aaEdgeThreshold     = j.value("aaEdgeThreshold",     pp.aaEdgeThreshold);
        pp.aaSubpixelQuality   = j.value("aaSubpixelQuality",   pp.aaSubpixelQuality);
        pp.aaSharpness         = j.value("aaSharpness",         pp.aaSharpness);
        pp.ssaaScale           = j.value("ssaaScale",           pp.ssaaScale);
        pp.msaaSamples         = j.value("msaaSamples",         pp.msaaSamples);
        pp.bloomSamples        = j.value("bloomSamples",        pp.bloomSamples);
        pp.giRaySamples        = j.value("giRaySamples",        pp.giRaySamples);
        pp.shadowPcfSamples    = j.value("shadowPcfSamples",    pp.shadowPcfSamples);
        pp.dofSamples          = j.value("dofSamples",          pp.dofSamples);
        pp.motionBlurSamples   = j.value("motionBlurSamples",   pp.motionBlurSamples);
    }

    if (s.contains("cineCamera") && s["cineCamera"].is_object()) {
        const auto& j = s["cineCamera"];
        auto& cc = Renderer::GetGlobalCineCameraSettings();
        cc.enabled                = j.value("enabled",                cc.enabled);
        cc.sensorPreset           = static_cast<Renderer::SensorPreset>(j.value("sensorPreset", static_cast<u32>(cc.sensorPreset)));
        cc.sensorWidthMm          = j.value("sensorWidthMm",          cc.sensorWidthMm);
        cc.sensorHeightMm         = j.value("sensorHeightMm",         cc.sensorHeightMm);
        cc.focalLengthMm          = j.value("focalLengthMm",          cc.focalLengthMm);
        cc.nearClip               = j.value("nearClip",               cc.nearClip);
        cc.farClip                = j.value("farClip",                cc.farClip);
        cc.anamorphicSqueeze      = j.value("anamorphicSqueeze",      cc.anamorphicSqueeze);
        cc.usePhysicalExposure    = j.value("usePhysicalExposure",    cc.usePhysicalExposure);
        cc.apertureFStop          = j.value("apertureFStop",          cc.apertureFStop);
        cc.shutterSpeedInv        = j.value("shutterSpeedInv",        cc.shutterSpeedInv);
        cc.shutterAngleDeg        = j.value("shutterAngleDeg",        cc.shutterAngleDeg);
        cc.iso                    = j.value("iso",                    cc.iso);
        cc.exposureCompensationEV = j.value("exposureCompensationEV", cc.exposureCompensationEV);
        cc.autoExposure           = j.value("autoExposure",           cc.autoExposure);
        cc.enableDoF              = j.value("enableDoF",              cc.enableDoF);
        cc.dofMethod              = static_cast<Renderer::DoFMethod>(j.value("dofMethod", static_cast<u32>(cc.dofMethod)));
        cc.depthAwareDoF          = j.value("depthAwareDoF",          cc.depthAwareDoF);
        cc.autoFocusSelected      = j.value("autoFocusSelected",      cc.autoFocusSelected);
        cc.focusDistance          = j.value("focusDistance",          cc.focusDistance);
        cc.maxCoCRadiusPx         = j.value("maxCoCRadiusPx",         cc.maxCoCRadiusPx);
        cc.bokehBlades            = j.value("bokehBlades",            cc.bokehBlades);
        cc.bokehHighlightBoost    = j.value("bokehHighlightBoost",    cc.bokehHighlightBoost);
        cc.focusPeaking           = j.value("focusPeaking",           cc.focusPeaking);
        cc.enableMotionBlur       = j.value("enableMotionBlur",       cc.enableMotionBlur);
        cc.motionBlurIntensity    = j.value("motionBlurIntensity",    cc.motionBlurIntensity);
        cc.maxVelocityClamp       = j.value("maxVelocityClamp",       cc.maxVelocityClamp);
        cc.filmGrainIntensity     = j.value("filmGrainIntensity",     cc.filmGrainIntensity);
        cc.linkGrainToISO         = j.value("linkGrainToISO",         cc.linkGrainToISO);
        cc.aspectGuide            = static_cast<Renderer::AspectGuide>(j.value("aspectGuide", static_cast<u32>(cc.aspectGuide)));
        cc.ruleOfThirds           = j.value("ruleOfThirds",           cc.ruleOfThirds);
    }

    if (s.contains("environment") && s["environment"].is_object()) {
        const auto& j = s["environment"];
        auto& env = Renderer::GetGlobalEnvironmentSettings();
        const std::string savedHdr = j.value("hdrPath", std::string(""));
        env.hdrPath     = savedHdr.empty() ? std::string("") : ResolveSceneAssetPath(savedHdr);
        env.enabled     = j.value("enabled",     env.enabled);
        env.showSkybox  = j.value("showSkybox",  env.showSkybox);
        env.skyboxBlur  = j.value("skyboxBlur",  env.skyboxBlur);
        env.intensity   = j.value("intensity",   env.intensity);
        env.rotationDeg = j.value("rotationDeg", env.rotationDeg);
    }

    if (s.contains("occlusion") && s["occlusion"].is_object()) {
        const auto& j = s["occlusion"];
        auto& occ = Renderer::GetGlobalOcclusionSettings();
        occ.visibilityMode       = static_cast<Renderer::OcclusionMode>(j.value("visibilityMode", static_cast<u32>(occ.visibilityMode)));
        occ.aoMode               = static_cast<Renderer::AmbientOcclusionMode>(j.value("aoMode", static_cast<u32>(occ.aoMode)));
        occ.aoRadiusPx           = j.value("aoRadiusPx",           occ.aoRadiusPx);
        occ.aoIntensity          = j.value("aoIntensity",          occ.aoIntensity);
        occ.aoBias               = j.value("aoBias",               occ.aoBias);
        occ.debugAoOnly          = j.value("debugAoOnly",          occ.debugAoOnly);
        occ.foxSoftwareWidth     = j.value("foxSoftwareWidth",     occ.foxSoftwareWidth);
        occ.foxSoftwareHeight    = j.value("foxSoftwareHeight",    occ.foxSoftwareHeight);
        occ.foxMaxOccluders      = j.value("foxMaxOccluders",      occ.foxMaxOccluders);
        occ.foxMinOccluderSize   = j.value("foxMinOccluderSize",   occ.foxMinOccluderSize);
        occ.decimaEnablePass2    = j.value("decimaEnablePass2",    occ.decimaEnablePass2);
        occ.decimaUseStaticTiles = j.value("decimaUseStaticTiles", occ.decimaUseStaticTiles);
        occ.freezeOcclusion      = j.value("freezeOcclusion",      occ.freezeOcclusion);
        occ.debugVisualizeDepth  = j.value("debugVisualizeDepth",  occ.debugVisualizeDepth);
        occ.debugShowStats       = j.value("debugShowStats",       occ.debugShowStats);
    }

    if (s.contains("audioMixer") && s["audioMixer"].is_object()) {
        const auto& j = s["audioMixer"];
        auto& aud = Audio::AudioDSPSystem::Get().GetSettings();
        aud.masterVolume   = j.value("masterVolume",   aud.masterVolume);
        aud.sfxVolume      = j.value("sfxVolume",      aud.sfxVolume);
        aud.ambienceVolume = j.value("ambienceVolume", aud.ambienceVolume);
        aud.uiVolume       = j.value("uiVolume",       aud.uiVolume);
        aud.muted          = j.value("muted",          aud.muted);
        aud.reverbEnabled  = j.value("reverbEnabled",  aud.reverbEnabled);
        aud.reverbWetMix   = j.value("reverbWetMix",   aud.reverbWetMix);
        aud.reverbRoomSize = j.value("reverbRoomSize", aud.reverbRoomSize);
        aud.reverbDamping  = j.value("reverbDamping",  aud.reverbDamping);
        aud.minDistance    = j.value("minDistance",    aud.minDistance);
        aud.maxDistance    = j.value("maxDistance",    aud.maxDistance);
        aud.rolloffFactor  = j.value("rolloffFactor",  aud.rolloffFactor);
        aud.airAbsorption  = j.value("airAbsorption",  aud.airAbsorption);
    }
}

// =============================================================================
// Entity Serialization / Deserialization
// =============================================================================
inline nlohmann::json SerializeEntityToJson(entt::registry* reg, entt::entity entity) {
    nlohmann::json e;
    e["id"] = static_cast<u32>(entity);

    if (auto* parentComp = reg->try_get<ParentComponent>(entity);
        parentComp && parentComp->parent != entt::null && reg->valid(parentComp->parent)) {
        e["parentId"] = static_cast<u32>(parentComp->parent);
    }

    if (auto* tag = reg->try_get<TagComponent>(entity)) {
        e["name"]    = tag->name;
        e["tag"]     = tag->tag;
        e["visible"] = tag->visible;
        e["locked"]  = tag->locked;
    }

    if (auto* tr = reg->try_get<TransformComponent>(entity)) {
        e["position"] = { tr->position.x, tr->position.y, tr->position.z };
        e["rotation"] = { tr->rotation.x, tr->rotation.y, tr->rotation.z };
        e["scale"]    = { tr->scale.x,    tr->scale.y,    tr->scale.z };
    }

    if (auto* mc = reg->try_get<MeshComponent>(entity)) {
        // Persist logical asset reference (never ephemeral DX12 buffer handles)
        e["mesh"] = {
            {"castShadow",  mc->castShadow},
            {"visible",     mc->visible},
            {"sourcePath",  mc->sourcePath},
            {"meshIndex",   mc->meshIndex},
            {"vertexCount", mc->vertexCount},
            {"indexCount",  mc->indexCount}
        };
    }

    if (auto* mat = reg->try_get<MaterialComponent>(entity)) {
        e["material"] = {
            {"albedo", { mat->albedo.x, mat->albedo.y, mat->albedo.z }},
            {"metallic", mat->metallic},
            {"roughness", mat->roughness},
            {"emissive", { mat->emissive.x, mat->emissive.y, mat->emissive.z }},
            {"emissiveIntensity", mat->emissiveIntensity},
            {"lobeModel", static_cast<u32>(mat->lobeModel)},
            {"sheenColor", { mat->sheenColor.x, mat->sheenColor.y, mat->sheenColor.z }},
            {"secondaryRoughness", mat->secondaryRoughness},
            {"clearcoatWeight", mat->clearcoatWeight},
            {"clearcoatF0", mat->clearcoatF0},
            {"anisotropy", mat->anisotropy},
            {"anisotropyAngle", mat->anisotropyAngle},
            {"porosity", mat->porosity},
            {"albedoMapPath", mat->albedoMapPath},
            {"normalMapPath", mat->normalMapPath},
            {"metallicRoughnessMapPath", mat->metallicRoughnessMapPath},
            {"materialAssetPath", mat->materialAssetPath},
            {"uvTiling", { mat->uvTiling.x, mat->uvTiling.y }},
            {"uvOffset", { mat->uvOffset.x, mat->uvOffset.y }},
            {"uvRotationDeg", mat->uvRotationDeg},
            {"uvProjection", mat->uvProjection},
            {"specular", mat->specular},
            {"ambientOcclusion", mat->ambientOcclusion},
            {"opacityMaskClip", mat->opacityMaskClip},
            {"blendMode", mat->blendMode},
            {"shadingModel", mat->shadingModel},
            {"twoSided", mat->twoSided},
            {"colorHueShift", mat->colorHueShift},
            {"colorSaturation", mat->colorSaturation},
            {"colorBrightness", mat->colorBrightness},
            {"colorContrast", mat->colorContrast},
            {"colorGamma", mat->colorGamma},
            {"colorTemperature", mat->colorTemperature},
            {"colorTint", mat->colorTint},
            {"colorInvert", mat->colorInvert}
        };
        if (!mat->editorGraphJson.empty()) {
            try {
                e["material"]["editorGraph"] = nlohmann::json::parse(mat->editorGraphJson);
            } catch (...) {
            }
        }
    }

    if (auto* rb = reg->try_get<RigidBodyComponent>(entity)) {
        e["rigidbody"] = {
            {"mass", rb->mass},
            {"friction", rb->friction},
            {"restitution", rb->restitution},
            {"isStatic", rb->isStatic},
            {"isKinematic", rb->isKinematic}
        };
    }
    if (auto* col = reg->try_get<ColliderComponent>(entity)) {
        e["collider"] = {
            {"type", static_cast<u32>(col->type)},
            {"collisionEnabled", static_cast<u32>(col->collisionEnabled)},
            {"boxSize", { col->boxSize.x, col->boxSize.y, col->boxSize.z }},
            {"sphereRadius", col->sphereRadius},
            {"capsuleHeight", col->capsuleHeight},
            {"capsuleRadius", col->capsuleRadius},
            {"center", { col->center.x, col->center.y, col->center.z }},
            {"isTrigger", col->isTrigger},
            {"collision", SerializeCollisionProfile(col->collision)}
        };
    }
    if (auto* light = reg->try_get<LightComponent>(entity)) {
        e["light"] = {
            {"type", static_cast<u32>(light->type)},
            {"color", { light->color.x, light->color.y, light->color.z }},
            {"intensity", light->intensity},
            {"radius", light->radius},
            {"spotAngle", light->spotAngle},
            {"spotInnerAngle", light->spotInnerAngle},
            {"castShadow", light->castShadow},
            {"linkToTimeOfDay", light->linkToTimeOfDay}
        };
    }
    if (auto* cam = reg->try_get<CameraComponent>(entity)) {
        e["camera"] = {
            {"fov", cam->fov},
            {"nearPlane", cam->nearPlane},
            {"farPlane", cam->farPlane},
            {"isMain", cam->isMain}
        };
    }
    if (auto* aud = reg->try_get<AudioSourceComponent>(entity)) {
        e["audio"] = {
            {"clipPath", aud->clipPath},
            {"volume", aud->volume},
            {"pitch", aud->pitch},
            {"loop", aud->loop},
            {"spatial3D", aud->spatial3D},
            {"playOnStart", aud->playOnStart}
        };
    }
    if (auto* pe = reg->try_get<ParticleEmitterComponent>(entity)) {
        e["particles"] = {
            {"enabled", pe->enabled},
            {"previewInEdit", pe->previewInEdit},
            {"localSpace", pe->localSpace},
            {"emissionRate", pe->emissionRate},
            {"particleLifetime", pe->particleLifetime},
            {"particleSize", pe->particleSize},
            {"initialVelocity", { pe->initialVelocity.x, pe->initialVelocity.y, pe->initialVelocity.z }},
            {"spread", pe->spread},
            {"gravity", pe->gravity},
            {"color", { pe->color.x, pe->color.y, pe->color.z }},
            {"maxParticles", pe->maxParticles}
        };
    }
    if (auto* sp = reg->try_get<Sprite2DComponent>(entity)) {
        e["sprite2D"] = {
            {"texturePath",   sp->texturePath},
            {"flipbookPath",  sp->flipbookPath},
            {"activeClip",    sp->activeClip},
            {"tint",          { sp->tint.x, sp->tint.y, sp->tint.z, sp->tint.w }},
            {"size",          { sp->size.x, sp->size.y }},
            {"pivot",         { sp->pivot.x, sp->pivot.y }},
            {"gridCols",      sp->gridCols},
            {"gridRows",      sp->gridRows},
            {"currentFrame",  sp->currentFrame},
            {"fps",           sp->fps},
            {"alphaCutoff",   sp->alphaCutoff},
            {"groundOffsetY", sp->groundOffsetY},
            {"billboardMode", sp->billboardMode},
            {"playing",       sp->playing},
            {"loop",          sp->loop},
            {"flipX",         sp->flipX},
            {"flipY",         sp->flipY},
            {"litPbr",        sp->litPbr},
            {"castShadow",    sp->castShadow},
            {"pixelPerfect",  sp->pixelPerfect},
            {"visible",       sp->visible},
            {"animIdle",      sp->animIdle},
            {"animUp",        sp->animUp},
            {"animDown",      sp->animDown},
            {"animLeft",      sp->animLeft},
            {"animRight",     sp->animRight},
            {"animAttack",    sp->animAttack},
            {"animJump",      sp->animJump}
        };
    }
    if (auto* sk = reg->try_get<SkeletalAnimationComponent>(entity)) {
        e["skeletalAnimation"] = {
            {"enabled",       sk->enabled},
            {"animFilePath",  sk->animFilePath},
            {"animGraphPath", sk->animGraphPath},
            {"clipIndex",     sk->clipIndex},
            {"playbackRate",  sk->playbackRate},
            {"playing",       sk->playing},
            {"loop",          sk->loop}
        };
    }
    if (auto* ac = reg->try_get<AnimConstructComponent>(entity)) {
        auto& ar = AssetRegistry::Get();
        e["animConstruct"] = {
            {"enabled",             ac->enabled},
            {"constructPath",       ac->constructPath},
            {"constructGuid",       ar.GetOrRegisterGuid(ac->constructPath)},
            {"directClipPath",      ac->directClipPath},
            {"directClipGuid",      ar.GetOrRegisterGuid(ac->directClipPath)},
            {"playInEditor",        ac->playInEditor},
            {"syncWithPlayer",      ac->syncWithPlayer},
            {"enableFootLockIK",    ac->enableFootLockIK},
            {"enableSpringInertia", ac->enableSpringInertia},
            {"playRate",            ac->playRate}
        };
    }
    if (auto* cc = reg->try_get<CharacterControllerComponent>(entity)) {
        e["characterController"] = {
            {"enabled",          cc->enabled},
            {"isPlayer",         cc->isPlayer},
            {"moveSpeed",        cc->moveSpeed},
            {"sprintMultiplier", cc->sprintMultiplier},
            {"jumpVelocity",     cc->jumpVelocity},
            {"gravity",          cc->gravity},
            {"groundHeight",     cc->groundHeight},
            {"capsuleRadius",    cc->capsuleRadius},
            {"capsuleHeight",    cc->capsuleHeight},
            {"coyoteTime",       cc->coyoteTime},
            {"cameraMode",       cc->cameraMode},
            {"cameraDistance",   cc->cameraDistance},
            {"cameraHeight",     cc->cameraHeight},
            {"mouseSensitivity", cc->mouseSensitivity},
            {"autoFlipSprite",   cc->autoFlipSprite}
        };
    }
    if (auto* hp = reg->try_get<HealthComponent>(entity)) {
        e["health"] = {
            {"maxHealth",      hp->maxHealth},
            {"currentHealth",  hp->currentHealth},
            {"invulnerable",   hp->invulnerable},
            {"destroyOnDeath", hp->destroyOnDeath},
            {"onDamageSignal", hp->onDamageSignal},
            {"onDeathSignal",  hp->onDeathSignal}
        };
    }
    if (auto* tv = reg->try_get<TriggerVolumeComponent>(entity)) {
        e["triggerVolume"] = {
            {"enabled",         tv->enabled},
            {"halfExtents",     { tv->halfExtents.x, tv->halfExtents.y, tv->halfExtents.z }},
            {"instantDamage",   tv->instantDamage},
            {"damagePerSecond", tv->damagePerSecond},
            {"healAmount",      tv->healAmount},
            {"oneShot",         tv->oneShot},
            {"targetTag",       tv->targetTag},
            {"onEnterSignal",   tv->onEnterSignal},
            {"onExitSignal",    tv->onExitSignal}
        };
    }
    if (auto* ai = reg->try_get<AIAgentComponent>(entity)) {
        e["aiAgent"] = {
            {"enabled",          ai->enabled},
            {"behaviorPreset",   ai->behaviorPreset},
            {"behaviorTreePath", ai->behaviorTreePath},
            {"moveSpeed",        ai->moveSpeed},
            {"chaseSpeed",       ai->chaseSpeed},
            {"stoppingDistance", ai->stoppingDistance},
            {"patrolRadius",     ai->patrolRadius},
            {"patrolWaitSec",    ai->patrolWaitSec},
            {"sightRange",       ai->sightRange},
            {"sightFovDeg",      ai->sightFovDeg},
            {"hearingRange",     ai->hearingRange},
            {"loseTargetSec",    ai->loseTargetSec},
            {"attackRange",      ai->attackRange},
            {"attackDamage",     ai->attackDamage},
            {"attackCooldown",   ai->attackCooldown},
            {"targetTag",               ai->targetTag},
            {"onAlertSignal",           ai->onAlertSignal},
            {"onAttackSignal",          ai->onAttackSignal},
            {"randomizeVariantOnSpawn", ai->randomizeVariantOnSpawn},
            {"spriteVariantPool",       ai->spriteVariantPool}
        };
    }
    if (auto* zd = reg->try_get<S2DAnimAnimComponent>(entity)) {
        e["S2DAnim"] = {
            {"enabled",           zd->enabled},
            {"animSourcePath",    zd->animSourcePath},
            {"animLogicGraphPath", zd->animLogicGraphPath},
            {"playbackRate",      zd->playbackRate},
            {"autoUpdateFromVel", zd->autoUpdateFromVel}
        };
    }
    if (auto* cl = reg->try_get<ClothComponent>(entity)) {
        e["cloth"] = {
            {"enabled",        cl->enabled},
            {"previewInEdit",  cl->previewInEdit},
            {"pinTopRow",      cl->pinTopRow},
            {"gridWidth",      cl->gridWidth},
            {"gridHeight",     cl->gridHeight},
            {"spacing",        cl->spacing},
            {"compliance",     cl->compliance},
            {"damping",        cl->damping},
            {"gravity",        { cl->gravity.x, cl->gravity.y, cl->gravity.z }},
            {"wind",           { cl->wind.x, cl->wind.y, cl->wind.z }},
            {"windTurbulence", cl->windTurbulence}
        };
    }
    if (auto* anim = reg->try_get<AnimationComponent>(entity)) {
        nlohmann::json kfs = nlohmann::json::array();
        for (const auto& kf : anim->keyframes) {
            kfs.push_back({
                {"time", kf.time},
                {"position", { kf.position.x, kf.position.y, kf.position.z }},
                {"rotation", { kf.rotation.x, kf.rotation.y, kf.rotation.z }},
                {"scale",    { kf.scale.x,    kf.scale.y,    kf.scale.z }}
            });
        }
        e["animation"] = {
            {"loop", anim->loop},
            {"duration", anim->duration},
            {"keyframes", kfs}
        };
    }
    if (auto* nc = reg->try_get<NodeCodeComponent>(entity)) {
        nlohmann::json ov = nlohmann::json::object();
        for (const auto& [k, v] : nc->varOverrides) {
            ov[k] = v;
        }
        e["nodeCode"] = {
            {"graphPath",    nc->graphPath},
            {"enabled",      nc->enabled},
            {"autoStart",    nc->autoStart},
            {"varOverrides", ov}
        };
    }
    if (auto* ci = reg->try_get<ConstructInstanceComponent>(entity)) {
        e["constructInstance"] = {
            {"constructPath", ci->constructPath}
        };
    }
    return e;
}

inline entt::entity DeserializeEntityFromJson(
    entt::registry* reg,
    const nlohmann::json& e,
    std::unordered_map<std::string, std::unordered_set<i32>>* usedMeshIndicesPerModel = nullptr)
{
    auto entity = reg->create();
    auto& tag = reg->emplace<TagComponent>(entity);
    tag.name    = e.value("name", "Entity");
    tag.tag     = e.value("tag", "");
    tag.visible = e.value("visible", true);
    tag.locked  = e.value("locked", false);

    if (tag.tag == "Group") {
        (void)reg->get_or_emplace<ChildrenComponent>(entity);
    }

    auto& tr = reg->emplace<TransformComponent>(entity);
    if (e.contains("position") && e["position"].size() == 3) {
        tr.position = Vec3(e["position"][0], e["position"][1], e["position"][2]);
    }
    if (e.contains("rotation") && e["rotation"].size() == 3) {
        tr.rotation = Vec3(e["rotation"][0], e["rotation"][1], e["rotation"][2]);
    }
    if (e.contains("scale") && e["scale"].size() == 3) {
        tr.scale = Vec3(e["scale"][0], e["scale"][1], e["scale"][2]);
    }
    tr.shadowCacheDirty = true;

    if (e.contains("mesh")) {
        const auto& j = e["mesh"];
        auto& mc = reg->emplace<MeshComponent>(entity);
        mc.castShadow = j.value("castShadow", true);
        mc.visible    = j.value("visible", true);
        mc.sourcePath = j.value("sourcePath", "");
        mc.meshIndex  = j.value("meshIndex", -1);
        const u32 savedVertCount = j.value("vertexCount", 0u);
        const u32 savedIdxCount  = j.value("indexCount",  0u);

        if (!mc.sourcePath.empty()) {
            if (mc.sourcePath.rfind("procedural://terrain?", 0) == 0) {
                Procedural::TryRebuildProceduralTerrainFromUri(mc, mc.sourcePath);
            } else {
            const std::string resolvedPath = ResolveSceneAssetPath(mc.sourcePath);
            Assets::ResolvedStaticMesh resolved{};
            bool ok = false;
            if (EndsWithCI(resolvedPath, ".smesh.json")) {
                ok = Assets::StaticMeshCache::Get().Resolve(resolvedPath, resolved);
            } else {
                std::unordered_set<i32>* usedSet = nullptr;
                if (usedMeshIndicesPerModel) {
                    usedSet = &((*usedMeshIndicesPerModel)[NormalizeModelMapKey(resolvedPath)]);
                }
                ok = Assets::StaticMeshCache::Get().ResolveGltfMeshSmart(
                    resolvedPath,
                    mc.meshIndex,
                    tag.name,
                    savedVertCount,
                    savedIdxCount,
                    resolved,
                    usedSet);
            }
            if (ok && resolved.Valid()) {
                mc.mesh        = resolved.vertexBuffer;
                mc.indexBuffer = resolved.indexBuffer;
                mc.vertexCount = resolved.vertexCount;
                mc.indexCount  = resolved.indexCount;
                mc.boundsMin   = resolved.boundsMin;
                mc.boundsMax   = resolved.boundsMax;
                mc.hasBounds   = true;
                if (resolved.meshIndex >= 0) {
                    mc.meshIndex = resolved.meshIndex;
                }
            }
            }
        }
    }

    if (e.contains("material")) {
        const auto& j = e["material"];
        auto& mat = reg->emplace<MaterialComponent>(entity);
        if (j.contains("albedo") && j["albedo"].size() == 3) {
            mat.albedo = Vec3(j["albedo"][0], j["albedo"][1], j["albedo"][2]);
        }
        mat.metallic  = j.value("metallic", 0.1f);
        mat.roughness = j.value("roughness", 0.5f);
        if (j.contains("emissive") && j["emissive"].size() == 3) {
            mat.emissive = Vec3(j["emissive"][0], j["emissive"][1], j["emissive"][2]);
        }
        mat.emissiveIntensity = j.value("emissiveIntensity", 0.0f);
        mat.lobeModel = static_cast<MaterialComponent::LobeModel>(j.value("lobeModel", 0u));
        if (j.contains("sheenColor") && j["sheenColor"].size() == 3) {
            mat.sheenColor = Vec3(j["sheenColor"][0], j["sheenColor"][1], j["sheenColor"][2]);
        }
        mat.secondaryRoughness       = j.value("secondaryRoughness", 0.25f);
        mat.clearcoatWeight          = j.value("clearcoatWeight", 0.85f);
        mat.clearcoatF0              = j.value("clearcoatF0", 0.04f);
        mat.anisotropy               = j.value("anisotropy", 0.65f);
        mat.anisotropyAngle          = j.value("anisotropyAngle", 0.0f);
        mat.porosity                 = j.value("porosity", 0.5f);
        mat.albedoMapPath            = j.value("albedoMapPath", "");
        mat.normalMapPath            = j.value("normalMapPath", "");
        mat.metallicRoughnessMapPath = j.value("metallicRoughnessMapPath", "");
        mat.materialAssetPath        = j.value("materialAssetPath", "");
        if (j.contains("uvTiling") && j["uvTiling"].is_array() && j["uvTiling"].size() == 2) {
            mat.uvTiling = Vec2(j["uvTiling"][0], j["uvTiling"][1]);
        }
        if (j.contains("uvOffset") && j["uvOffset"].is_array() && j["uvOffset"].size() == 2) {
            mat.uvOffset = Vec2(j["uvOffset"][0], j["uvOffset"][1]);
        }
        mat.uvRotationDeg    = j.value("uvRotationDeg", 0.0f);
        mat.uvProjection     = j.value("uvProjection", 0u);
        mat.specular         = j.value("specular", 0.5f);
        mat.ambientOcclusion = j.value("ambientOcclusion", 1.0f);
        mat.opacityMaskClip  = j.value("opacityMaskClip", 0.3333f);
        mat.blendMode        = j.value("blendMode", 0u);
        mat.shadingModel     = j.value("shadingModel", 0u);
        mat.twoSided         = j.value("twoSided", false);
        mat.colorHueShift    = j.value("colorHueShift", 0.0f);
        mat.colorSaturation  = j.value("colorSaturation", 1.0f);
        mat.colorBrightness  = j.value("colorBrightness", 0.0f);
        mat.colorContrast    = j.value("colorContrast", 1.0f);
        mat.colorGamma       = j.value("colorGamma", 1.0f);
        mat.colorTemperature = j.value("colorTemperature", 0.0f);
        mat.colorTint        = j.value("colorTint", 0.0f);
        mat.colorInvert      = j.value("colorInvert", 0.0f);
        if (j.contains("editorGraph") && j["editorGraph"].is_object()) {
            mat.editorGraphJson = j["editorGraph"].dump();
        }
    }

    if (e.contains("rigidbody")) {
        const auto& j = e["rigidbody"];
        auto& rb = reg->emplace<RigidBodyComponent>(entity);
        rb.mass        = j.value("mass", 1.0f);
        rb.friction    = j.value("friction", 0.5f);
        rb.restitution = j.value("restitution", 0.0f);
        rb.isStatic    = j.value("isStatic", false);
        rb.isKinematic = j.value("isKinematic", false);
    }
    if (e.contains("collider")) {
        const auto& j = e["collider"];
        auto& col = reg->emplace<ColliderComponent>(entity);
        col.type             = static_cast<ColliderComponent::Type>(j.value("type", 0u));
        col.collisionEnabled = static_cast<ColliderComponent::CollisionEnabled>(j.value("collisionEnabled", 3u));
        if (j.contains("boxSize") && j["boxSize"].size() == 3) {
            col.boxSize = Vec3(j["boxSize"][0], j["boxSize"][1], j["boxSize"][2]);
        }
        col.sphereRadius  = j.value("sphereRadius", 0.5f);
        col.capsuleHeight = j.value("capsuleHeight", 2.0f);
        col.capsuleRadius = j.value("capsuleRadius", 0.5f);
        if (j.contains("center") && j["center"].size() == 3) {
            col.center = Vec3(j["center"][0], j["center"][1], j["center"][2]);
        }
        col.isTrigger = j.value("isTrigger", false);
        if (j.contains("collision") && j["collision"].is_object()) {
            col.collision = DeserializeCollisionProfile(j["collision"]);
        }
    }
    if (e.contains("light")) {
        const auto& j = e["light"];
        auto& l = reg->emplace<LightComponent>(entity);
        l.type = static_cast<LightComponent::Type>(j.value("type", 0u));
        if (j.contains("color") && j["color"].size() == 3) {
            l.color = Vec3(j["color"][0], j["color"][1], j["color"][2]);
        }
        l.intensity      = j.value("intensity", 1.0f);
        l.radius         = j.value("radius", 10.0f);
        l.spotAngle      = j.value("spotAngle", 45.0f);
        l.spotInnerAngle  = j.value("spotInnerAngle", 30.0f);
        l.castShadow      = j.value("castShadow", true);
        l.linkToTimeOfDay = j.value("linkToTimeOfDay", false);
    }
    if (e.contains("camera")) {
        const auto& j = e["camera"];
        auto& c = reg->emplace<CameraComponent>(entity);
        c.fov       = j.value("fov", 60.0f);
        c.nearPlane = j.value("nearPlane", 0.1f);
        c.farPlane  = j.value("farPlane", 1000.0f);
        c.isMain    = j.value("isMain", false);
    }
    if (e.contains("audio")) {
        const auto& j = e["audio"];
        auto& a = reg->emplace<AudioSourceComponent>(entity);
        a.clipPath    = j.value("clipPath", "Content/Audio/sfx.wav");
        a.volume      = j.value("volume", 1.0f);
        a.pitch       = j.value("pitch", 1.0f);
        a.loop        = j.value("loop", false);
        a.spatial3D   = j.value("spatial3D", true);
        a.playOnStart = j.value("playOnStart", false);
    }
    if (e.contains("particles")) {
        const auto& j = e["particles"];
        auto& p = reg->emplace<ParticleEmitterComponent>(entity);
        p.enabled          = j.value("enabled", true);
        p.previewInEdit    = j.value("previewInEdit", true);
        p.localSpace       = j.value("localSpace", false);
        p.emissionRate     = j.value("emissionRate", 18.0f);
        p.particleLifetime = j.value("particleLifetime", 1.8f);
        p.particleSize     = j.value("particleSize", 0.14f);
        if (j.contains("initialVelocity") && j["initialVelocity"].size() == 3) {
            p.initialVelocity = Vec3(j["initialVelocity"][0], j["initialVelocity"][1], j["initialVelocity"][2]);
        }
        p.spread       = j.value("spread", 1.4f);
        p.gravity      = j.value("gravity", -5.5f);
        if (j.contains("color") && j["color"].size() == 3) {
            p.color = Vec3(j["color"][0], j["color"][1], j["color"][2]);
        }
        p.maxParticles = j.value("maxParticles", 128u);
    }
    if (e.contains("sprite2D")) {
        const auto& j = e["sprite2D"];
        auto& sp = reg->emplace<Sprite2DComponent>(entity);
        sp.texturePath   = j.value("texturePath", "");
        sp.flipbookPath  = j.value("flipbookPath", "");
        sp.activeClip    = j.value("activeClip", "Idle");
        if (j.contains("tint") && j["tint"].is_array() && j["tint"].size() == 4)
            sp.tint = Vec4(j["tint"][0], j["tint"][1], j["tint"][2], j["tint"][3]);
        if (j.contains("size") && j["size"].is_array() && j["size"].size() == 2)
            sp.size = Vec2(j["size"][0], j["size"][1]);
        if (j.contains("pivot") && j["pivot"].is_array() && j["pivot"].size() == 2)
            sp.pivot = Vec2(j["pivot"][0], j["pivot"][1]);
        sp.gridCols      = std::max(1u, j.value("gridCols", 1u));
        sp.gridRows      = std::max(1u, j.value("gridRows", 1u));
        sp.currentFrame  = j.value("currentFrame", 0u);
        sp.fps           = j.value("fps", 10.0f);
        sp.alphaCutoff   = j.value("alphaCutoff", 0.35f);
        sp.groundOffsetY = j.value("groundOffsetY", 0.0f);
        sp.billboardMode = j.value("billboardMode", 1u);
        sp.playing       = j.value("playing", true);
        sp.loop          = j.value("loop", true);
        sp.flipX         = j.value("flipX", false);
        sp.flipY         = j.value("flipY", false);
        sp.litPbr        = j.value("litPbr", true);
        sp.castShadow    = j.value("castShadow", true);
        sp.pixelPerfect  = j.value("pixelPerfect", false);
        sp.visible       = j.value("visible", true);
        sp.animIdle      = j.value("animIdle", "");
        sp.animUp        = j.value("animUp", "");
        sp.animDown      = j.value("animDown", "");
        sp.animLeft      = j.value("animLeft", "");
        sp.animRight     = j.value("animRight", "");
        sp.animAttack    = j.value("animAttack", "");
        sp.animJump      = j.value("animJump", "");
    }
    if (e.contains("characterController")) {
        const auto& j = e["characterController"];
        auto& cc = reg->emplace<CharacterControllerComponent>(entity);
        cc.enabled          = j.value("enabled", true);
        cc.isPlayer         = j.value("isPlayer", true);
        cc.moveSpeed        = j.value("moveSpeed", 5.5f);
        cc.sprintMultiplier = j.value("sprintMultiplier", 1.6f);
        cc.jumpVelocity     = j.value("jumpVelocity", 7.2f);
        cc.gravity          = j.value("gravity", -20.0f);
        cc.groundHeight     = j.value("groundHeight", 0.0f);
        cc.capsuleRadius    = j.value("capsuleRadius", 0.4f);
        cc.capsuleHeight    = j.value("capsuleHeight", 1.8f);
        cc.coyoteTime       = j.value("coyoteTime", 0.12f);
        cc.cameraMode       = j.value("cameraMode", 1u);
        cc.cameraDistance   = j.value("cameraDistance", 5.5f);
        cc.cameraHeight     = j.value("cameraHeight", 2.2f);
        cc.mouseSensitivity = j.value("mouseSensitivity", 0.003f);
        cc.autoFlipSprite   = j.value("autoFlipSprite", true);
    }
    if (e.contains("health")) {
        const auto& j = e["health"];
        auto& hp = reg->emplace<HealthComponent>(entity);
        hp.maxHealth      = j.value("maxHealth", 100.0f);
        hp.currentHealth  = j.value("currentHealth", hp.maxHealth);
        hp.invulnerable   = j.value("invulnerable", false);
        hp.destroyOnDeath = j.value("destroyOnDeath", false);
        hp.onDamageSignal = j.value("onDamageSignal", "OnDamaged");
        hp.onDeathSignal  = j.value("onDeathSignal", "OnDeath");
    }
    if (e.contains("triggerVolume")) {
        const auto& j = e["triggerVolume"];
        auto& tv = reg->emplace<TriggerVolumeComponent>(entity);
        tv.enabled = j.value("enabled", true);
        if (j.contains("halfExtents") && j["halfExtents"].is_array() && j["halfExtents"].size() == 3)
            tv.halfExtents = Vec3(j["halfExtents"][0], j["halfExtents"][1], j["halfExtents"][2]);
        tv.instantDamage   = j.value("instantDamage", 0.0f);
        tv.damagePerSecond = j.value("damagePerSecond", 0.0f);
        tv.healAmount      = j.value("healAmount", 0.0f);
        tv.oneShot         = j.value("oneShot", false);
        tv.targetTag       = j.value("targetTag", "Player");
        tv.onEnterSignal   = j.value("onEnterSignal", "OnTriggerEnter");
        tv.onExitSignal    = j.value("onExitSignal", "OnTriggerExit");
    }
    if (e.contains("aiAgent")) {
        const auto& j = e["aiAgent"];
        auto& ai = reg->emplace<AIAgentComponent>(entity);
        ai.enabled          = j.value("enabled", true);
        ai.behaviorPreset   = j.value("behaviorPreset", 0u);
        ai.behaviorTreePath = j.value("behaviorTreePath", "");
        ai.moveSpeed        = j.value("moveSpeed", 3.2f);
        ai.chaseSpeed       = j.value("chaseSpeed", 5.2f);
        ai.stoppingDistance = j.value("stoppingDistance", 1.6f);
        ai.patrolRadius     = j.value("patrolRadius", 8.0f);
        ai.patrolWaitSec    = j.value("patrolWaitSec", 1.5f);
        ai.sightRange       = j.value("sightRange", 14.0f);
        ai.sightFovDeg      = j.value("sightFovDeg", 110.0f);
        ai.hearingRange     = j.value("hearingRange", 6.5f);
        ai.loseTargetSec    = j.value("loseTargetSec", 4.0f);
        ai.attackRange      = j.value("attackRange", 2.1f);
        ai.attackDamage     = j.value("attackDamage", 15.0f);
        ai.attackCooldown   = j.value("attackCooldown", 1.2f);
        ai.targetTag               = j.value("targetTag", "Player");
        ai.onAlertSignal           = j.value("onAlertSignal", "OnEnemyAlert");
        ai.onAttackSignal          = j.value("onAttackSignal", "OnEnemyAttack");
        ai.randomizeVariantOnSpawn = j.value("randomizeVariantOnSpawn", true);
        if (j.contains("spriteVariantPool") && j["spriteVariantPool"].is_array()) {
            for (const auto& vp : j["spriteVariantPool"]) {
                if (vp.is_string() && !vp.get<std::string>().empty()) {
                    ai.spriteVariantPool.push_back(vp.get<std::string>());
                }
            }
        }
    }
    if (e.contains("S2DAnim")) {
        const auto& j = e["S2DAnim"];
        auto& zd = reg->emplace<S2DAnimAnimComponent>(entity);
        zd.enabled           = j.value("enabled", true);
        zd.animSourcePath    = j.value("animSourcePath", "");
        zd.animLogicGraphPath = j.value("animLogicGraphPath", "");
        zd.playbackRate      = j.value("playbackRate", 1.0f);
        zd.autoUpdateFromVel = j.value("autoUpdateFromVel", true);
    }
    if (e.contains("cloth")) {
        const auto& j = e["cloth"];
        auto& cl = reg->emplace<ClothComponent>(entity);
        cl.enabled        = j.value("enabled", true);
        cl.previewInEdit  = j.value("previewInEdit", true);
        cl.pinTopRow      = j.value("pinTopRow", true);
        cl.gridWidth      = j.value("gridWidth", 12u);
        cl.gridHeight     = j.value("gridHeight", 10u);
        cl.spacing        = j.value("spacing", 0.25f);
        cl.compliance     = j.value("compliance", 0.0002f);
        cl.damping        = j.value("damping", 0.992f);
        if (j.contains("gravity") && j["gravity"].size() == 3) {
            cl.gravity = Vec3(j["gravity"][0], j["gravity"][1], j["gravity"][2]);
        }
        if (j.contains("wind") && j["wind"].size() == 3) {
            cl.wind = Vec3(j["wind"][0], j["wind"][1], j["wind"][2]);
        }
        cl.windTurbulence = j.value("windTurbulence", 2.0f);
        cl.initialized    = false;
    }
    if (e.contains("animation")) {
        const auto& j = e["animation"];
        auto& anim = reg->emplace<AnimationComponent>(entity);
        anim.loop     = j.value("loop", true);
        anim.duration = j.value("duration", 4.0f);
        if (j.contains("keyframes") && j["keyframes"].is_array()) {
            for (const auto& k : j["keyframes"]) {
                TransformKeyframe kf{};
                kf.time = k.value("time", 0.0f);
                if (k.contains("position") && k["position"].size() == 3) {
                    kf.position = Vec3(k["position"][0], k["position"][1], k["position"][2]);
                }
                if (k.contains("rotation") && k["rotation"].size() == 3) {
                    kf.rotation = Vec3(k["rotation"][0], k["rotation"][1], k["rotation"][2]);
                }
                if (k.contains("scale") && k["scale"].size() == 3) {
                    kf.scale = Vec3(k["scale"][0], k["scale"][1], k["scale"][2]);
                }
                anim.keyframes.push_back(kf);
            }
        }
    }
    if (e.contains("nodeCode")) {
        const auto& j = e["nodeCode"];
        auto& nc = reg->emplace<NodeCodeComponent>(entity);
        nc.graphPath = j.value("graphPath", "");
        nc.enabled   = j.value("enabled", true);
        nc.autoStart = j.value("autoStart", true);
        if (j.contains("varOverrides") && j["varOverrides"].is_object()) {
            for (auto it = j["varOverrides"].begin(); it != j["varOverrides"].end(); ++it) {
                if (it.value().is_string()) {
                    nc.varOverrides[it.key()] = it.value().get<std::string>();
                }
            }
        }
    }
    if (e.contains("skeletalAnimation") && e["skeletalAnimation"].is_object()) {
        const auto& j = e["skeletalAnimation"];
        auto& sk = reg->emplace<SkeletalAnimationComponent>(entity);
        sk.enabled       = j.value("enabled", true);
        sk.animFilePath  = j.value("animFilePath", "");
        sk.animGraphPath = j.value("animGraphPath", "");
        sk.clipIndex     = j.value("clipIndex", 0);
        sk.playbackRate  = j.value("playbackRate", 1.0f);
        sk.playing       = j.value("playing", true);
        sk.loop          = j.value("loop", true);
    }
    if (e.contains("animConstruct") && e["animConstruct"].is_object()) {
        const auto& j = e["animConstruct"];
        const auto& ar = AssetRegistry::Get();
        auto& ac = reg->emplace<AnimConstructComponent>(entity);
        ac.enabled             = j.value("enabled", true);
        ac.constructPath       = ar.ResolvePath(j.value("constructGuid", ""), j.value("constructPath", ""));
        ac.directClipPath      = ar.ResolvePath(j.value("directClipGuid", ""), j.value("directClipPath", ""));
        ac.playInEditor        = j.value("playInEditor", true);
        ac.syncWithPlayer      = j.value("syncWithPlayer", true);
        ac.enableFootLockIK    = j.value("enableFootLockIK", false);
        ac.enableSpringInertia = j.value("enableSpringInertia", false);
        ac.playRate            = j.value("playRate", 1.0f);

        // Restore live animation playback on scene load
        if (ac.enabled) {
            auto& bridge = Animation::AnimConstructLiveBridge::Get();
            if (!ac.constructPath.empty()) {
                bridge.RequestLoadConstruct(entity, ac.constructPath);
            } else if (!ac.directClipPath.empty()) {
                bridge.RequestPlayDirectClip(entity, ac.directClipPath);
            }
            auto& prev = Animation::AutoRigLivePreviewState::Get();
            prev.procRigSettings.enableFootLockIK    = ac.enableFootLockIK;
            prev.procRigSettings.enableSpringInertia = ac.enableSpringInertia;
        }
    }
    if (e.contains("constructInstance")) {
        const auto& j = e["constructInstance"];
        auto& ci = reg->emplace<ConstructInstanceComponent>(entity);
        ci.constructPath = j.value("constructPath", "");
    }
    return entity;
}

inline nlohmann::json SerializeRegistryToJson(entt::registry* reg, bool includeCoreSettings = true) {
    nlohmann::json root;
    root["schemaVersion"]    = 2;
    root["missionGraphPath"] = CurrentMissionGraphPath();
    if (includeCoreSettings) {
        root["sceneSettings"] = SerializeCoreSceneSettings();
        const auto& ocean = Procedural::StrataOceanSystem::Get();
        const bool hasOcean = (reg && ocean.oceanEntity != entt::null && reg->valid(ocean.oceanEntity));
        root["ocean"] = {
            {"active",           hasOcean},
            {"gridResolution",   ocean.config.gridResolution},
            {"worldSize",        ocean.config.worldSize},
            {"waterLevelY",      ocean.config.waterLevelY},
            {"windSpeed",        ocean.config.windSpeed},
            {"windDirectionDeg", ocean.config.windDirectionDeg},
            {"choppiness",       ocean.config.choppiness},
            {"amplitudeScale",   ocean.config.amplitudeScale},
            {"timeScale",        ocean.config.timeScale},
            {"seed",             ocean.config.seed},
            {"animateInEditor",  ocean.config.animateInEditor},
            {"enableBuoyancy",   ocean.config.enableBuoyancy}
        };
    }
    root["entities"] = nlohmann::json::array();
    if (!reg) return root;

    for (auto entity : reg->view<TransformComponent>()) {
        root["entities"].push_back(SerializeEntityToJson(reg, entity));
    }
    return root;
}

inline void DeserializeJsonToRegistry(entt::registry* reg, const nlohmann::json& root, bool applyCoreSettings = true) {
    if (!reg || !root.contains("entities") || !root["entities"].is_array()) return;
    reg->clear();

    CurrentMissionGraphPath() = root.value("missionGraphPath", std::string(""));
    if (applyCoreSettings && root.contains("sceneSettings") && root["sceneSettings"].is_object()) {
        DeserializeCoreSceneSettings(root["sceneSettings"]);
    }

    std::unordered_map<u32, entt::entity> idMap;
    std::vector<std::pair<entt::entity, u32>> pendingParents;
    std::unordered_map<std::string, std::unordered_set<i32>> usedMeshIndicesPerModel;

    for (const auto& e : root["entities"]) {
        entt::entity created = DeserializeEntityFromJson(reg, e, &usedMeshIndicesPerModel);
        if (e.contains("id") && e["id"].is_number_unsigned()) {
            idMap[e["id"].get<u32>()] = created;
        }
        if (e.contains("parentId") && e["parentId"].is_number_unsigned()) {
            pendingParents.emplace_back(created, e["parentId"].get<u32>());
        }
    }

    for (const auto& [child, savedParentId] : pendingParents) {
        auto it = idMap.find(savedParentId);
        if (it == idMap.end()) continue;
        entt::entity parent = it->second;
        if (parent == child || !reg->valid(parent) || !reg->valid(child)) continue;

        reg->emplace_or_replace<ParentComponent>(child, ParentComponent{ parent });
        reg->get_or_emplace<ChildrenComponent>(parent).children.push_back(child);
    }

    // Restore Mathematical Ocean if saved as active in this scene
    if (applyCoreSettings && root.contains("ocean") && root["ocean"].is_object()) {
        const auto& jo = root["ocean"];
        auto& ocean = Procedural::StrataOceanSystem::Get();
        ocean.config.gridResolution   = jo.value("gridResolution", 64u);
        ocean.config.worldSize        = jo.value("worldSize", 60.0f);
        ocean.config.waterLevelY      = jo.value("waterLevelY", 0.0f);
        ocean.config.windSpeed        = jo.value("windSpeed", 12.0f);
        ocean.config.windDirectionDeg = jo.value("windDirectionDeg", 28.0f);
        ocean.config.choppiness       = jo.value("choppiness", 0.72f);
        ocean.config.amplitudeScale   = jo.value("amplitudeScale", 1.0f);
        ocean.config.timeScale        = jo.value("timeScale", 1.0f);
        ocean.config.seed             = jo.value("seed", 2026u);
        ocean.config.animateInEditor  = jo.value("animateInEditor", true);
        ocean.config.enableBuoyancy   = jo.value("enableBuoyancy", true);
        ocean.RebuildSpectrum();
        if (jo.value("active", false)) {
            std::vector<entt::entity> oldOceans;
            for (auto [oe, otag] : reg->view<TagComponent>().each()) {
                if (otag.tag == "Ocean") oldOceans.push_back(oe);
            }
            for (auto oe : oldOceans) if (reg->valid(oe)) reg->destroy(oe);
            ocean.SpawnOrRebuildOcean(*reg);
        }
    }
}

inline bool LoadSceneFromJsonString(entt::registry* reg, const std::string& jsonText) {
    if (!reg || jsonText.empty()) return false;
    try {
        nlohmann::json root = nlohmann::json::parse(jsonText);
        DeserializeJsonToRegistry(reg, root, true);
        return true;
    } catch (...) {
        return false;
    }
}

inline bool LoadSceneFromFile(entt::registry* reg, const std::string& path) {
    if (!reg || path.empty()) return false;
    std::ifstream in(path);
    if (!in.is_open()) return false;
    try {
        nlohmann::json root;
        in >> root;
        DeserializeJsonToRegistry(reg, root, true);
        return true;
    } catch (...) {
        return false;
    }
}

inline bool SaveSceneToFile(entt::registry* reg, const std::string& path) {
    if (!reg || path.empty()) return false;
    namespace fs = std::filesystem;
    fs::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << SerializeRegistryToJson(reg, true).dump(2);
    return true;
}

} // namespace StrataEngine::Assets::SceneCodec
