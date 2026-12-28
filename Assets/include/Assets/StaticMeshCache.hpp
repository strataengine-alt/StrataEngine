#pragma once

#include "Assets/AssetTypes.hpp"
#include "Assets/GltfImporter.hpp"
#include "Core/StaticMeshAsset.hpp"
#include "Core/Types.hpp"
#include "RHI/Device.hpp"
#include "RHI/Resources.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace StrataEngine::Assets {

struct ResolvedStaticMesh {
    RHI::Handle vertexBuffer;
    RHI::Handle indexBuffer;
    u32         vertexCount = 0;
    u32         indexCount  = 0;
    Vec3        boundsMin   = Vec3(-0.5f, -0.5f, -0.5f);
    Vec3        boundsMax   = Vec3( 0.5f,  0.5f,  0.5f);
    std::string name;
    std::string defaultMaterialPath;
    i32         meshIndex   = -1;

    bool Valid() const noexcept {
        return vertexBuffer.Valid() && indexBuffer.Valid() && indexCount > 0;
    }
};

class StaticMeshCache {
public:
    static StaticMeshCache& Get() noexcept {
        static StaticMeshCache instance;
        return instance;
    }

    bool Resolve(const std::string& smeshPath, ResolvedStaticMesh& outMesh, std::string* outError = nullptr) {
        if (smeshPath.empty()) {
            if (outError) *outError = "Empty .smesh.json path.";
            return false;
        }

        const std::string key = NormalizeKey(smeshPath);
        StaticMeshAsset asset{};
        auto metaIt = metaCache_.find(key);
        if (metaIt != metaCache_.end()) {
            asset = metaIt->second;
        } else {
            if (!LoadStaticMeshFromFile(smeshPath, asset)) {
                if (outError) *outError = "Failed to load StaticMeshAsset: " + smeshPath;
                return false;
            }
            metaCache_[key] = asset;
        }

        const SceneAsset* scene = GetOrLoadScene(asset.sourceModelPath, outError);
        if (!scene) return false;

        if (asset.meshIndex < 0 || static_cast<size_t>(asset.meshIndex) >= scene->meshes.size()) {
            if (outError) *outError = "meshIndex out of range in " + asset.sourceModelPath;
            return false;
        }

        const MeshAsset& ma = scene->meshes[static_cast<size_t>(asset.meshIndex)];
        if (!ma.vertexBuffer.Valid() || !ma.indexBuffer.Valid()) {
            if (outError) *outError = "GPU buffers invalid for mesh in " + asset.sourceModelPath;
            return false;
        }

        outMesh.vertexBuffer        = ma.vertexBuffer;
        outMesh.indexBuffer         = ma.indexBuffer;
        outMesh.vertexCount         = ma.vertexCount;
        outMesh.indexCount          = ma.indexCount;
        outMesh.boundsMin           = ma.bounds.min;
        outMesh.boundsMax           = ma.bounds.max;
        outMesh.name                = asset.name;
        outMesh.defaultMaterialPath = asset.defaultMaterialPath;
        outMesh.meshIndex           = asset.meshIndex;
        return true;
    }

