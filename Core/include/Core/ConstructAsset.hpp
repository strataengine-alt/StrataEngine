#pragma once

#include "Core/CollisionProfile.hpp"
#include "Core/Types.hpp"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace StrataEngine {

enum class ConstructComponentType : u8 {
    SceneRoot        = 0,
    StaticMesh       = 1,
    Collider         = 2,
    PointLight       = 3,
    AudioSource      = 4,
    SpotLight        = 5,
    DirectionalLight = 6
};

enum class ConstructColliderShape : u8 {
    Box     = 0,
    Sphere  = 1,
    Capsule = 2,
    Mesh    = 3
};

inline const char* ConstructComponentTypeName(ConstructComponentType t) noexcept {
    switch (t) {
        case ConstructComponentType::SceneRoot:        return "SceneRoot";
        case ConstructComponentType::StaticMesh:       return "StaticMesh";
        case ConstructComponentType::Collider:         return "Collider";
        case ConstructComponentType::PointLight:       return "PointLight";
        case ConstructComponentType::AudioSource:      return "AudioSource";
        case ConstructComponentType::SpotLight:        return "SpotLight";
        case ConstructComponentType::DirectionalLight: return "DirectionalLight";
        default:                                       return "SceneRoot";
    }
}

inline bool IsConstructLightType(ConstructComponentType t) noexcept {
    return t == ConstructComponentType::PointLight ||
           t == ConstructComponentType::SpotLight ||
           t == ConstructComponentType::DirectionalLight;
}

struct ConstructComponentDesc {
    std::string            id   = "Root";
    std::string            name = "Root";
    std::string            parentId;
    ConstructComponentType type = ConstructComponentType::StaticMesh;

    Vec3 localPosition = Vec3::Zero();
    Vec3 localRotation = Vec3::Zero(); // Degrees (Pitch, Yaw, Roll)
    Vec3 localScale    = Vec3::One();

    // StaticMesh
    std::string meshPath;
    std::string materialPath;
    Vec3        albedo     = Vec3(0.75f, 0.78f, 0.85f);
    f32         metallic   = 0.1f;
    f32         roughness  = 0.5f;
    bool        castShadow = true;

    // Collider & Physics
    ConstructColliderShape colliderShape   = ConstructColliderShape::Box;
    Vec3                   boxSize         = Vec3::One();
    f32                    sphereRadius    = 0.5f;
    f32                    capsuleHeight   = 2.0f;
    f32                    capsuleRadius   = 0.5f;
    Vec3                   colliderCenter  = Vec3::Zero();
    bool                   simulatePhysics = false;
    bool                   isStatic        = false;
    bool                   isKinematic     = false;
    f32                    mass            = 1.0f;
    f32                    friction        = 0.5f;
    f32                    restitution     = 0.0f;
    CollisionProfile       collision{};

    // Light (PointLight / SpotLight / DirectionalLight)
    Vec3 lightColor      = Vec3(1.0f, 0.98f, 0.92f);
    f32  lightIntensity  = 2.0f;
    f32  lightRadius     = 8.0f;
    f32  spotAngle       = 45.0f;
    f32  spotInnerAngle  = 30.0f;
    bool lightCastShadow = true;

    // AudioSource
    std::string audioClipPath = "Content/Audio/sfx.wav";
    f32         audioVolume   = 1.0f;
    bool        audioLoop     = false;
    bool        audioSpatial  = true;
};

struct ConstructVariableDesc {
    std::string name          = "NewVar";
    std::string typeName      = "Float"; // Float, Int, Bool, Vector, Rotator, String
    f32         floatVal      = 0.0f;
    i32         intVal        = 0;
    bool        boolVal       = false;
    Vec3        vecVal        = Vec3::Zero();
    std::string strVal;
    bool        exposeOnSpawn = true;
};

struct ConstructLifecycleSettings {
    f32  initialLifeSpan      = 0.0f; // 0 = infinite
    bool startWithTickEnabled = true;
    bool autoStartNodeCode    = true;
};

