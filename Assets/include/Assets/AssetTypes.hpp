#pragma once

#include "Core/Types.hpp"
#include "RHI/Resources.hpp"
#include <string>
#include <vector>

namespace StrataEngine::Assets {

struct TextureAsset {
    u32 width = 0;
    u32 height = 0;
    u32 channels = 4;
    u32 mipLevels = 1;
    RHI::TextureFormat format = RHI::TextureFormat::RGBA8;

    std::vector<u8> pixels;
    RHI::Handle gpuHandle;

    bool IsValid() const noexcept { return !pixels.empty(); }
    u64 GetSize() const noexcept {
        return static_cast<u64>(width) * height * channels;
    }
};

struct Vertex {
    Vec3 position = Vec3::Zero();
    Vec3 normal   = Vec3::Up();
    Vec2 texCoord = Vec2::Zero();
    Vec4 tangent  = Vec4(1.0f, 0.0f, 0.0f, 1.0f);
};

// GPU-Driven Meshlet descriptor (Burns & Hunt 2013 + Aaltonen 2015 / meshoptimizer)
struct alignas(16) MeshletDescriptor {
    u32 vertexOffset   = 0;
    u32 triangleOffset = 0;
    u32 vertexCount    = 0;
    u32 triangleCount  = 0;

    f32 boundCenter[3] = { 0.0f, 0.0f, 0.0f };
    f32 boundRadius    = 0.0f;

    f32 coneApex[3]    = { 0.0f, 0.0f, 0.0f };
    f32 coneCutoff     = 1.0f; // dot(normalize(camPos - coneApex), coneAxis) >= coneCutoff => backface culled

    f32 coneAxis[3]    = { 0.0f, 1.0f, 0.0f };
    f32 pad0           = 0.0f;
};
static_assert(sizeof(MeshletDescriptor) == 64, "MeshletDescriptor must be 64 bytes for GPU StructuredBuffer.");

struct MeshAsset {
    std::vector<Vertex> vertices;
    std::vector<u32> indices;

    // Auto-generated GPU-Driven Meshlets (max 64 verts / 124 tris per cluster)
    std::vector<MeshletDescriptor> meshlets;
    std::vector<u32>               meshletVertices;
    std::vector<u8>                meshletTriangles;

    AABB bounds;

    RHI::Handle vertexBuffer;
    RHI::Handle indexBuffer;

    u32 vertexCount = 0;
    u32 indexCount = 0;

    bool IsValid() const noexcept { return !vertices.empty() && !indices.empty(); }
    bool HasMeshlets() const noexcept { return !meshlets.empty(); }
};

struct MaterialAsset {
    Vec4 albedoColor   = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    Vec4 emissiveColor = Vec4(0.0f, 0.0f, 0.0f, 0.0f);

    f32 metallic = 0.0f;
    f32 roughness = 0.5f;
    f32 normalIntensity = 1.0f;
    f32 aoStrength = 1.0f;

    std::string albedoMap;
    std::string normalMap;
    std::string metallicMap;
    std::string roughnessMap;
    std::string aoMap;
    std::string emissiveMap;

    RHI::Handle albedoTexture;
    RHI::Handle normalTexture;
    RHI::Handle metallicTexture;
    RHI::Handle roughnessTexture;
    RHI::Handle aoTexture;
    RHI::Handle emissiveTexture;

    bool IsPBR() const noexcept {
        return !metallicMap.empty() || !roughnessMap.empty();
    }
};

struct SceneNode {
    std::string name;

    Vec3 position = Vec3::Zero();
    Vec3 rotation = Vec3::Zero();
    Vec3 scale    = Vec3::One();

    i32 meshIndex = -1;
    i32 materialIndex = -1;
    i32 parentIndex = -1;

    std::vector<u32> children;

    Mat4 GetLocalMatrix() const noexcept {
        return Mat4::Translation(position) *
               Mat4::RotationEuler(rotation) *
               Mat4::Scale(scale);
    }
};

struct SceneAsset {
    std::string name;
    std::string path;

    std::vector<MeshAsset> meshes;
    std::vector<MaterialAsset> materials;
    std::vector<SceneNode> nodes;
    std::vector<i32> rootNodes;

    bool IsValid() const noexcept { return !nodes.empty(); }

    struct Camera {
        Vec3 position = Vec3::Zero();
        Vec3 target   = Vec3::Forward();
        Vec3 up       = Vec3::Up();
        f32 fov       = 60.0f;
        f32 nearPlane = 0.1f;
        f32 farPlane  = 1000.0f;
    };
    std::vector<Camera> cameras;

    struct Light {
        enum class Type : u32 { Point = 0, Spot = 1, Directional = 2 };

        Type type          = Type::Point;
        Vec3 position      = Vec3::Zero();
        Vec3 direction     = Vec3::Forward();
        Vec3 color         = Vec3::One();
        f32 intensity      = 1.0f;
        f32 range          = 10.0f;
        f32 spotAngle      = 45.0f;
        f32 spotInnerAngle = 30.0f;
    };
    std::vector<Light> lights;
};

} // namespace StrataEngine::Assets
