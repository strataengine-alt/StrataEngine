#pragma once

#include "Assets/AssetRegistry.hpp"
#include "Core/ECS.hpp"
#include "Core/Types.hpp"

#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>

namespace StrataEngine::Assets {

class MaterialAssetManager {
public:
    static bool SaveMaterialToFile(const MaterialComponent& mat, const std::string& path) {
        if (path.empty()) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path p(path);
        if (p.has_parent_path()) {
            fs::create_directories(p.parent_path(), ec);
        }

        nlohmann::json j = {
            {"name",                     p.stem().string()},
            {"albedo",                   { mat.albedo.x, mat.albedo.y, mat.albedo.z }},
            {"metallic",                 mat.metallic},
            {"roughness",                mat.roughness},
            {"emissive",                 { mat.emissive.x, mat.emissive.y, mat.emissive.z }},
            {"emissiveIntensity",        mat.emissiveIntensity},
            {"lobeModel",                static_cast<u32>(mat.lobeModel)},
            {"sheenColor",               { mat.sheenColor.x, mat.sheenColor.y, mat.sheenColor.z }},
            {"secondaryRoughness",       mat.secondaryRoughness},
            {"clearcoatWeight",          mat.clearcoatWeight},
            {"clearcoatF0",              mat.clearcoatF0},
            {"anisotropy",               mat.anisotropy},
            {"anisotropyAngle",          mat.anisotropyAngle},
            {"porosity",                 mat.porosity},
            {"albedoMapPath",            mat.albedoMapPath},
            {"normalMapPath",            mat.normalMapPath},
            {"metallicRoughnessMapPath", mat.metallicRoughnessMapPath},
            {"uvTiling",                 { mat.uvTiling.x, mat.uvTiling.y }},
            {"uvOffset",                 { mat.uvOffset.x, mat.uvOffset.y }},
            {"uvRotationDeg",            mat.uvRotationDeg},
            {"specular",                 mat.specular},
            {"ambientOcclusion",         mat.ambientOcclusion},
            {"opacityMaskClip",          mat.opacityMaskClip},
            {"opacity",                  mat.opacity},
            {"ior",                      mat.ior},
            {"blendMode",                mat.blendMode},
            {"shadingModel",             mat.shadingModel},
            {"twoSided",                 mat.twoSided},
            {"colorHueShift",            mat.colorHueShift},
            {"colorSaturation",          mat.colorSaturation},
            {"colorBrightness",          mat.colorBrightness},
            {"colorContrast",            mat.colorContrast},
            {"colorGamma",               mat.colorGamma},
            {"colorTemperature",         mat.colorTemperature},
            {"colorTint",                mat.colorTint},
            {"colorInvert",              mat.colorInvert}
        };

        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << j.dump(2);
        return true;
    }

    // Phase 5: Save a lightweight Material Instance (.smatinst.json) inheriting from a Master .smat.json
    // Instant 0ms parameter overrides with persistent GUID parent resolution!
    static bool SaveMaterialInstanceToFile(
        const MaterialComponent& mat,
        const std::string& parentMasterPath,
        const std::string& outInstancePath)
    {
        if (outInstancePath.empty()) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path p(outInstancePath);
        if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);

        nlohmann::json j = {
            {"format",             "StrataMaterialInstance"},
            {"version",            1},
            {"name",               p.stem().string()},
            {"parentMaterialPath", parentMasterPath},
            {"parentMaterialGuid", AssetRegistry::Get().GetOrRegisterGuid(parentMasterPath)},
            {"overrides", {
                {"albedo",                   { mat.albedo.x, mat.albedo.y, mat.albedo.z }},
                {"metallic",                 mat.metallic},
                {"roughness",                mat.roughness},
                {"emissive",                 { mat.emissive.x, mat.emissive.y, mat.emissive.z }},
                {"emissiveIntensity",        mat.emissiveIntensity},
                {"opacity",                  mat.opacity},
                {"ior",                      mat.ior},
                {"blendMode",                mat.blendMode},
                {"shadingModel",             mat.shadingModel},
                {"twoSided",                 mat.twoSided},
                {"albedoMapPath",            mat.albedoMapPath},
                {"normalMapPath",            mat.normalMapPath},
                {"metallicRoughnessMapPath", mat.metallicRoughnessMapPath},
                {"uvTiling",                 { mat.uvTiling.x, mat.uvTiling.y }}
            }}
        };
        std::ofstream out(outInstancePath);
        if (!out.is_open()) return false;
        out << j.dump(2);
        return true;
    }

