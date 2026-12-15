#pragma once

#include "Core/Types.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <string>
#include <vector>

namespace StrataEngine::Procedural {

// Unified Geometry Stream container (Blender Geometry Nodes-inspired: Mesh + PointCloud + Instances)
struct GeoVertex {
    Vec3 position = Vec3::Zero();
    Vec3 normal   = Vec3(0.0f, 1.0f, 0.0f);
    Vec2 uv       = Vec2::Zero();
};

struct GeoPoint {
    Vec3 position = Vec3::Zero();
    Vec3 normal   = Vec3(0.0f, 1.0f, 0.0f);
    Vec3 rotation = Vec3::Zero();
    Vec3 scale    = Vec3::One();
    u32  id       = 0;
};

struct GeoInstance {
    std::string assetPath; // Empty = primitive cube/prop placeholder
    Vec3 position = Vec3::Zero();
    Vec3 rotation = Vec3::Zero();
    Vec3 scale    = Vec3::One();
    Vec3 color    = Vec3(0.35f, 0.72f, 0.35f);
};

struct GeoSet {
    std::vector<GeoVertex>   vertices;
    std::vector<u32>         indices;
    std::vector<GeoPoint>    points;
    std::vector<GeoInstance> instances;

    void Clear() noexcept {
        vertices.clear();
        indices.clear();
        points.clear();
        instances.clear();
    }
};

enum class GeoNodeType : u8 {
    MeshGrid = 0,
    MeshCube,
    SetPositionNoise,
    TransformGeometry,
    DistributePointsOnFaces,
    InstanceOnPoints,
    Count
};

inline const char* GeoNodeTypeName(GeoNodeType t) noexcept {
    static constexpr const char* kNames[] = {
        "Mesh Grid", "Mesh Cube", "Set Position (Noise Field)",
        "Transform Geometry", "Distribute Points on Faces", "Instance on Points"
    };
    const auto idx = static_cast<size_t>(t);
    return idx < static_cast<size_t>(GeoNodeType::Count) ? kNames[idx] : "Unknown";
}

struct GeoNode {
    u32         id       = 0;
    GeoNodeType type     = GeoNodeType::MeshGrid;
    std::string name     = "GeoNode";
    bool        enabled  = true;
    f32         posX     = 60.0f;
    f32         posY     = 60.0f;

    // Primitive / Grid params
    f32  sizeX     = 16.0f;
    f32  sizeZ     = 16.0f;
    i32  subdivX   = 16;
    i32  subdivZ   = 16;

    // Noise Field params (deferred per-point evaluation)
    f32  noiseScale     = 0.25f;
    f32  noiseStrength  = 1.4f;
    i32  noiseSeed      = 1337;

    // Transform params
    Vec3 translation    = Vec3::Zero();
    Vec3 rotationDeg    = Vec3::Zero();
    Vec3 scale          = Vec3::One();

    // Scatter / Instance params
    i32         pointCount      = 24;
    f32         minScale        = 0.65f;
    f32         maxScale        = 1.45f;
    f32         alignToNormal   = 0.5f;
    std::string instanceAsset;
    Vec3        instanceColor   = Vec3(0.30f, 0.72f, 0.32f);
};

// Deterministic hash & 2D/3D value noise for GeoField evaluation
inline f32 GeoHash2D(i32 x, i32 z, i32 seed) noexcept {
    u32 h = static_cast<u32>(x) * 374761393u + static_cast<u32>(z) * 668265263u + static_cast<u32>(seed) * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return static_cast<f32>((h ^ (h >> 16u)) & 0xFFFFu) / 65535.0f;
}

inline f32 GeoValueNoise2D(f32 x, f32 z, i32 seed) noexcept {
    const i32 ix = static_cast<i32>(std::floor(x));
    const i32 iz = static_cast<i32>(std::floor(z));
    const f32 fx = x - static_cast<f32>(ix);
    const f32 fz = z - static_cast<f32>(iz);
    const f32 ux = fx * fx * (3.0f - 2.0f * fx);
    const f32 uz = fz * fz * (3.0f - 2.0f * fz);

    const f32 a = GeoHash2D(ix,     iz,     seed);
    const f32 b = GeoHash2D(ix + 1, iz,     seed);
    const f32 c = GeoHash2D(ix,     iz + 1, seed);
    const f32 d = GeoHash2D(ix + 1, iz + 1, seed);
    return (a + (b - a) * ux) + ((c - a) + (a - b - c + d) * ux) * uz;
}

inline f32 GeoFbmField(const Vec3& pos, f32 scale, i32 seed) noexcept {
    f32 sum = 0.0f;
    f32 amp = 0.5f;
    f32 freq = scale;
    for (int oct = 0; oct < 4; ++oct) {
        sum += (GeoValueNoise2D(pos.x * freq, pos.z * freq, seed + oct * 31) * 2.0f - 1.0f) * amp;
        freq *= 2.02f;
        amp  *= 0.5f;
    }
    return sum;
}

struct GeoGraphAsset {
    std::string name = "Procedural_Scatter_Graph";
    std::vector<GeoNode> nodes;
    u32 nextNodeId = 1;