struct ConstructAsset {
    std::string constructName = "NewConstruct";
    std::string baseType      = "Actor";
    std::vector<std::string> tags;
    ConstructLifecycleSettings lifecycle{};
    std::vector<ConstructComponentDesc> components;
    std::vector<ConstructVariableDesc>  variables;
    std::string nodeCodeGraphPath;
    nlohmann::json embeddedNodeGraph = nlohmann::json::object();

    static ConstructAsset CreateDefault(const std::string& name = "NewConstruct") {
        ConstructAsset asset{};
        asset.constructName = name;

        ConstructComponentDesc meshComp{};
        meshComp.id   = "root_mesh";
        meshComp.name = "StaticMesh";
        meshComp.type = ConstructComponentType::StaticMesh;
        asset.components.push_back(meshComp);

        ConstructComponentDesc colComp{};
        colComp.id       = "root_collider";
        colComp.name     = "BoxCollider";
        colComp.parentId = "root_mesh";
        colComp.type     = ConstructComponentType::Collider;
        colComp.collision.ApplyPreset(CollisionPreset::BlockAllDynamic);
        asset.components.push_back(colComp);

        return asset;
    }
};

inline nlohmann::json SerializeCollisionProfile(const CollisionProfile& cp) {
    nlohmann::json resp = nlohmann::json::object();
    for (size_t i = 0; i < kCollisionChannelCount; ++i) {
        auto ch = static_cast<CollisionChannel>(i);
        resp[CollisionChannelName(ch)] = static_cast<u32>(cp.responses[i]);
    }
    return {
        {"preset",                   static_cast<u32>(cp.preset)},
        {"objectChannel",            static_cast<u32>(cp.objectChannel)},
        {"generateOverlapEvents",    cp.generateOverlapEvents},
        {"notifyRigidBodyCollision", cp.notifyRigidBodyCollision},
        {"responses",                resp}
    };
}

inline CollisionProfile DeserializeCollisionProfile(const nlohmann::json& j) {
    CollisionProfile cp{};
    cp.ApplyPreset(static_cast<CollisionPreset>(j.value("preset", 0u)));
    cp.objectChannel            = static_cast<CollisionChannel>(j.value("objectChannel", static_cast<u32>(cp.objectChannel)));
    cp.generateOverlapEvents    = j.value("generateOverlapEvents", cp.generateOverlapEvents);
    cp.notifyRigidBodyCollision = j.value("notifyRigidBodyCollision", cp.notifyRigidBodyCollision);
    if (j.contains("responses") && j["responses"].is_object()) {
        const auto& rj = j["responses"];
        for (size_t i = 0; i < kCollisionChannelCount; ++i) {
            auto ch = static_cast<CollisionChannel>(i);
            const char* key = CollisionChannelName(ch);
            if (rj.contains(key)) {
                cp.responses[i] = static_cast<CollisionResponse>(rj[key].get<u32>());
            }
        }
    }
    return cp;
}