    // Fast O(1) read-only access to cached CPU triangles (auto-loads once if scene was opened from .strata.json)
    bool GetCachedMeshTriangles(
        const std::string& sourcePath,
        i32 meshIndex,
        const std::vector<Vertex>*& outVerts,
        const std::vector<u32>*& outIndices) noexcept
    {
        outVerts   = nullptr;
        outIndices = nullptr;
        if (sourcePath.empty()) return false;

        std::string modelKey = NormalizeKey(sourcePath);
        std::string modelPath = sourcePath;
        i32 resolvedIdx = meshIndex;

        auto metaIt = metaCache_.find(modelKey);
        if (metaIt != metaCache_.end()) {
            modelPath   = metaIt->second.sourceModelPath;
            modelKey    = NormalizeKey(modelPath);
            resolvedIdx = metaIt->second.meshIndex;
        }

        auto sceneIt = sceneCache_.find(modelKey);
        if (sceneIt == sceneCache_.end() || !sceneIt->second) {
            if (failedPickKeys_.count(modelKey) > 0) return false;
            const SceneAsset* loaded = GetOrLoadScene(modelPath, nullptr);
            if (!loaded) {
                failedPickKeys_.insert(modelKey);
                return false;
            }
            sceneIt = sceneCache_.find(modelKey);
            if (sceneIt == sceneCache_.end() || !sceneIt->second) return false;
        }
        const auto& meshes = sceneIt->second->meshes;
        if (meshes.empty()) return false;

        const size_t idx = (resolvedIdx >= 0 && static_cast<size_t>(resolvedIdx) < meshes.size())
            ? static_cast<size_t>(resolvedIdx) : 0u;
        const MeshAsset& ma = meshes[idx];
        if (ma.vertices.empty() || ma.indices.size() < 3u) return false;
        outVerts   = &ma.vertices;
        outIndices = &ma.indices;
        return true;
    }

    bool DecomposeGltfToStaticMeshes(
        const std::string& glbPath,
        const std::string& outputDir,
        std::vector<std::string>& outCreatedSmeshPaths,
        std::string* outError = nullptr
    ) {
        outCreatedSmeshPaths.clear();
        const SceneAsset* scene = GetOrLoadScene(glbPath, outError);
        if (!scene) return false;

        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path outDirPath(outputDir);
        fs::create_directories(outDirPath, ec);

        std::unordered_set<std::string> usedNames;
        u32 indexCounter = 0;

        for (const auto& node : scene->nodes) {
            if (node.meshIndex < 0 || static_cast<size_t>(node.meshIndex) >= scene->meshes.size()) continue;
            const MeshAsset& ma = scene->meshes[static_cast<size_t>(node.meshIndex)];
            if (!ma.vertexBuffer.Valid() || !ma.indexBuffer.Valid()) continue;

            std::string baseName = SanitizeFileName(node.name.empty()
                ? (scene->name + "_Part_" + std::to_string(indexCounter))
                : node.name);

            if (baseName.rfind("SM_", 0) != 0) {
                baseName = "SM_" + baseName;
            }

            std::string uniqueName = baseName;
            u32 suffix = 1;
            while (!usedNames.insert(ToLower(uniqueName)).second) {
                uniqueName = baseName + "_" + std::to_string(suffix++);
            }

            StaticMeshAsset sm{};
            sm.name            = uniqueName;
            sm.sourceModelPath = glbPath;
            sm.meshIndex       = node.meshIndex;
            sm.boundsMin       = ma.bounds.min;
            sm.boundsMax       = ma.bounds.max;

            fs::path smPath = outDirPath / (uniqueName + ".smesh.json");
            if (SaveStaticMeshToFile(sm, smPath.string())) {
                metaCache_[NormalizeKey(smPath.string())] = sm;
                outCreatedSmeshPaths.push_back(smPath.string());
            }
            indexCounter++;
        }

        if (outCreatedSmeshPaths.empty()) {
            if (outError) *outError = "No valid static meshes found to decompose in " + glbPath;
            return false;
        }
        return true;
    }

    void InvalidateMeta(const std::string& smeshPath) noexcept {
        metaCache_.erase(NormalizeKey(smeshPath));
    }

    const SceneAsset* GetOrLoadScene(const std::string& glbPath, std::string* outError = nullptr) {
        const std::string key = NormalizeKey(glbPath);
        auto it = sceneCache_.find(key);
        if (it != sceneCache_.end()) {
            return it->second.get();
        }

        auto loaded = std::make_unique<SceneAsset>();
        GltfImporter importer;
        if (!importer.Load(glbPath, loaded.get(), outError)) {
            return nullptr;
        }

        const SceneAsset* ptr = loaded.get();
        sceneCache_[key] = std::move(loaded);
        return ptr;
    }