    GeoNode& AddNode(GeoNodeType type, const std::string& label, f32 x, f32 y) {
        GeoNode n;
        n.id = nextNodeId++;
        n.type = type;
        n.name = label;
        n.posX = x;
        n.posY = y;
        nodes.push_back(std::move(n));
        return nodes.back();
    }

    static GeoGraphAsset CreateDefaultStarterGraph() {
        GeoGraphAsset g;
        g.name = "Strata_GeoGraph_Starter";

        auto& grid = g.AddNode(GeoNodeType::MeshGrid, "Base Terrain Grid", 30.0f, 50.0f);
        grid.sizeX = 18.0f;
        grid.sizeZ = 18.0f;
        grid.subdivX = 16;
        grid.subdivZ = 16;

        auto& disp = g.AddNode(GeoNodeType::SetPositionNoise, "Noise Height Field", 240.0f, 50.0f);
        disp.noiseScale = 0.22f;
        disp.noiseStrength = 1.6f;

        auto& dist = g.AddNode(GeoNodeType::DistributePointsOnFaces, "Scatter Points", 450.0f, 50.0f);
        dist.pointCount = 18;
        dist.noiseSeed = 42;

        auto& inst = g.AddNode(GeoNodeType::InstanceOnPoints, "Instance Props", 660.0f, 50.0f);
        inst.minScale = 0.55f;
        inst.maxScale = 1.35f;
        inst.instanceColor = Vec3(0.28f, 0.72f, 0.36f);

        return g;
    }

