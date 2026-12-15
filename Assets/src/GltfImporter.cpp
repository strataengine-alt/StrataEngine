#include "Assets/GltfImporter.hpp"
#include "RHI/Device.hpp"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#if defined(STRATA_HAS_ASSIMP) && STRATA_HAS_ASSIMP
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Assets {

namespace {

std::string ToLowerExt(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

const char* CgltfResultToString(cgltf_result res) noexcept {
    switch (res) {
        case cgltf_result_success:          return "success";
        case cgltf_result_data_too_short:   return "data_too_short (archivo truncado o vacio)";
        case cgltf_result_unknown_format:   return "unknown_format (formato no reconocido)";
        case cgltf_result_invalid_json:     return "invalid_json (JSON corrupto)";
        case cgltf_result_invalid_gltf:     return "invalid_gltf (estructura glTF invalida)";
        case cgltf_result_invalid_options:  return "invalid_options";
        case cgltf_result_file_not_found:   return "file_not_found (archivo o .bin externo no encontrado)";
        case cgltf_result_io_error:         return "io_error (error de lectura en disco)";
        case cgltf_result_out_of_memory:    return "out_of_memory";
        case cgltf_result_legacy_gltf:      return "legacy_gltf (glTF 1.0 no soportado, usa glTF 2.0)";
        default:                            return "unknown_error";
    }
}

bool UploadMeshToGpu(MeshAsset& mesh, std::string* outError) {
    if (mesh.vertices.empty() || mesh.indices.empty()) {
        if (outError) *outError = "La malla no contiene vertices o indices.";
        return false;
    }

    auto& gpu = RHI::GpuDevice::Get();
    if (!gpu.GetDevice()) {
        if (outError) *outError = "GpuDevice no inicializado al subir malla.";
        return false;
    }

    RHI::BufferDesc vbDesc{};
    vbDesc.size = static_cast<u64>(mesh.vertices.size() * sizeof(Vertex));
    vbDesc.stride = sizeof(Vertex);
    vbDesc.usage = RHI::BufferUsage::Vertex;
    vbDesc.cpuAccess = RHI::CpuAccess::None; // Resident in VRAM (D3D12_HEAP_TYPE_DEFAULT)

    mesh.vertexBuffer = gpu.CreateBufferWithData(vbDesc, mesh.vertices.data(), vbDesc.size);
    if (!mesh.vertexBuffer.Valid()) {
        if (outError) *outError = "Error creando VertexBuffer en VRAM (DX12).";
        return false;
    }

    RHI::BufferDesc ibDesc{};
    ibDesc.size = static_cast<u64>(mesh.indices.size() * sizeof(u32));
    ibDesc.stride = sizeof(u32);
    ibDesc.usage = RHI::BufferUsage::Index;
    ibDesc.cpuAccess = RHI::CpuAccess::None; // Resident in VRAM (D3D12_HEAP_TYPE_DEFAULT)

    mesh.indexBuffer = gpu.CreateBufferWithData(ibDesc, mesh.indices.data(), ibDesc.size);
    if (!mesh.indexBuffer.Valid()) {
        gpu.DestroyBuffer(mesh.vertexBuffer);
        mesh.vertexBuffer = {};
        if (outError) *outError = "Error creando IndexBuffer en VRAM (DX12).";
        return false;
    }

    return true;
}

void ComputeFlatNormalsIfMissing(MeshAsset& mesh) {
    if (mesh.vertices.empty() || mesh.indices.size() < 3) return;
    std::vector<Vec3> accum(mesh.vertices.size(), Vec3::Zero());

    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const u32 i0 = mesh.indices[i];
        const u32 i1 = mesh.indices[i + 1];
        const u32 i2 = mesh.indices[i + 2];
        if (i0 >= mesh.vertices.size() || i1 >= mesh.vertices.size() || i2 >= mesh.vertices.size()) continue;

        const Vec3 e1 = mesh.vertices[i1].position - mesh.vertices[i0].position;
        const Vec3 e2 = mesh.vertices[i2].position - mesh.vertices[i0].position;
        const Vec3 n  = e1.Cross(e2);
        accum[i0] += n;
        accum[i1] += n;
        accum[i2] += n;
    }

    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        if (accum[i].Length() > 1e-6f) {
            mesh.vertices[i].normal = accum[i].Normalized();
        } else {
            mesh.vertices[i].normal = Vec3::Up();
        }
    }
}

bool LoadObjFile(const std::string& path, SceneAsset* outScene, std::string* outError) {
    std::ifstream in(path);
    if (!in.is_open()) {
        if (outError) *outError = "No se pudo abrir el archivo .obj: " + path;
        return false;
    }

    *outScene = SceneAsset{};
    outScene->path = path;
    outScene->name = std::filesystem::path(path).stem().string();

    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;

    MeshAsset currentMesh{};
    std::string currentName = outScene->name;
    bool currentHasNormals = false;
    std::unordered_map<std::string, u32> vertCache;

    auto flushCurrentMesh = [&]() {
        if (currentMesh.vertices.empty() || currentMesh.indices.empty()) return;
        if (!currentHasNormals) {
            ComputeFlatNormalsIfMissing(currentMesh);
        }
        currentMesh.vertexCount = static_cast<u32>(currentMesh.vertices.size());
        currentMesh.indexCount  = static_cast<u32>(currentMesh.indices.size());

        std::string gpuErr;
        if (UploadMeshToGpu(currentMesh, &gpuErr)) {
            i32 meshIdx = static_cast<i32>(outScene->meshes.size());
            outScene->meshes.push_back(std::move(currentMesh));

            SceneNode node{};
            node.name = currentName.empty() ? (outScene->name + "_Part_" + std::to_string(meshIdx)) : currentName;
            node.meshIndex = meshIdx;
            i32 nodeIdx = static_cast<i32>(outScene->nodes.size());
            outScene->nodes.push_back(std::move(node));
            outScene->rootNodes.push_back(nodeIdx);
        } else if (outError && outError->empty()) {
            *outError = gpuErr;
        }
        currentMesh = MeshAsset{};
        currentHasNormals = false;
        vertCache.clear();
    };

    auto resolveIndex = [](i32 idx, size_t count) -> i32 {
        if (idx > 0) return idx - 1;
        if (idx < 0) return static_cast<i32>(count) + idx;
        return -1;
    };

    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;

        std::istringstream ss(line);
        std::string prefix;
        ss >> prefix;

        if (prefix == "o" || prefix == "g") {
            std::string nextName;
            std::getline(ss, nextName);
            while (!nextName.empty() && (nextName.front() == ' ' || nextName.front() == '\t')) nextName.erase(nextName.begin());
            while (!nextName.empty() && (nextName.back() == '\r' || nextName.back() == ' ')) nextName.pop_back();
            if (!currentMesh.indices.empty()) {
                flushCurrentMesh();
            }
            if (!nextName.empty()) currentName = nextName;
        } else if (prefix == "v") {
            f32 x = 0.0f, y = 0.0f, z = 0.0f;
            ss >> x >> y >> z;
            positions.emplace_back(x, y, z);
        } else if (prefix == "vn") {
            f32 x = 0.0f, y = 1.0f, z = 0.0f;
            ss >> x >> y >> z;
            normals.emplace_back(x, y, z);
        } else if (prefix == "vt") {
            f32 u = 0.0f, v = 0.0f;
            ss >> u >> v;
            uvs.emplace_back(u, 1.0f - v);
        } else if (prefix == "f") {
            std::vector<u32> faceIndices;
            std::string tok;
            while (ss >> tok) {
                auto it = vertCache.find(tok);
                if (it != vertCache.end()) {
                    faceIndices.push_back(it->second);
                    continue;
                }

                i32 vIdx = 0, vtIdx = 0, vnIdx = 0;
                const size_t s1 = tok.find('/');
                if (s1 == std::string::npos) {
                    vIdx = std::atoi(tok.c_str());
                } else {
                    vIdx = std::atoi(tok.substr(0, s1).c_str());
                    const size_t s2 = tok.find('/', s1 + 1);
                    if (s2 == std::string::npos) {
                        if (s1 + 1 < tok.size()) vtIdx = std::atoi(tok.substr(s1 + 1).c_str());
                    } else {
                        if (s2 > s1 + 1) vtIdx = std::atoi(tok.substr(s1 + 1, s2 - s1 - 1).c_str());
                        if (s2 + 1 < tok.size()) vnIdx = std::atoi(tok.substr(s2 + 1).c_str());
                    }
                }

                const i32 rp = resolveIndex(vIdx, positions.size());
                if (rp < 0 || static_cast<size_t>(rp) >= positions.size()) continue;

                Vertex vert{};
                vert.position = positions[static_cast<size_t>(rp)];
                currentMesh.bounds.Expand(vert.position);

                const i32 rt = resolveIndex(vtIdx, uvs.size());
                if (rt >= 0 && static_cast<size_t>(rt) < uvs.size()) {
                    vert.texCoord = uvs[static_cast<size_t>(rt)];
                }

                const i32 rn = resolveIndex(vnIdx, normals.size());
                if (rn >= 0 && static_cast<size_t>(rn) < normals.size()) {
                    vert.normal = normals[static_cast<size_t>(rn)].Normalized();
                    currentHasNormals = true;
                }

                const u32 newIdx = static_cast<u32>(currentMesh.vertices.size());
                currentMesh.vertices.push_back(vert);
                vertCache[tok] = newIdx;
                faceIndices.push_back(newIdx);
            }

            // Triangulacion fan para quads y n-gons
            for (size_t i = 1; i + 1 < faceIndices.size(); ++i) {
                currentMesh.indices.push_back(faceIndices[0]);
                currentMesh.indices.push_back(faceIndices[i]);
                currentMesh.indices.push_back(faceIndices[i + 1]);
            }
        }
    }

    flushCurrentMesh();

    if (outScene->meshes.empty()) {
        if (outError && outError->empty()) {
            *outError = "El archivo .obj no contiene triangulos validos.";
        }
        return false;
    }
    return true;
}

