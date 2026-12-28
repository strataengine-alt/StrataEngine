#include "Assets/AssetMeta.hpp"
#include "Assets/GltfImporter.hpp"
#include "Assets/Pipeline/PBRTranslator.hpp"
#include "Assets/Pipeline/TexturePathResolver.hpp"
#include "RHI/Device.hpp"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#if defined(STRATA_HAS_UFBX) && STRATA_HAS_UFBX
#include <ufbx.h>
#endif

#if defined(STRATA_HAS_MESHOPTIMIZER) && STRATA_HAS_MESHOPTIMIZER
#include <meshoptimizer.h>
#endif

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

void OptimizeMeshWithMeshOptimizer(MeshAsset& mesh) noexcept {
#if defined(STRATA_HAS_MESHOPTIMIZER) && STRATA_HAS_MESHOPTIMIZER
    const size_t indexCount  = mesh.indices.size();
    const size_t vertexCount = mesh.vertices.size();
    if (indexCount < 3 || vertexCount < 3 || (indexCount % 3) != 0) return;

    // 1. Vertex cache optimization (Tipsify/Forsyth)
    meshopt_optimizeVertexCache(mesh.indices.data(), mesh.indices.data(), indexCount, vertexCount);

    // 2. Overdraw reduction (threshold 1.05 preserves cache efficiency)
    meshopt_optimizeOverdraw(
        mesh.indices.data(), mesh.indices.data(), indexCount,
        &mesh.vertices[0].position.x, vertexCount, sizeof(Vertex), 1.05f);

    // 3. Vertex fetch locality optimization
    std::vector<Vertex> remappedVerts(vertexCount);
    const size_t uniqueVerts = meshopt_optimizeVertexFetch(
        remappedVerts.data(), mesh.indices.data(), indexCount,
        mesh.vertices.data(), vertexCount, sizeof(Vertex));
    if (uniqueVerts > 0 && uniqueVerts <= vertexCount) {
        remappedVerts.resize(uniqueVerts);
        mesh.vertices    = std::move(remappedVerts);
        mesh.vertexCount = static_cast<u32>(mesh.vertices.size());
    }

    // 4. GPU-Driven Meshlet Clustering + Normal Cone Bounds (max 64 verts / 124 tris per meshlet)
    constexpr size_t kMaxMeshletVerts = 64;
    constexpr size_t kMaxMeshletTris  = 124;
    constexpr float  kConeWeight      = 0.25f;
    const size_t maxMeshlets = meshopt_buildMeshletsBound(mesh.indices.size(), kMaxMeshletVerts, kMaxMeshletTris);
    if (maxMeshlets > 0) {
        std::vector<meshopt_Meshlet> rawMeshlets(maxMeshlets);
        mesh.meshletVertices.resize(maxMeshlets * kMaxMeshletVerts);
        mesh.meshletTriangles.resize(maxMeshlets * kMaxMeshletTris * 3u);

        const size_t meshletCount = meshopt_buildMeshlets(
            rawMeshlets.data(),
            mesh.meshletVertices.data(),
            mesh.meshletTriangles.data(),
            mesh.indices.data(),
            mesh.indices.size(),
            &mesh.vertices[0].position.x,
            mesh.vertices.size(),
            sizeof(Vertex),
            kMaxMeshletVerts,
            kMaxMeshletTris,
            kConeWeight);

        if (meshletCount > 0) {
            const auto& last = rawMeshlets[meshletCount - 1u];
            mesh.meshletVertices.resize(static_cast<size_t>(last.vertex_offset) + last.vertex_count);
            mesh.meshletTriangles.resize(static_cast<size_t>(last.triangle_offset) + ((last.triangle_count * 3u + 3u) & ~3u));
            mesh.meshlets.resize(meshletCount);

            for (size_t i = 0; i < meshletCount; ++i) {
                const meshopt_Meshlet& m = rawMeshlets[i];
                const meshopt_Bounds b = meshopt_computeMeshletBounds(
                    &mesh.meshletVertices[m.vertex_offset],
                    &mesh.meshletTriangles[m.triangle_offset],
                    m.triangle_count,
                    &mesh.vertices[0].position.x,
                    mesh.vertices.size(),
                    sizeof(Vertex));

                MeshletDescriptor& dst = mesh.meshlets[i];
                dst.vertexOffset   = m.vertex_offset;
                dst.triangleOffset = m.triangle_offset;
                dst.vertexCount    = m.vertex_count;
                dst.triangleCount  = m.triangle_count;
                dst.boundCenter[0] = b.center[0]; dst.boundCenter[1] = b.center[1]; dst.boundCenter[2] = b.center[2];
                dst.boundRadius    = b.radius;
                dst.coneApex[0]    = b.cone_apex[0]; dst.coneApex[1] = b.cone_apex[1]; dst.coneApex[2] = b.cone_apex[2];
                dst.coneCutoff     = b.cone_cutoff;
                dst.coneAxis[0]    = b.cone_axis[0]; dst.coneAxis[1] = b.cone_axis[1]; dst.coneAxis[2] = b.cone_axis[2];
            }
        }
    }
#else
    (void)mesh;
#endif
}