    static bool LoadMaterialFromFile(const std::string& path, MaterialComponent& outMat) {
        if (path.empty()) return false;
        std::ifstream in(path);
        if (!in.is_open()) return false;

        try {
            nlohmann::json j;
            in >> j;

            // Phase 5: If this is a Material Instance (.smatinst.json), load parent Master first then apply overrides!
            if (j.value("format", "") == "StrataMaterialInstance") {
                const std::string parentPath = AssetRegistry::Get().ResolvePath(
                    j.value("parentMaterialGuid", ""),
                    j.value("parentMaterialPath", ""));
                if (!parentPath.empty() && parentPath != path) {
                    LoadMaterialFromFile(parentPath, outMat);
                }
                if (j.contains("overrides") && j["overrides"].is_object()) {
                    const auto& ov = j["overrides"];
                    if (ov.contains("albedo") && ov["albedo"].is_array() && ov["albedo"].size() == 3)
                        outMat.albedo = Vec3(ov["albedo"][0], ov["albedo"][1], ov["albedo"][2]);
                    if (ov.contains("metallic"))          outMat.metallic          = ov["metallic"].get<f32>();
                    if (ov.contains("roughness"))         outMat.roughness         = ov["roughness"].get<f32>();
                    if (ov.contains("emissive") && ov["emissive"].is_array() && ov["emissive"].size() == 3)
                        outMat.emissive = Vec3(ov["emissive"][0], ov["emissive"][1], ov["emissive"][2]);
                    if (ov.contains("emissiveIntensity")) outMat.emissiveIntensity = ov["emissiveIntensity"].get<f32>();
                    if (ov.contains("opacity"))           outMat.opacity           = ov["opacity"].get<f32>();
                    if (ov.contains("ior"))               outMat.ior               = ov["ior"].get<f32>();
                    if (ov.contains("blendMode"))         outMat.blendMode         = ov["blendMode"].get<u32>();
                    if (ov.contains("shadingModel"))      outMat.shadingModel      = ov["shadingModel"].get<u32>();
                    if (ov.contains("twoSided"))          outMat.twoSided          = ov["twoSided"].get<bool>();
                    if (ov.contains("albedoMapPath"))     outMat.albedoMapPath     = ov["albedoMapPath"].get<std::string>();
                    if (ov.contains("normalMapPath"))     outMat.normalMapPath     = ov["normalMapPath"].get<std::string>();
                    if (ov.contains("metallicRoughnessMapPath")) outMat.metallicRoughnessMapPath = ov["metallicRoughnessMapPath"].get<std::string>();
                    if (ov.contains("uvTiling") && ov["uvTiling"].is_array() && ov["uvTiling"].size() == 2)
                        outMat.uvTiling = Vec2(ov["uvTiling"][0], ov["uvTiling"][1]);
                }
                outMat.materialAssetPath = path;
                return true;
            }

            if (j.contains("albedo") && j["albedo"].is_array() && j["albedo"].size() == 3) {
                outMat.albedo = Vec3(j["albedo"][0], j["albedo"][1], j["albedo"][2]);
            }
            outMat.metallic  = j.value("metallic", 0.1f);
            outMat.roughness = j.value("roughness", 0.5f);
            if (j.contains("emissive") && j["emissive"].is_array() && j["emissive"].size() == 3) {
                outMat.emissive = Vec3(j["emissive"][0], j["emissive"][1], j["emissive"][2]);
            }
            outMat.emissiveIntensity = j.value("emissiveIntensity", 0.0f);
            outMat.lobeModel         = static_cast<MaterialComponent::LobeModel>(j.value("lobeModel", 0u));
            if (j.contains("sheenColor") && j["sheenColor"].is_array() && j["sheenColor"].size() == 3) {
                outMat.sheenColor = Vec3(j["sheenColor"][0], j["sheenColor"][1], j["sheenColor"][2]);
            }
            outMat.secondaryRoughness       = j.value("secondaryRoughness", 0.25f);
            outMat.clearcoatWeight          = j.value("clearcoatWeight", 0.85f);
            outMat.clearcoatF0              = j.value("clearcoatF0", 0.04f);
            outMat.anisotropy               = j.value("anisotropy", 0.65f);
            outMat.anisotropyAngle          = j.value("anisotropyAngle", 0.0f);
            outMat.porosity                 = j.value("porosity", 0.5f);
            outMat.albedoMapPath            = j.value("albedoMapPath", "");
            outMat.normalMapPath            = j.value("normalMapPath", "");
            outMat.metallicRoughnessMapPath = j.value("metallicRoughnessMapPath", "");
            if (j.contains("uvTiling") && j["uvTiling"].is_array() && j["uvTiling"].size() == 2) {
                outMat.uvTiling = Vec2(j["uvTiling"][0], j["uvTiling"][1]);
            }
            if (j.contains("uvOffset") && j["uvOffset"].is_array() && j["uvOffset"].size() == 2) {
                outMat.uvOffset = Vec2(j["uvOffset"][0], j["uvOffset"][1]);
            }
            outMat.uvRotationDeg    = j.value("uvRotationDeg", 0.0f);
            outMat.specular         = j.value("specular", 0.5f);
            outMat.ambientOcclusion = j.value("ambientOcclusion", 1.0f);
            outMat.opacityMaskClip  = j.value("opacityMaskClip", 0.3333f);
            outMat.opacity          = j.value("opacity", 1.0f);
            outMat.ior              = j.value("ior", 1.52f);
            outMat.blendMode        = j.value("blendMode", 0u);
            outMat.shadingModel     = j.value("shadingModel", 0u);
            outMat.twoSided         = j.value("twoSided", false);
            outMat.colorHueShift    = j.value("colorHueShift", 0.0f);
            outMat.colorSaturation  = j.value("colorSaturation", 1.0f);
            outMat.colorBrightness  = j.value("colorBrightness", 0.0f);
            outMat.colorContrast    = j.value("colorContrast", 1.0f);
            outMat.colorGamma       = j.value("colorGamma", 1.0f);
            outMat.colorTemperature = j.value("colorTemperature", 0.0f);
            outMat.colorTint        = j.value("colorTint", 0.0f);
            outMat.colorInvert      = j.value("colorInvert", 0.0f);
            outMat.materialAssetPath        = path;
            return true;
        } catch (...) {
            return false;
        }
    }

