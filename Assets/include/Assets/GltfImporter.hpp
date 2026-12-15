#pragma once

#include "Assets/AssetTypes.hpp"
#include <string>

namespace StrataEngine::Assets {

class GltfImporter {
public:
    GltfImporter() = default;
    ~GltfImporter() = default;

    bool Load(const std::string& path, SceneAsset* outScene, std::string* outError = nullptr);
};

} // namespace StrataEngine::Assets