bool LoadFbxFile(const std::string& path, SceneAsset* outScene, std::string* outError) {
#if defined(STRATA_HAS_ASSIMP) && STRATA_HAS_ASSIMP
    Assimp::Importer importer;
    const unsigned int flags =
        aiProcess_Triangulate |
        aiProcess_GenSmoothNormals |
        aiProcess_JoinIdenticalVertices |
        aiProcess_FlipUVs |
        aiProcess_PreTransformVertices;

    const aiScene* aiScn = importer.ReadFile(path, flags);
    if (!aiScn || !aiScn->HasMeshes()) {
        if (outError) *outError = std::string("Assimp FBX fallo: ") + importer.GetErrorString();
        return false;
    }

    *outScene = SceneAsset{};
    outScene->path = path;
    outScene->name = std::filesystem::path(path).stem().string();

    for (unsigned int m = 0; m < aiScn->mNumMeshes; ++m) {
        const aiMesh* am = aiScn->mMeshes[m];
        if (!am || am->mNumVertices == 0 || am->mNumFaces == 0) continue;

        MeshAsset meshAsset{};
        meshAsset.vertices.resize(am->mNumVertices);
        for (unsigned int v = 0; v < am->mNumVertices; ++v) {
            Vertex vert{};
            vert.position = Vec3(am->mVertices[v].x, am->mVertices[v].y, am->mVertices[v].z);
            meshAsset.bounds.Expand(vert.position);
            if (am->HasNormals()) {
                vert.normal = Vec3(am->mNormals[v].x, am->mNormals[v].y, am->mNormals[v].z).Normalized();
            }
            if (am->HasTextureCoords(0)) {
                vert.texCoord = Vec2(am->mTextureCoords[0][v].x, am->mTextureCoords[0][v].y);
            }
            meshAsset.vertices[v] = vert;
        }

        for (unsigned int f = 0; f < am->mNumFaces; ++f) {
            const aiFace& face = am->mFaces[f];
            if (face.mNumIndices == 3) {
                meshAsset.indices.push_back(face.mIndices[0]);
                meshAsset.indices.push_back(face.mIndices[1]);
                meshAsset.indices.push_back(face.mIndices[2]);
            }
        }

        meshAsset.vertexCount = static_cast<u32>(meshAsset.vertices.size());
        meshAsset.indexCount  = static_cast<u32>(meshAsset.indices.size());

        std::string gpuErr;
        if (!UploadMeshToGpu(meshAsset, &gpuErr)) {
            if (outError) *outError = gpuErr;
            continue;
        }

        i32 meshIdx = static_cast<i32>(outScene->meshes.size());
        outScene->meshes.push_back(std::move(meshAsset));

        SceneNode node{};
        node.name = (am->mName.length > 0) ? std::string(am->mName.C_Str()) : (outScene->name + "_FBX_" + std::to_string(meshIdx));
        node.meshIndex = meshIdx;
        i32 nodeIdx = static_cast<i32>(outScene->nodes.size());
        outScene->nodes.push_back(std::move(node));
        outScene->rootNodes.push_back(nodeIdx);
    }

    if (outScene->meshes.empty()) {
        if (outError && outError->empty()) *outError = "El archivo .fbx no contiene mallas validas.";
        return false;
    }
    return true;
#else
    // Fallback sin Assimp: soporte directo para FBX ASCII
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        if (outError) *outError = "No se pudo abrir el archivo .fbx: " + path;
        return false;
    }

    char header[24] = {};
    in.read(header, 20);
    if (std::strncmp(header, "Kaydara FBX Binary", 18) == 0) {
        if (outError) {
            *outError = "FBX binario detectado. Instala 'assimp' en vcpkg.json y reconfigura CMake para importar FBX binarios, o exporta como FBX ASCII / .obj / .glb.";
        }
        return false;
    }

    in.seekg(0);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    auto extractNumberArray = [&](const std::string& key, std::vector<f64>& outVals) -> bool {
        size_t pos = content.find(key);
        if (pos == std::string::npos) return false;
        size_t aPos = content.find("a:", pos);
        if (aPos == std::string::npos) return false;
        size_t endPos = content.find('}', aPos);
        if (endPos == std::string::npos) return false;

        std::string slice = content.substr(aPos + 2, endPos - (aPos + 2));
        for (char& c : slice) if (c == ',') c = ' ';
        std::istringstream ss(slice);
        f64 val = 0.0;
        while (ss >> val) outVals.push_back(val);
        return !outVals.empty();
    };

    std::vector<f64> rawVerts;
    std::vector<f64> rawIndices;
    if (!extractNumberArray("Vertices:", rawVerts) || !extractNumberArray("PolygonVertexIndex:", rawIndices)) {
        if (outError) *outError = "No se encontraron Vertices/PolygonVertexIndex en el FBX ASCII.";
        return false;
    }

    *outScene = SceneAsset{};
    outScene->path = path;
    outScene->name = std::filesystem::path(path).stem().string();

    MeshAsset meshAsset{};
    for (size_t i = 0; i + 2 < rawVerts.size(); i += 3) {
        Vertex v{};
        v.position = Vec3(static_cast<f32>(rawVerts[i]), static_cast<f32>(rawVerts[i + 1]), static_cast<f32>(rawVerts[i + 2]));
        meshAsset.bounds.Expand(v.position);
        meshAsset.vertices.push_back(v);
    }

    std::vector<u32> poly;
    for (f64 rv : rawIndices) {
        i32 idx = static_cast<i32>(rv);
        bool endPoly = (idx < 0);
        if (endPoly) idx = ~idx;
        if (idx >= 0 && static_cast<size_t>(idx) < meshAsset.vertices.size()) {
            poly.push_back(static_cast<u32>(idx));
        }
        if (endPoly) {
            for (size_t k = 1; k + 1 < poly.size(); ++k) {
                meshAsset.indices.push_back(poly[0]);
                meshAsset.indices.push_back(poly[k]);
                meshAsset.indices.push_back(poly[k + 1]);
            }
            poly.clear();
        }
    }

    ComputeFlatNormalsIfMissing(meshAsset);
    meshAsset.vertexCount = static_cast<u32>(meshAsset.vertices.size());
    meshAsset.indexCount  = static_cast<u32>(meshAsset.indices.size());

    if (!UploadMeshToGpu(meshAsset, outError)) return false;

    outScene->meshes.push_back(std::move(meshAsset));
    SceneNode node{};
    node.name = outScene->name;
    node.meshIndex = 0;
    outScene->nodes.push_back(std::move(node));
    outScene->rootNodes.push_back(0);
    return true;