    static u32 SyncMaterialAcrossRegistry(entt::registry* reg, const std::string& assetPath, const MaterialComponent& source) {
        if (!reg || assetPath.empty()) return 0u;
        u32 updated = 0u;
        for (auto [entity, mat] : reg->view<MaterialComponent>().each()) {
            if (mat.materialAssetPath == assetPath) {
                mat = source;
                mat.materialAssetPath = assetPath;
                updated++;
            }
        }
        return updated;
    }

    enum class TextureSemantic : u8 {
        Unknown = 0,
        Albedo,
        Normal,
        MetallicRoughnessPacked,
        Roughness,
        Metallic
    };

    static TextureSemantic ClassifyTextureByFilename(const std::string& path) {
        std::string stem = std::filesystem::path(path).stem().string();
        std::string low;
        low.reserve(stem.size());
        for (unsigned char c : stem) low.push_back(static_cast<char>(std::tolower(c)));

        auto has = [&](const char* tok) { return low.find(tok) != std::string::npos; };
        auto ends = [&](const char* suf) {
            const size_t n = std::strlen(suf);
            return low.size() >= n && low.compare(low.size() - n, n, suf) == 0;
        };

        if (has("normal") || has("norm") || has("nrm") || has("bump") || ends("_n") || ends("-n"))
            return TextureSemantic::Normal;
        if (has("metallicroughness") || has("metalrough") || has("roughmetal") || has("_orm") || has("_arm") || ends("orm") || ends("arm"))
            return TextureSemantic::MetallicRoughnessPacked;
        if (has("roughness") || has("rough") || has("gloss") || ends("_r") || ends("-r"))
            return TextureSemantic::Roughness;
        if (has("metallic") || has("metalness") || has("metal") || ends("_m") || ends("-m"))
            return TextureSemantic::Metallic;
        if (has("albedo") || has("basecolor") || has("base_color") || has("diffuse") || has("diff") || has("color") || has("col") || ends("_bc") || ends("_d") || ends("_c"))
            return TextureSemantic::Albedo;
        return TextureSemantic::Unknown;
    }

