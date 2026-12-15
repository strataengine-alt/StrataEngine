#pragma once

#include "Assets/AssetTypes.hpp"
#include "Core/ECS.hpp"
#include <string>

namespace StrataEngine::Assets {

class SceneSerializer {
public:
    static bool Save(const std::string& path, entt::registry* registry);
    static bool Load(const std::string& path, entt::registry* registry);
    static bool ImportGLTF(const std::string& path, SceneAsset* scene);
};

} // namespace StrataEngine::Assets