    bool ResolveGltfMesh(const std::string& glbPath, i32 meshIndex, ResolvedStaticMesh& outMesh, std::string* outError = nullptr) {
        const SceneAsset* scene = GetOrLoadScene(glbPath, outError);
        if (!scene || scene->meshes.empty()) return false;
        if (meshIndex < 0 || static_cast<size_t>(meshIndex) >= scene->meshes.size()) {
            meshIndex = 0;
        }
        const MeshAsset& ma = scene->meshes[static_cast<size_t>(meshIndex)];
        if (!ma.vertexBuffer.Valid() || !ma.indexBuffer.Valid()) return false;
        outMesh.vertexBuffer = ma.vertexBuffer;
        outMesh.indexBuffer  = ma.indexBuffer;
        outMesh.vertexCount  = ma.vertexCount;
        outMesh.indexCount   = ma.indexCount;
        outMesh.boundsMin    = ma.bounds.min;
        outMesh.boundsMax    = ma.bounds.max;
        outMesh.name         = scene->name;
        outMesh.meshIndex    = meshIndex;
        return true;
    }

    // Smart resolver supporting both modern scenes (explicit meshIndex >= 0) and legacy scenes
    // saved before meshIndex existed (matches by node name + vertexCount + indexCount with dedup).
    bool ResolveGltfMeshSmart(
        const std::string& glbPath,
        i32 meshIndex,
        const std::string& entityName,
        u32 expectedVertexCount,
        u32 expectedIndexCount,
        ResolvedStaticMesh& outMesh,
        std::unordered_set<i32>* usedIndices = nullptr,
        std::string* outError = nullptr)
    {
        const SceneAsset* scene = GetOrLoadScene(glbPath, outError);
        if (!scene || scene->meshes.empty()) return false;

        i32 chosen = -1;
        if (meshIndex >= 0 && static_cast<size_t>(meshIndex) < scene->meshes.size()) {
            chosen = meshIndex;
        } else {
            auto isUnused = [&](i32 idx) -> bool {
                return !usedIndices || (usedIndices->find(idx) == usedIndices->end());
            };
            auto countsMatch = [&](const MeshAsset& ma) -> bool {
                if (expectedVertexCount > 0 && ma.vertexCount != expectedVertexCount) return false;
                if (expectedIndexCount  > 0 && ma.indexCount  != expectedIndexCount)  return false;
                return (expectedVertexCount > 0 || expectedIndexCount > 0);
            };

            // Pass 1: exact node.name + exact (vertexCount, indexCount) + unused
            if (!entityName.empty() && (expectedVertexCount > 0 || expectedIndexCount > 0)) {
                for (const auto& node : scene->nodes) {
                    if (node.meshIndex < 0 || static_cast<size_t>(node.meshIndex) >= scene->meshes.size()) continue;
                    if (!isUnused(node.meshIndex)) continue;
                    if (node.name == entityName && countsMatch(scene->meshes[static_cast<size_t>(node.meshIndex)])) {
                        chosen = node.meshIndex;
                        break;
                    }
                }
            }
            // Pass 2: exact node.name + exact (vertexCount, indexCount) (allows shared duplicates)
            if (chosen < 0 && !entityName.empty() && (expectedVertexCount > 0 || expectedIndexCount > 0)) {
                for (const auto& node : scene->nodes) {
                    if (node.meshIndex < 0 || static_cast<size_t>(node.meshIndex) >= scene->meshes.size()) continue;
                    if (node.name == entityName && countsMatch(scene->meshes[static_cast<size_t>(node.meshIndex)])) {
                        chosen = node.meshIndex;
                        break;
                    }
                }
            }
            // Pass 3: exact (vertexCount, indexCount) + unused (handles renamed entities)
            if (chosen < 0 && (expectedVertexCount > 0 || expectedIndexCount > 0)) {
                for (size_t i = 0; i < scene->meshes.size(); ++i) {
                    i32 idx = static_cast<i32>(i);
                    if (!isUnused(idx)) continue;
                    if (countsMatch(scene->meshes[i])) {
                        chosen = idx;
                        break;
                    }
                }
            }
            // Pass 4: exact node.name + unused
            if (chosen < 0 && !entityName.empty()) {
                for (const auto& node : scene->nodes) {
                    if (node.meshIndex < 0 || static_cast<size_t>(node.meshIndex) >= scene->meshes.size()) continue;
                    if (!isUnused(node.meshIndex)) continue;
                    if (node.name == entityName) {
                        chosen = node.meshIndex;
                        break;
                    }
                }
            }
            // Pass 5: exact (vertexCount, indexCount) or node.name (any)
            if (chosen < 0 && (expectedVertexCount > 0 || expectedIndexCount > 0)) {
                for (size_t i = 0; i < scene->meshes.size(); ++i) {
                    if (countsMatch(scene->meshes[i])) {
                        chosen = static_cast<i32>(i);
                        break;
                    }
                }
            }
            if (chosen < 0 && !entityName.empty()) {
                for (const auto& node : scene->nodes) {
                    if (node.meshIndex >= 0 && static_cast<size_t>(node.meshIndex) < scene->meshes.size() && node.name == entityName) {
                        chosen = node.meshIndex;
                        break;
                    }
                }
            }
            if (chosen < 0) chosen = 0;
        }

        const MeshAsset& ma = scene->meshes[static_cast<size_t>(chosen)];
        if (!ma.vertexBuffer.Valid() || !ma.indexBuffer.Valid()) return false;

        if (usedIndices) usedIndices->insert(chosen);

        outMesh.vertexBuffer = ma.vertexBuffer;
        outMesh.indexBuffer  = ma.indexBuffer;
        outMesh.vertexCount  = ma.vertexCount;
        outMesh.indexCount   = ma.indexCount;
        outMesh.boundsMin    = ma.bounds.min;
        outMesh.boundsMax    = ma.bounds.max;
        outMesh.name         = scene->name;
        outMesh.meshIndex    = chosen;
        return true;
    }

