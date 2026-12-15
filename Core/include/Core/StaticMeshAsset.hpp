#pragma once

#include "Core/Types.hpp"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <string>

namespace StrataEngine {

struct StaticMeshAsset {
    std::string name;
    std::string sourceModelPath;
    i32         meshIndex = 0;

    Vec3 boundsMin = Vec3(-0.5f, -0.5f, -0.5f);
    Vec3 boundsMax = Vec3( 0.5f,  0.5f,  0.5f);

    std::string defaultMaterialPath;

    Vec3 GetBoundsSize() const noexcept {
        return Vec3(
            boundsMax.x - boundsMin.x,
            boundsMax.y - boundsMin.y,
            boundsMax.z - boundsMin.z
        );
    }

    Vec3 GetBoundsCenter() const noexcept {
        return Vec3(
            (boundsMin.x + boundsMax.x) * 0.5f,
            (boundsMin.y + boundsMax.y) * 0.5f,
            (boundsMin.z + boundsMax.z) * 0.5f
        );
    }
};

inline bool SaveStaticMeshToFile(const StaticMeshAsset& asset, const std::string& path) {
    namespace fs = std::filesystem;
    fs::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
    }

    nlohmann::json j;
    j["format"]              = "StrataStaticMesh";
    j["version"]             = 1;
    j["name"]                = asset.name;
    j["sourceModelPath"]     = asset.sourceModelPath;
    j["meshIndex"]           = asset.meshIndex;
    j["boundsMin"]           = { asset.boundsMin.x, asset.boundsMin.y, asset.boundsMin.z };
    j["boundsMax"]           = { asset.boundsMax.x, asset.boundsMax.y, asset.boundsMax.z };
    j["defaultMaterialPath"] = asset.defaultMaterialPath;

    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << j.dump(2);
    return true;
}

inline bool LoadStaticMeshFromFile(const std::string& path, StaticMeshAsset& outAsset) {
    std::ifstream in(path);
    if (!in.is_open()) return false;

    try {
        nlohmann::json j;
        in >> j;

        outAsset = StaticMeshAsset{};
        outAsset.name                = j.value("name", std::filesystem::path(path).stem().string());
        outAsset.sourceModelPath     = j.value("sourceModelPath", std::string(""));
        outAsset.meshIndex           = j.value("meshIndex", 0);
        outAsset.defaultMaterialPath = j.value("defaultMaterialPath", std::string(""));

        if (j.contains("boundsMin") && j["boundsMin"].is_array() && j["boundsMin"].size() == 3) {
            outAsset.boundsMin = Vec3(j["boundsMin"][0], j["boundsMin"][1], j["boundsMin"][2]);
        }
        if (j.contains("boundsMax") && j["boundsMax"].is_array() && j["boundsMax"].size() == 3) {
            outAsset.boundsMax = Vec3(j["boundsMax"][0], j["boundsMax"][1], j["boundsMax"][2]);
        }
        return !outAsset.sourceModelPath.empty();
    } catch (...) {
        return false;
    }
}

} // namespace StrataEngine