#endif
}

} // namespace

bool GltfImporter::Load(const std::string& path, SceneAsset* outScene, std::string* outError) {
    if (path.empty() || !outScene) {
        if (outError) *outError = "Ruta vacia o puntero SceneAsset nulo.";
        return false;
    }

    const std::string ext = ToLowerExt(std::filesystem::path(path).extension().string());
    if (ext == ".obj") {
        return LoadObjFile(path, outScene, outError);
    }
    if (ext == ".fbx") {
        return LoadFbxFile(path, outScene, outError);
    }

    cgltf_options options{};
    cgltf_data* data = nullptr;

    cgltf_result parseRes = cgltf_parse_file(&options, path.c_str(), &data);
    if (parseRes != cgltf_result_success) {
        if (outError) *outError = std::string("cgltf_parse_file fallo: ") + CgltfResultToString(parseRes);
        return false;
    }

    for (cgltf_size i = 0; i < data->extensions_required_count; ++i) {
        if (data->extensions_required[i] && std::strcmp(data->extensions_required[i], "KHR_draco_mesh_compression") == 0) {
            if (outError) *outError = "El modelo usa KHR_draco_mesh_compression (exportalo en Blender sin Draco como .glb).";
            cgltf_free(data);
            return false;
        }
    }

    cgltf_result bufRes = cgltf_load_buffers(&options, data, path.c_str());
    if (bufRes != cgltf_result_success) {
        std::string extra;
        for (cgltf_size i = 0; i < data->buffers_count; ++i) {
            if (data->buffers[i].uri && std::strncmp(data->buffers[i].uri, "data:", 5) != 0) {
                extra = std::string(" | Buffer faltante: '") + data->buffers[i].uri + "'";
                break;
            }
        }
        if (outError) *outError = std::string("cgltf_load_buffers fallo: ") + CgltfResultToString(bufRes) + extra;
        cgltf_free(data);
        return false;
    }

    *outScene = SceneAsset{};
    outScene->path = path;
    outScene->name = std::filesystem::path(path).stem().string();

    for (cgltf_size m = 0; m < data->meshes_count; ++m) {
        const cgltf_mesh& gltfMesh = data->meshes[m];

        for (cgltf_size p = 0; p < gltfMesh.primitives_count; ++p) {
            const cgltf_primitive& prim = gltfMesh.primitives[p];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor* posAcc  = nullptr;
            const cgltf_accessor* normAcc = nullptr;
            const cgltf_accessor* uvAcc   = nullptr;

            for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
                const cgltf_attribute& attr = prim.attributes[a];
                if (attr.type == cgltf_attribute_type_position) posAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_normal) normAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_texcoord && attr.index == 0) uvAcc = attr.data;
            }

            if (!posAcc || posAcc->count == 0) continue;

            MeshAsset meshAsset{};
            meshAsset.vertices.resize(posAcc->count);

            for (cgltf_size v = 0; v < posAcc->count; ++v) {
                Vertex vert{};
                f32 pos[3] = { 0.0f, 0.0f, 0.0f };
                cgltf_accessor_read_float(posAcc, v, pos, 3);
                vert.position = Vec3(pos[0], pos[1], pos[2]);
                meshAsset.bounds.Expand(vert.position);

                if (normAcc && v < normAcc->count) {
                    f32 nrm[3] = { 0.0f, 1.0f, 0.0f };
                    cgltf_accessor_read_float(normAcc, v, nrm, 3);
                    vert.normal = Vec3(nrm[0], nrm[1], nrm[2]).Normalized();
                }

                if (uvAcc && v < uvAcc->count) {
                    f32 uv[2] = { 0.0f, 0.0f };
                    cgltf_accessor_read_float(uvAcc, v, uv, 2);
                    vert.texCoord = Vec2(uv[0], uv[1]);
                }

                meshAsset.vertices[v] = vert;
            }

            if (prim.indices && prim.indices->count > 0) {
                meshAsset.indices.resize(prim.indices->count);
                for (cgltf_size idx = 0; idx < prim.indices->count; ++idx) {
                    meshAsset.indices[idx] = static_cast<u32>(cgltf_accessor_read_index(prim.indices, idx));
                }
            } else {
                meshAsset.indices.resize(posAcc->count);
                for (cgltf_size idx = 0; idx < posAcc->count; ++idx) {
                    meshAsset.indices[idx] = static_cast<u32>(idx);
                }
            }

            meshAsset.vertexCount = static_cast<u32>(meshAsset.vertices.size());
            meshAsset.indexCount  = static_cast<u32>(meshAsset.indices.size());

            std::string gpuErr;
            if (!UploadMeshToGpu(meshAsset, &gpuErr)) {
                if (outError) *outError = gpuErr;
                continue;
            }

            i32 meshIdx = static_cast<i32>(outScene->meshes.size());
            outScene->meshes.push_back(std::move(meshAsset));

            SceneNode node{};
            node.name = gltfMesh.name ? gltfMesh.name : (outScene->name + "_Mesh_" + std::to_string(meshIdx));
            node.meshIndex = meshIdx;
            i32 nodeIdx = static_cast<i32>(outScene->nodes.size());
            outScene->nodes.push_back(std::move(node));
            outScene->rootNodes.push_back(nodeIdx);
        }
    }

    cgltf_free(data);

    if (outScene->meshes.empty()) {
        if (outError && outError->empty()) {
            *outError = "El archivo se leyo pero no contiene mallas de triangulos validas.";
        }
        return false;
    }
    return true;
}

} // namespace StrataEngine::Assets
