#pragma once

#include "Core/Types.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>

namespace StrataEngine::Assets {

// Piccolo / GAMES104-inspired Asset Metadata (.smeta.json)
// Provides a stable 64-bit GUID and per-asset import/cooking flags (meshoptimizer, KTX2, VRM).
struct AssetMeta {
    u64         guid              = 0;
    std::string assetType         = "Unknown"; // Mesh, Texture, Material, SpriteFlipbook, Anim3D, Rig, GeoGraph, Scene, Audio
    std::string sourceRelativePath;
    bool        optimizeMesh      = true;  // meshoptimizer vertex cache + overdraw + fetch
    bool        generateLods      = true;
    bool        compressKtx2      = false; // Basis Universal KTX2 cooking
    bool        isVrmHumanoid     = false;
    u32         vertexCount       = 0;
    u32         triangleCount     = 0;

    static u64 HashPathToGuid(const std::string& path) noexcept {
        u64 h = 14695981039346656037ull;
        for (unsigned char c : path) {
            h ^= static_cast<u64>(std::tolower(c));
            h *= 1099511628211ull;
        }
        return h ? h : 1ull;
    }

    static std::string DetectAssetType(const std::filesystem::path& p) {
        std::string fn = p.filename().string();
        std::transform(fn.begin(), fn.end(), fn.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (fn.ends_with(".smat.json"))    return "Material";
        if (fn.ends_with(".sflip.json"))   return "SpriteFlipbook";
        if (fn.ends_with(".sanim3d.json")) return "Anim3D";
        if (fn.ends_with(".srig.json"))    return "RigGraph";
        if (fn.ends_with(".sskel.json"))   return "Skeleton";
        if (fn.ends_with(".sgeo.json"))    return "GeoGraph";
        if (fn.ends_with(".snc.json"))     return "LogicGraph";
        if (fn.ends_with(".svfx.json"))    return "VFX";
        if (fn.ends_with(".strata.json"))  return "Scene";
        if (fn.ends_with(".vrm"))          return "VRM_Avatar";
        if (fn.ends_with(".glb") || fn.ends_with(".gltf") || fn.ends_with(".fbx") || fn.ends_with(".obj")) return "Mesh";
        if (fn.ends_with(".png") || fn.ends_with(".jpg") || fn.ends_with(".jpeg") || fn.ends_with(".ktx2") || fn.ends_with(".hdr")) return "Texture";
        if (fn.ends_with(".wav") || fn.ends_with(".ogg") || fn.ends_with(".mp3")) return "Audio";
        return "Generic";
    }

    static std::filesystem::path GetMetaPath(const std::filesystem::path& assetPath) {
        return std::filesystem::path(assetPath.string() + ".smeta.json");
    }

    static AssetMeta LoadOrCreate(const std::filesystem::path& assetPath, const std::string& relPath = "") {
        const auto metaPath = GetMetaPath(assetPath);
        AssetMeta meta{};
        if (std::filesystem::exists(metaPath)) {
            std::ifstream in(metaPath);
            if (in.is_open()) {
                try {
                    nlohmann::json j;
                    in >> j;
                    meta.guid               = j.value("guid", 0ull);
                    meta.assetType          = j.value("assetType", DetectAssetType(assetPath));
                    meta.sourceRelativePath = j.value("sourceRelativePath", relPath);
                    meta.optimizeMesh       = j.value("optimizeMesh", true);
                    meta.generateLods       = j.value("generateLods", true);
                    meta.compressKtx2       = j.value("compressKtx2", false);
                    meta.isVrmHumanoid      = j.value("isVrmHumanoid", false);
                    meta.vertexCount        = j.value("vertexCount", 0u);
                    meta.triangleCount      = j.value("triangleCount", 0u);
                    if (meta.guid != 0) return meta;
                } catch (...) {}
            }
        }
        const std::string key = relPath.empty() ? assetPath.generic_string() : relPath;
        meta.guid               = HashPathToGuid(key);
        meta.assetType          = DetectAssetType(assetPath);
        meta.sourceRelativePath = key;
        meta.isVrmHumanoid      = (meta.assetType == "VRM_Avatar");
        meta.Save(assetPath);
        return meta;
    }

    bool Save(const std::filesystem::path& assetPath) const {
        nlohmann::json j = {
            { "guid", guid },
            { "assetType", assetType },
            { "sourceRelativePath", sourceRelativePath },
            { "optimizeMesh", optimizeMesh },
            { "generateLods", generateLods },
            { "compressKtx2", compressKtx2 },
            { "isVrmHumanoid", isVrmHumanoid },
            { "vertexCount", vertexCount },
            { "triangleCount", triangleCount }
        };
        std::ofstream out(GetMetaPath(assetPath));
        if (!out.is_open()) return false;
        out << j.dump(2);
        return true;
    }
};

} // namespace StrataEngine::Assets
