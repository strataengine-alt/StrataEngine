#include "Assets/SceneSerializer.hpp"
#include "Assets/GltfImporter.hpp"
#include <exception>
#include <fstream>
#include <nlohmann/json.hpp>

namespace StrataEngine::Assets {

using json = nlohmann::json;

namespace {

bool ReadVec3(const json& obj, const char* key, Vec3& out) {
    if (!obj.contains(key)) return false;
    const auto& arr = obj[key];
    if (!arr.is_array() || arr.size() != 3) return false;
    if (!arr[0].is_number() || !arr[1].is_number() || !arr[2].is_number()) return false;
    out = Vec3(arr[0].get<f32>(), arr[1].get<f32>(), arr[2].get<f32>());
    return true;
}

} // namespace

bool SceneSerializer::Save(const std::string& path, entt::registry* registry) {
    if (!registry || path.empty()) return false;

    try {
        json sceneJson;
        sceneJson["entities"] = json::array();

        auto view = registry->view<TransformComponent, TagComponent>();
        for (auto [entity, transform, tag] : view.each()) {
            json entityJson;
            entityJson["name"] = tag.name;
            entityJson["id"]   = static_cast<u32>(entt::to_integral(entity));
            entityJson["transform"] = {
                {"position", {transform.position.x, transform.position.y, transform.position.z}},
                {"rotation", {transform.rotation.x, transform.rotation.y, transform.rotation.z}},
                {"scale",    {transform.scale.x,    transform.scale.y,    transform.scale.z}}
            };
            if (auto* nc = registry->try_get<NodeCodeComponent>(entity)) {
                entityJson["nodeCode"] = {
                    {"graphPath", nc->graphPath},
                    {"enabled",   nc->enabled},
                    {"autoStart", nc->autoStart}
                };
            }
            sceneJson["entities"].push_back(std::move(entityJson));
        }

        std::ofstream file(path);
        if (!file.is_open()) return false;

        file << sceneJson.dump(4);
        return file.good();
    } catch (const std::exception&) {
        return false;
    }
}

bool SceneSerializer::Load(const std::string& path, entt::registry* registry) {
    if (!registry || path.empty()) return false;

    try {
        std::ifstream file(path);
        if (!file.is_open()) return false;

        json sceneJson;
        file >> sceneJson;

        if (!sceneJson.is_object()) return false;

        registry->clear();

        if (sceneJson.contains("entities") && sceneJson["entities"].is_array()) {
            for (const auto& entityJson : sceneJson["entities"]) {
                if (!entityJson.is_object()) continue;

                entt::entity entity = registry->create();

                auto& tag = registry->emplace<TagComponent>(entity);
                tag.name = entityJson.value("name", std::string("Entity"));

                auto& transform = registry->emplace<TransformComponent>(entity);
                if (entityJson.contains("transform") && entityJson["transform"].is_object()) {
                    const auto& t = entityJson["transform"];
                    ReadVec3(t, "position", transform.position);
                    ReadVec3(t, "rotation", transform.rotation);
                    ReadVec3(t, "scale",    transform.scale);
                }

                if (entityJson.contains("nodeCode") && entityJson["nodeCode"].is_object()) {
                    const auto& ncJson = entityJson["nodeCode"];
                    auto& nc = registry->emplace<NodeCodeComponent>(entity);
                    nc.graphPath = ncJson.value("graphPath", std::string(""));
                    nc.enabled   = ncJson.value("enabled", true);
                    nc.autoStart = ncJson.value("autoStart", true);
                }
            }
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool SceneSerializer::ImportGLTF(const std::string& path, SceneAsset* scene) {
    GltfImporter importer;
    return importer.Load(path, scene);
}

} // namespace StrataEngine::Assets