inline bool SaveConstructToFile(const ConstructAsset& asset, const std::string& path) {
    if (path.empty()) return false;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);

    nlohmann::json root;
    root["version"]           = 2;
    root["constructName"]     = asset.constructName;
    root["baseType"]          = asset.baseType;
    root["tags"]              = asset.tags;
    root["nodeCodeGraphPath"] = asset.nodeCodeGraphPath;
    root["lifecycle"] = {
        {"initialLifeSpan",      asset.lifecycle.initialLifeSpan},
        {"startWithTickEnabled", asset.lifecycle.startWithTickEnabled},
        {"autoStartNodeCode",    asset.lifecycle.autoStartNodeCode}
    };

    root["components"] = nlohmann::json::array();
    for (const auto& c : asset.components) {
        root["components"].push_back({
            {"id", c.id}, {"name", c.name}, {"parentId", c.parentId},
            {"type", static_cast<u32>(c.type)},
            {"localPosition", {c.localPosition.x, c.localPosition.y, c.localPosition.z}},
            {"localRotation", {c.localRotation.x, c.localRotation.y, c.localRotation.z}},
            {"localScale",    {c.localScale.x,    c.localScale.y,    c.localScale.z}},
            {"meshPath", c.meshPath}, {"materialPath", c.materialPath},
            {"albedo", {c.albedo.x, c.albedo.y, c.albedo.z}},
            {"metallic", c.metallic}, {"roughness", c.roughness}, {"castShadow", c.castShadow},
            {"colliderShape", static_cast<u32>(c.colliderShape)},
            {"boxSize", {c.boxSize.x, c.boxSize.y, c.boxSize.z}},
            {"sphereRadius", c.sphereRadius}, {"capsuleHeight", c.capsuleHeight}, {"capsuleRadius", c.capsuleRadius},
            {"colliderCenter", {c.colliderCenter.x, c.colliderCenter.y, c.colliderCenter.z}},
            {"simulatePhysics", c.simulatePhysics}, {"isStatic", c.isStatic}, {"isKinematic", c.isKinematic},
            {"mass", c.mass}, {"friction", c.friction}, {"restitution", c.restitution},
            {"collision", SerializeCollisionProfile(c.collision)},
            {"lightColor", {c.lightColor.x, c.lightColor.y, c.lightColor.z}},
            {"lightIntensity", c.lightIntensity}, {"lightRadius", c.lightRadius},
            {"spotAngle", c.spotAngle}, {"spotInnerAngle", c.spotInnerAngle},
            {"lightCastShadow", c.lightCastShadow},
            {"audioClipPath", c.audioClipPath}, {"audioVolume", c.audioVolume},
            {"audioLoop", c.audioLoop}, {"audioSpatial", c.audioSpatial}
        });
    }

    root["variables"] = nlohmann::json::array();
    for (const auto& v : asset.variables) {
        root["variables"].push_back({
            {"name", v.name}, {"typeName", v.typeName},
            {"floatVal", v.floatVal}, {"intVal", v.intVal}, {"boolVal", v.boolVal},
            {"vecVal", {v.vecVal.x, v.vecVal.y, v.vecVal.z}},
            {"strVal", v.strVal}, {"exposeOnSpawn", v.exposeOnSpawn}
        });
    }

    root["embeddedNodeGraph"] = asset.embeddedNodeGraph;

    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << root.dump(2);
    return true;
}