    // Evaluates the Geometry Stream sequentially (Field evaluation happens in batch per domain)
    GeoSet Evaluate() const {
        GeoSet geo;

        for (const auto& n : nodes) {
            if (!n.enabled) continue;

            switch (n.type) {
                case GeoNodeType::MeshGrid: {
                    geo.vertices.clear();
                    geo.indices.clear();
                    const i32 sx = std::clamp(n.subdivX, 1, 64);
                    const i32 sz = std::clamp(n.subdivZ, 1, 64);
                    const f32 halfX = n.sizeX * 0.5f;
                    const f32 halfZ = n.sizeZ * 0.5f;
                    for (i32 z = 0; z <= sz; ++z) {
                        for (i32 x = 0; x <= sx; ++x) {
                            f32 u = static_cast<f32>(x) / static_cast<f32>(sx);
                            f32 v = static_cast<f32>(z) / static_cast<f32>(sz);
                            GeoVertex gv;
                            gv.position = Vec3(-halfX + u * n.sizeX, 0.0f, -halfZ + v * n.sizeZ);
                            gv.normal   = Vec3(0.0f, 1.0f, 0.0f);
                            gv.uv       = Vec2(u * 4.0f, v * 4.0f);
                            geo.vertices.push_back(gv);
                        }
                    }
                    const u32 stride = static_cast<u32>(sx + 1);
                    for (i32 z = 0; z < sz; ++z) {
                        for (i32 x = 0; x < sx; ++x) {
                            u32 i0 = static_cast<u32>(z) * stride + static_cast<u32>(x);
                            u32 i1 = i0 + 1;
                            u32 i2 = i0 + stride;
                            u32 i3 = i2 + 1;
                            geo.indices.push_back(i0); geo.indices.push_back(i2); geo.indices.push_back(i1);
                            geo.indices.push_back(i1); geo.indices.push_back(i2); geo.indices.push_back(i3);
                        }
                    }
                    break;
                }
                case GeoNodeType::MeshCube: {
                    geo.vertices.clear();
                    geo.indices.clear();
                    const f32 hx = n.sizeX * 0.5f, hy = n.sizeX * 0.5f, hz = n.sizeZ * 0.5f;
                    const Vec3 corners[8] = {
                        {-hx,-hy,-hz}, { hx,-hy,-hz}, { hx, hy,-hz}, {-hx, hy,-hz},
                        {-hx,-hy, hz}, { hx,-hy, hz}, { hx, hy, hz}, {-hx, hy, hz}
                    };
                    for (int i = 0; i < 8; ++i) {
                        GeoVertex gv;
                        gv.position = corners[i];
                        gv.normal = corners[i].Normalized();
                        gv.uv = Vec2(static_cast<f32>(i & 1), static_cast<f32>((i >> 1) & 1));
                        geo.vertices.push_back(gv);
                    }
                    const u32 idx[36] = {
                        0,1,2, 0,2,3, 4,6,5, 4,7,6,
                        0,4,5, 0,5,1, 2,6,7, 2,7,3,
                        0,3,7, 0,7,4, 1,5,6, 1,6,2
                    };
                    geo.indices.assign(idx, idx + 36);
                    break;
                }
                case GeoNodeType::SetPositionNoise: {
                    // Batch Field evaluation across Point domain
                    for (auto& v : geo.vertices) {
                        f32 h = GeoFbmField(v.position, n.noiseScale, n.noiseSeed) * n.noiseStrength;
                        v.position.y += h;
                    }
                    break;
                }
                case GeoNodeType::TransformGeometry: {
                    for (auto& v : geo.vertices) {
                        v.position.x = v.position.x * n.scale.x + n.translation.x;
                        v.position.y = v.position.y * n.scale.y + n.translation.y;
                        v.position.z = v.position.z * n.scale.z + n.translation.z;
                    }
                    for (auto& p : geo.points) {
                        p.position.x = p.position.x * n.scale.x + n.translation.x;
                        p.position.y = p.position.y * n.scale.y + n.translation.y;
                        p.position.z = p.position.z * n.scale.z + n.translation.z;
                    }
                    break;
                }
                case GeoNodeType::DistributePointsOnFaces: {
                    geo.points.clear();
                    if (geo.indices.size() >= 3) {
                        const size_t triCount = geo.indices.size() / 3;
                        const i32 count = std::clamp(n.pointCount, 1, 256);
                        for (i32 i = 0; i < count; ++i) {
                            f32 r0 = GeoHash2D(i, 1, n.noiseSeed);
                            f32 r1 = GeoHash2D(i, 2, n.noiseSeed);
                            f32 r2 = GeoHash2D(i, 3, n.noiseSeed);
                            size_t tri = static_cast<size_t>(r0 * static_cast<f32>(triCount)) % triCount;
                            const auto& v0 = geo.vertices[geo.indices[tri * 3 + 0]];
                            const auto& v1 = geo.vertices[geo.indices[tri * 3 + 1]];
                            const auto& v2 = geo.vertices[geo.indices[tri * 3 + 2]];

                            // Uniform barycentric sampling
                            if (r1 + r2 > 1.0f) { r1 = 1.0f - r1; r2 = 1.0f - r2; }
                            f32 r3 = 1.0f - r1 - r2;

                            GeoPoint pt;
                            pt.id = static_cast<u32>(i);
                            pt.position = v0.position * r1 + v1.position * r2 + v2.position * r3;
                            Vec3 edge1 = v1.position - v0.position;
                            Vec3 edge2 = v2.position - v0.position;
                            Vec3 fn = edge1.Cross(edge2);
                            pt.normal = (fn.Length() > 1e-5f) ? fn.Normalized() : Vec3(0.0f, 1.0f, 0.0f);
                            pt.rotation = Vec3(0.0f, GeoHash2D(i, 4, n.noiseSeed) * 6.2831853f, 0.0f);
                            geo.points.push_back(pt);
                        }
                    }
                    break;
                }
                case GeoNodeType::InstanceOnPoints: {
                    geo.instances.clear();
                    for (const auto& pt : geo.points) {
                        f32 rs = GeoHash2D(static_cast<i32>(pt.id), 7, n.noiseSeed);
                        f32 sc = n.minScale + (n.maxScale - n.minScale) * rs;
                        GeoInstance inst;
                        inst.assetPath = n.instanceAsset;
                        inst.position  = pt.position + Vec3(0.0f, sc * 0.5f, 0.0f);
                        inst.rotation  = pt.rotation;
                        inst.scale     = Vec3(sc, sc * 1.4f, sc);
                        inst.color     = n.instanceColor;
                        geo.instances.push_back(std::move(inst));
                    }
                    break;
                }
                default:
                    break;
            }
        }

        return geo;
    }

    bool SaveToFile(const std::string& path) const {
        nlohmann::json j;
        j["name"] = name;
        auto& arr = j["nodes"] = nlohmann::json::array();
        for (const auto& n : nodes) {
            arr.push_back({
                { "id", n.id }, { "type", static_cast<int>(n.type) }, { "name", n.name },
                { "enabled", n.enabled }, { "pos", { n.posX, n.posY } },
                { "sizeX", n.sizeX }, { "sizeZ", n.sizeZ },
                { "subdivX", n.subdivX }, { "subdivZ", n.subdivZ },
                { "noiseScale", n.noiseScale }, { "noiseStrength", n.noiseStrength }, { "noiseSeed", n.noiseSeed },
                { "pointCount", n.pointCount }, { "minScale", n.minScale }, { "maxScale", n.maxScale },
                { "instanceAsset", n.instanceAsset },
                { "instanceColor", { n.instanceColor.x, n.instanceColor.y, n.instanceColor.z } }
            });
        }
        std::ofstream f(path);
        if (!f.is_open()) return false;
        f << j.dump(2);
        return true;
    }
};

} // namespace StrataEngine::Procedural