    // Auto-assigns Albedo, Normal, and Roughness/Metallic textures from a folder or list of files by naming convention
    // and calibrates metallic/roughness factors so PBR maps read accurately (0..100%)
    static u32 AutoAssignTexturesFromFolder(MaterialComponent& mat, const std::string& referencePath) {
        if (referencePath.empty()) return 0u;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path refP(referencePath);
        fs::path dir = fs::is_directory(refP, ec) ? refP : refP.parent_path();
        if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return 0u;

        // Extract optional prefix before first '_' to prefer sibling textures of the same material set
        std::string refPrefix;
        if (!fs::is_directory(refP, ec)) {
            std::string st = refP.stem().string();
            for (auto& c : st) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const size_t uPos = st.find('_');
            if (uPos != std::string::npos && uPos >= 2) refPrefix = st.substr(0, uPos + 1);
        }

        std::string foundAlbedo, foundNormal, foundORM, foundRough, foundMetal;
        auto scanPass = [&](bool requirePrefix) {
            for (const auto& entry : fs::directory_iterator(dir, ec)) {
                if (!entry.is_regular_file()) continue;
                std::string ext = entry.path().extension().string();
                for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".bmp") continue;

                std::string st = entry.path().stem().string();
                for (auto& c : st) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (requirePrefix && !refPrefix.empty() && st.rfind(refPrefix, 0) != 0) continue;

                const std::string full = entry.path().string();
                switch (ClassifyTextureByFilename(full)) {
                    case TextureSemantic::Albedo:                  if (foundAlbedo.empty()) foundAlbedo = full; break;
                    case TextureSemantic::Normal:                  if (foundNormal.empty()) foundNormal = full; break;
                    case TextureSemantic::MetallicRoughnessPacked: if (foundORM.empty())    foundORM    = full; break;
                    case TextureSemantic::Roughness:               if (foundRough.empty())  foundRough  = full; break;
                    case TextureSemantic::Metallic:                if (foundMetal.empty())  foundMetal  = full; break;
                    default: break;
                }
            }
        };

        if (!refPrefix.empty()) scanPass(true);
        scanPass(false);

        u32 assigned = 0u;
        if (!foundAlbedo.empty() && mat.albedoMapPath.empty()) {
            mat.albedoMapPath = foundAlbedo;
            mat.albedo = Vec3(1.0f, 1.0f, 1.0f); // Neutral tint so albedo texture shows true color
            assigned++;
        }
        if (!foundNormal.empty() && mat.normalMapPath.empty()) {
            mat.normalMapPath = foundNormal;
            assigned++;
        }
        if (!foundORM.empty() && mat.metallicRoughnessMapPath.empty()) {
            mat.metallicRoughnessMapPath = foundORM;
            mat.roughness = 1.0f; // Let ORM G-channel drive full 0..1 roughness
            mat.metallic  = 1.0f; // Let ORM B-channel drive full 0..1 metallic
            assigned++;
        } else if (!foundRough.empty() && mat.metallicRoughnessMapPath.empty()) {
            mat.metallicRoughnessMapPath = foundRough;
            mat.roughness = 1.0f; // Let grayscale roughness map G-channel drive roughness
            // Keep mat.metallic low if no metallic map exists so roughness isn't misread as metal
            if (foundMetal.empty()) mat.metallic = 0.0f;
            else mat.metallic = 1.0f;
            assigned++;
        } else if (!foundMetal.empty() && mat.metallicRoughnessMapPath.empty()) {
            mat.metallicRoughnessMapPath = foundMetal;
            mat.metallic = 1.0f;
            assigned++;
        }
        return assigned;
    }
};

} // namespace StrataEngine::Assets