inline bool LoadConstructFromFile(const std::string& path, ConstructAsset& out) {
    std::ifstream in(path);
    if (!in.is_open()) return false;
    try {
        nlohmann::json root;
        in >> root;

        ConstructAsset asset{};
        asset.constructName     = root.value("constructName", std::filesystem::path(path).stem().string());
        asset.baseType          = root.value("baseType", "Actor");
        asset.nodeCodeGraphPath = root.value("nodeCodeGraphPath", "");
        if (root.contains("tags") && root["tags"].is_array()) {
            asset.tags = root["tags"].get<std::vector<std::string>>();
        }
        if (root.contains("lifecycle") && root["lifecycle"].is_object()) {
            const auto& lc = root["lifecycle"];
            asset.lifecycle.initialLifeSpan      = lc.value("initialLifeSpan", 0.0f);
            asset.lifecycle.startWithTickEnabled = lc.value("startWithTickEnabled", true);
            asset.lifecycle.autoStartNodeCode    = lc.value("autoStartNodeCode", true);
        }
        if (root.contains("components") && root["components"].is_array()) {
            for (const auto& cj : root["components"]) {
                ConstructComponentDesc c{};
                c.id       = cj.value("id", "Comp");
                c.name     = cj.value("name", c.id);
                c.parentId = cj.value("parentId", "");
                c.type     = static_cast<ConstructComponentType>(cj.value("type", 1u));
                if (cj.contains("localPosition") && cj["localPosition"].size() == 3)
                    c.localPosition = Vec3(cj["localPosition"][0], cj["localPosition"][1], cj["localPosition"][2]);
                if (cj.contains("localRotation") && cj["localRotation"].size() == 3)
                    c.localRotation = Vec3(cj["localRotation"][0], cj["localRotation"][1], cj["localRotation"][2]);
                if (cj.contains("localScale") && cj["localScale"].size() == 3)
                    c.localScale = Vec3(cj["localScale"][0], cj["localScale"][1], cj["localScale"][2]);
                c.meshPath     = cj.value("meshPath", "");
                c.materialPath = cj.value("materialPath", "");
                if (cj.contains("albedo") && cj["albedo"].size() == 3)
                    c.albedo = Vec3(cj["albedo"][0], cj["albedo"][1], cj["albedo"][2]);
                c.metallic      = cj.value("metallic", 0.1f);
                c.roughness     = cj.value("roughness", 0.5f);
                c.castShadow    = cj.value("castShadow", true);
                c.colliderShape = static_cast<ConstructColliderShape>(cj.value("colliderShape", 0u));
                if (cj.contains("boxSize") && cj["boxSize"].size() == 3)
                    c.boxSize = Vec3(cj["boxSize"][0], cj["boxSize"][1], cj["boxSize"][2]);
                c.sphereRadius  = cj.value("sphereRadius", 0.5f);
                c.capsuleHeight = cj.value("capsuleHeight", 2.0f);
                c.capsuleRadius = cj.value("capsuleRadius", 0.5f);
                if (cj.contains("colliderCenter") && cj["colliderCenter"].size() == 3)
                    c.colliderCenter = Vec3(cj["colliderCenter"][0], cj["colliderCenter"][1], cj["colliderCenter"][2]);
                c.simulatePhysics = cj.value("simulatePhysics", false);
                c.isStatic        = cj.value("isStatic", false);
                c.isKinematic     = cj.value("isKinematic", false);
                c.mass            = cj.value("mass", 1.0f);
                c.friction        = cj.value("friction", 0.5f);
                c.restitution     = cj.value("restitution", 0.0f);
                if (cj.contains("collision") && cj["collision"].is_object()) {
                    c.collision = DeserializeCollisionProfile(cj["collision"]);
                }
                if (cj.contains("lightColor") && cj["lightColor"].size() == 3)
                    c.lightColor = Vec3(cj["lightColor"][0], cj["lightColor"][1], cj["lightColor"][2]);
                c.lightIntensity  = cj.value("lightIntensity", 2.0f);
                c.lightRadius     = cj.value("lightRadius", 8.0f);
                c.spotAngle       = cj.value("spotAngle", 45.0f);
                c.spotInnerAngle  = cj.value("spotInnerAngle", 30.0f);
                c.lightCastShadow = cj.value("lightCastShadow", true);
                c.audioClipPath   = cj.value("audioClipPath", "Content/Audio/sfx.wav");
                c.audioVolume     = cj.value("audioVolume", 1.0f);
                c.audioLoop       = cj.value("audioLoop", false);
                c.audioSpatial    = cj.value("audioSpatial", true);
                asset.components.push_back(std::move(c));
            }
        }
        if (root.contains("variables") && root["variables"].is_array()) {
            for (const auto& vj : root["variables"]) {
                ConstructVariableDesc v{};
                v.name          = vj.value("name", "Var");
                v.typeName      = vj.value("typeName", "Float");
                v.floatVal      = vj.value("floatVal", 0.0f);
                v.intVal        = vj.value("intVal", 0);
                v.boolVal       = vj.value("boolVal", false);
                if (vj.contains("vecVal") && vj["vecVal"].size() == 3)
                    v.vecVal = Vec3(vj["vecVal"][0], vj["vecVal"][1], vj["vecVal"][2]);
                v.strVal        = vj.value("strVal", "");
                v.exposeOnSpawn = vj.value("exposeOnSpawn", true);
                asset.variables.push_back(std::move(v));
            }
        }
        if (root.contains("embeddedNodeGraph")) {
            asset.embeddedNodeGraph = root["embeddedNodeGraph"];
        }
        out = std::move(asset);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace StrataEngine
