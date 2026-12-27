#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace StrataEngine::Assets::Pipeline {

enum class AssetType : uint8_t {
    StaticMesh,
    SkinnedMesh,
    Material,
    Texture,
    VolumeVDB,
    MeshCache
};

// Canonical Engine Standard: Right-Handed, Y-Up, 1 unit = 1 meter, CCW front-face
struct VertexIR {
    float    px = 0.0f, py = 0.0f, pz = 0.0f;
    float    nx = 0.0f, ny = 1.0f, nz = 0.0f;
    float    tx = 1.0f, ty = 0.0f, tz = 0.0f, tw = 1.0f; // MikkTSpace tangent (w = bitangent sign)
    float    u0 = 0.0f, v0 = 0.0f;
    uint16_t joints[4]  = {0, 0, 0, 0};
    float    weights[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

struct MeshIR {
    std::string           name;
    std::vector<VertexIR> vertices;
    std::vector<uint32_t> indices;
    uint32_t              material_index = 0;
    bool                  is_skinned     = false;
};

struct TextureRefIR {
    std::string          uri;                     // Raw path from source file
    std::vector<uint8_t> embedded_bytes;          // Non-empty if embedded (.glb/.fbx)
    bool                 is_srgb              = false;
    bool                 is_normal_map        = false;
    bool                 invert_green_channel = false; // True if DirectX (-Y) normal map detected
};

struct MaterialIR {
    std::string name;
    float       base_color_factor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float       metallic_factor      = 0.0f;
    float       roughness_factor     = 1.0f;
    float       emissive_factor[3]   = {0.0f, 0.0f, 0.0f};

    TextureRefIR base_color_tex;
    TextureRefIR normal_tex;
    TextureRefIR metallic_tex;
    TextureRefIR roughness_tex;
    TextureRefIR occlusion_tex;
    TextureRefIR emissive_tex;
    bool         is_orm_packed = false; // True if glTF-style R=AO, G=Roughness, B=Metallic
};

struct SceneIR {
    std::filesystem::path   source_path;
    std::vector<MeshIR>     meshes;
    std::vector<MaterialIR> materials;
};

class IAssetImporter {
public:
    virtual ~IAssetImporter() = default;
    virtual bool CanImport(const std::filesystem::path& ext) const = 0;
    virtual bool Import(const std::filesystem::path& path, SceneIR& out_ir) = 0;
};

class ImporterRegistry {
public:
    void Register(std::unique_ptr<IAssetImporter> importer) {
        if (importer) importers_.push_back(std::move(importer));
    }

    bool ImportFile(const std::filesystem::path& path, SceneIR& out_ir) const {
        std::string ext = path.extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        for (const auto& imp : importers_) {
            if (imp->CanImport(ext)) {
                out_ir.source_path = path;
                return imp->Import(path, out_ir);
            }
        }
        return false;
    }

private:
    std::vector<std::unique_ptr<IAssetImporter>> importers_;
};

} // namespace StrataEngine::Assets::Pipeline