    void Clear() noexcept {
        auto& gpu = RHI::GpuDevice::Get();
        if (gpu.GetDevice()) {
            for (auto& [path, scenePtr] : sceneCache_) {
                if (!scenePtr) continue;
                for (auto& ma : scenePtr->meshes) {
                    if (ma.vertexBuffer.Valid()) {
                        gpu.DestroyBuffer(ma.vertexBuffer);
                        ma.vertexBuffer = {};
                    }
                    if (ma.indexBuffer.Valid()) {
                        gpu.DestroyBuffer(ma.indexBuffer);
                        ma.indexBuffer = {};
                    }
                }
            }
        }
        metaCache_.clear();
        sceneCache_.clear();
    }

private:
    StaticMeshCache() = default;
    ~StaticMeshCache() = default; // Clear() must be called explicitly before GpuDevice::Shutdown()

    static std::string ToLower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return s;
    }

    static std::string NormalizeKey(const std::string& raw) {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path p(raw);
        fs::path norm = p.lexically_normal();
        return ToLower(norm.generic_string());
    }

    static std::string SanitizeFileName(const std::string& raw) {
        std::string out;
        out.reserve(raw.size());
        for (char c : raw) {
            if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || c == ' ') {
                out.push_back('_');
            } else {
                out.push_back(c);
            }
        }
        while (!out.empty() && (out.back() == '_' || out.back() == '.')) out.pop_back();
        if (out.empty()) out = "Mesh";
        return out;
    }

    std::unordered_map<std::string, std::unique_ptr<SceneAsset>> sceneCache_;
    std::unordered_map<std::string, StaticMeshAsset>             metaCache_;
    std::unordered_set<std::string>                              failedPickKeys_;
};

} // namespace StrataEngine::Assets