bool UploadMeshToGpu(MeshAsset& mesh, std::string* outError) {
    if (mesh.vertices.empty() || mesh.indices.empty()) {
        if (outError) *outError = "La malla no contiene vertices o indices.";
        return false;
    }

    OptimizeMeshWithMeshOptimizer(mesh);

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
#if defined(STRATA_HAS_UFBX) && STRATA_HAS_UFBX
    namespace fs = std::filesystem;
    ufbx_load_opts opts{};
    opts.target_axes              = ufbx_axes_right_handed_y_up;
    opts.target_unit_meters       = 1.0f;
    opts.generate_missing_normals = true;
    opts.load_external_files      = false;

    ufbx_error ufbxErr{};
    ufbx_scene* scene = ufbx_load_file(path.c_str(), &opts, &ufbxErr);
    if (!scene) {
        if (outError) {
            *outError = std::string("ufbx fallo al cargar .fbx: ") +
                        (ufbxErr.description.data ? ufbxErr.description.data : "error desconocido");
        }
        return false;
    }

    *outScene = SceneAsset{};
    outScene->path = path;
    outScene->name = fs::path(path).stem().string();

    const fs::path fbxPath(path);
    const fs::path extractDir = fbxPath.parent_path() / (outScene->name + "_textures");

    auto resolveUfbxTex = [&](const ufbx_texture* tex, bool isSrgb, bool isNormal) -> std::string {
        if (!tex) return {};

        auto extractBlob = [&](const void* blobData, size_t blobSize, const std::string& hintName, u32 fallbackId) -> std::string {
            std::error_code ec;
            fs::create_directories(extractDir, ec);
            std::string fname = !hintName.empty() ? fs::path(hintName).filename().string() : ("fbx_tex_" + std::to_string(fallbackId) + ".png");
            if (fs::path(fname).extension().empty()) fname += ".png";
            const fs::path outFile = extractDir / fname;
            if (!fs::exists(outFile, ec)) {
                std::ofstream fout(outFile, std::ios::binary);
                if (fout.is_open()) {
                    fout.write(reinterpret_cast<const char*>(blobData), static_cast<std::streamsize>(blobSize));
                }
            }
            return outFile.generic_string();
        };

        std::string hintName;
        if (tex->relative_filename.length > 0) hintName.assign(tex->relative_filename.data, tex->relative_filename.length);
        else if (tex->filename.length > 0)     hintName.assign(tex->filename.data, tex->filename.length);
        else if (tex->name.length > 0)         hintName.assign(tex->name.data, tex->name.length);

        // 1a. Direct embedded texture bytes (common in Mixamo / Maya / Blender FBX)
        if (tex->content.size > 0 && tex->content.data != nullptr) {
            return extractBlob(tex->content.data, tex->content.size, hintName, tex->element_id);
        }
        // 1b. Layered / sub-texture embedded bytes
        for (size_t fi = 0; fi < tex->file_textures.count; ++fi) {
            const ufbx_texture* ft = tex->file_textures.data[fi];
            if (ft && ft->content.size > 0 && ft->content.data != nullptr) {
                std::string fHint = hintName;
                if (ft->relative_filename.length > 0) fHint.assign(ft->relative_filename.data, ft->relative_filename.length);
                else if (ft->filename.length > 0)     fHint.assign(ft->filename.data, ft->filename.length);
                return extractBlob(ft->content.data, ft->content.size, fHint, ft->element_id);
            }
        }
        // 1c. Match against scene->texture_files embedded blobs (UE4/3dsMax FBX Video chunks)
        if (!hintName.empty()) {
            const std::string targetFile = fs::path(hintName).filename().string();
            for (size_t tfi = 0; tfi < scene->texture_files.count; ++tfi) {
                const ufbx_texture_file& tf = scene->texture_files.data[tfi];
                if (tf.content.size == 0 || tf.content.data == nullptr) continue;
                std::string tfName;
                if (tf.relative_filename.length > 0) tfName = fs::path(std::string(tf.relative_filename.data, tf.relative_filename.length)).filename().string();
                else if (tf.filename.length > 0)    tfName = fs::path(std::string(tf.filename.data, tf.filename.length)).filename().string();
                if (!tfName.empty() && tfName == targetFile) {
                    return extractBlob(tf.content.data, tf.content.size, tfName, static_cast<u32>(tfi));
                }
            }
        }

        // 2. External texture path via universal Pipeline::ResolveTexturePath
        Pipeline::TextureRefIR ref{};
        ref.is_srgb       = isSrgb;
        ref.is_normal_map = isNormal;
        ref.uri           = hintName;
        if (ref.uri.empty()) return {};
        const auto resolved = Pipeline::ResolveTexturePath(ref, fbxPath);
        return resolved.Valid() ? resolved.disk_path.generic_string() : ref.uri;
    };

    // 1. Convert materials
    outScene->materials.reserve(scene->materials.count);
    for (size_t mi = 0; mi < scene->materials.count; ++mi) {
        const ufbx_material* um = scene->materials.data[mi];
        MaterialAsset mat{};
        if (um->pbr.base_color.has_value) {
            mat.albedoColor = Vec4(
                static_cast<f32>(um->pbr.base_color.value_vec4.x),
                static_cast<f32>(um->pbr.base_color.value_vec4.y),
                static_cast<f32>(um->pbr.base_color.value_vec4.z),
                static_cast<f32>(um->pbr.base_color.value_vec4.w));
        } else if (um->fbx.diffuse_color.has_value) {
            mat.albedoColor = Vec4(
                static_cast<f32>(um->fbx.diffuse_color.value_vec3.x),
                static_cast<f32>(um->fbx.diffuse_color.value_vec3.y),
                static_cast<f32>(um->fbx.diffuse_color.value_vec3.z),
                1.0f);
        }
        if (um->pbr.metalness.has_value) {
            mat.metallic = std::clamp(static_cast<f32>(um->pbr.metalness.value_real), 0.0f, 1.0f);
        }
        if (um->pbr.roughness.has_value) {
            mat.roughness = std::clamp(static_cast<f32>(um->pbr.roughness.value_real), 0.04f, 1.0f);
        } else if (um->fbx.specular_exponent.has_value) {
            mat.roughness = Pipeline::PhongShininessToRoughness(static_cast<f32>(um->fbx.specular_exponent.value_real));
        }

        const ufbx_texture* albedoTex = um->pbr.base_color.texture ? um->pbr.base_color.texture : um->fbx.diffuse_color.texture;
        const ufbx_texture* normalTex = um->pbr.normal_map.texture ? um->pbr.normal_map.texture
                                      : (um->fbx.normal_map.texture ? um->fbx.normal_map.texture : um->fbx.bump.texture);
        const ufbx_texture* metalTex  = um->pbr.metalness.texture;
        const ufbx_texture* roughTex  = um->pbr.roughness.texture;
        const ufbx_texture* aoTex     = um->pbr.ambient_occlusion.texture;
        const ufbx_texture* emisTex   = um->pbr.emission_color.texture ? um->pbr.emission_color.texture : um->fbx.emission_color.texture;

        mat.albedoMap    = resolveUfbxTex(albedoTex, true,  false);
        mat.normalMap    = resolveUfbxTex(normalTex, false, true);
        mat.metallicMap  = resolveUfbxTex(metalTex,  false, false);
        mat.roughnessMap = resolveUfbxTex(roughTex,  false, false);
        mat.aoMap        = resolveUfbxTex(aoTex,     false, false);
        mat.emissiveMap  = resolveUfbxTex(emisTex,   true,  false);
        outScene->materials.push_back(std::move(mat));
    }

    // 2. Convert mesh nodes
    std::vector<uint32_t> triIndices;
    for (size_t ni = 0; ni < scene->nodes.count; ++ni) {
        const ufbx_node* unode = scene->nodes.data[ni];
        if (!unode || !unode->mesh) continue;
        const ufbx_mesh* umesh = unode->mesh;
        if (umesh->num_faces == 0) continue;

        MeshAsset mesh{};
        mesh.bounds = AABB();
        triIndices.resize(umesh->max_face_triangles * 3u);

        const ufbx_matrix toWorld = unode->geometry_to_world;
        const ufbx_matrix normMat = ufbx_matrix_for_normals(&toWorld);

        for (size_t fi = 0; fi < umesh->faces.count; ++fi) {
            const ufbx_face face = umesh->faces.data[fi];
            const uint32_t numTris = ufbx_triangulate_face(triIndices.data(), triIndices.size(), umesh, face);
            for (uint32_t t = 0; t < numTris * 3u; ++t) {
                const uint32_t idx = triIndices[t];
                const ufbx_vec3 pW = ufbx_transform_position(&toWorld, ufbx_get_vertex_vec3(&umesh->vertex_position, idx));

                Vertex v{};
                v.position = Vec3(static_cast<f32>(pW.x), static_cast<f32>(pW.y), static_cast<f32>(pW.z));

                if (umesh->vertex_normal.exists) {
                    const ufbx_vec3 nW = ufbx_transform_direction(&normMat, ufbx_get_vertex_vec3(&umesh->vertex_normal, idx));
                    Vec3 n(static_cast<f32>(nW.x), static_cast<f32>(nW.y), static_cast<f32>(nW.z));
                    const f32 nLen = n.Length();
                    v.normal = (nLen > 1e-5f) ? (n * (1.0f / nLen)) : Vec3::Up();
                } else {
                    v.normal = Vec3::Up();
                }

                if (umesh->vertex_uv.exists) {
                    const ufbx_vec2 uv = ufbx_get_vertex_vec2(&umesh->vertex_uv, idx);
                    v.texCoord = Vec2(static_cast<f32>(uv.x), 1.0f - static_cast<f32>(uv.y));
                }

                if (umesh->vertex_tangent.exists) {
                    const ufbx_vec3 tgW = ufbx_transform_direction(&normMat, ufbx_get_vertex_vec3(&umesh->vertex_tangent, idx));
                    Vec3 tg(static_cast<f32>(tgW.x), static_cast<f32>(tgW.y), static_cast<f32>(tgW.z));
                    const f32 tgLen = tg.Length();
                    if (tgLen > 1e-5f) tg = tg * (1.0f / tgLen);
                    v.tangent = Vec4(tg.x, tg.y, tg.z, 1.0f);
                }

                mesh.bounds.Expand(v.position);
                mesh.indices.push_back(static_cast<u32>(mesh.vertices.size()));
                mesh.vertices.push_back(v);
            }
        }

        if (mesh.vertices.empty() || mesh.indices.empty()) continue;

        mesh.vertexCount = static_cast<u32>(mesh.vertices.size());
        mesh.indexCount  = static_cast<u32>(mesh.indices.size());

        std::string gpuErr;
        if (!UploadMeshToGpu(mesh, &gpuErr)) {
            if (outError) *outError = gpuErr;
            continue;
        }

        const i32 meshIdx = static_cast<i32>(outScene->meshes.size());
        outScene->meshes.push_back(std::move(mesh));

        i32 matIdx = -1;
        if (umesh->materials.count > 0 && umesh->materials.data[0]) {
            const ufbx_material* firstMat = umesh->materials.data[0];
            for (size_t mi = 0; mi < scene->materials.count; ++mi) {
                if (scene->materials.data[mi] == firstMat) {
                    matIdx = static_cast<i32>(mi);
                    break;
                }
            }
        }

        SceneNode node{};
        node.name = (unode->name.length > 0)
            ? std::string(unode->name.data, unode->name.length)
            : (outScene->name + "_FBX_" + std::to_string(meshIdx));
        node.meshIndex     = meshIdx;
        node.materialIndex = matIdx;
        const i32 nodeIdx  = static_cast<i32>(outScene->nodes.size());
        outScene->nodes.push_back(std::move(node));
        outScene->rootNodes.push_back(nodeIdx);
    }

    const size_t animCount = scene->anim_stacks.count;
    ufbx_free_scene(scene);

    if (outScene->meshes.empty()) {
        if (outError) {
            if (animCount > 0) {
                *outError = "El archivo .fbx solo contiene animacion (" + std::to_string(animCount) +
                            " clips) sin malla (ej. Mixamo 'Without Skin'). Exporta con 'With Skin' para importar el personaje.";
            } else {
                *outError = "El archivo .fbx no contiene mallas validas.";
            }
        }
        return false;
    }
    return true;
#elif defined(STRATA_HAS_ASSIMP) && STRATA_HAS_ASSIMP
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
