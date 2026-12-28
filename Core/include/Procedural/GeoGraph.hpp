#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "Procedural/FastNoiseLite.h"
#include "Procedural/ProceduralTerrainAndPCG.hpp"
#include <nlohmann/json.hpp>

#if defined(STRATA_HAS_MANIFOLD) && STRATA_HAS_MANIFOLD
#include <manifold/manifold.h>
#endif

#if defined(STRATA_HAS_EARCUT) && STRATA_HAS_EARCUT
#include <mapbox/earcut.hpp>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <string>
#include <vector>

namespace StrataEngine::Procedural {

// Unified Geometry & PCG Stream container (Blender Geometry Nodes + UE5 PCG Point Data)
struct GeoVertex {
    Vec3 position = Vec3::Zero();
    Vec3 normal   = Vec3(0.0f, 1.0f, 0.0f);
    Vec2 uv       = Vec2::Zero();
};

struct GeoPoint {
    Vec3 position = Vec3::Zero();
    Vec3 normal   = Vec3(0.0f, 1.0f, 0.0f);
    Vec3 rotation = Vec3::Zero(); // Euler radians
    Vec3 scale    = Vec3::One();
    f32  density  = 1.0f;
    u32  id       = 0;
};

struct GeoInstance {
    std::string sourceEntityName; // Real scene entity to clone/duplicate (if non-empty)
    std::string assetPath;        // Optional mesh/asset path fallback
    Vec3 position = Vec3::Zero();
    Vec3 rotation = Vec3::Zero();
    Vec3 scale    = Vec3::One();
    Vec3 color    = Vec3(0.35f, 0.72f, 0.35f);
    bool copyCollider = false;
};

struct GeoSet {
    std::vector<GeoVertex>   vertices;
    std::vector<u32>         indices;
    std::vector<GeoPoint>    points;
    std::vector<GeoInstance> instances;
    std::string              activeSourceEntity; // Set by ObjectInfo node

    void Clear() noexcept {
        vertices.clear();
        indices.clear();
        points.clear();
        instances.clear();
        activeSourceEntity.clear();
    }
};

enum class GeoNodeType : u8 {
    MeshGrid = 0,
    MeshCube,
    SetPositionNoise,
    TransformGeometry,
    DistributePointsOnFaces,
    InstanceOnPoints,
    // --- Scene & UE5 PCG Extensions ---
    ObjectInfo,
    TerrainSurfaceSampler,
    SplineSampler,
    SelfPruning,
    DensityNoiseFilter,
    SlopeAltitudeFilter,
    BoundsExclusion,
    RandomizeTransform,
    ArrayDuplicate,
    MeshCylinder,
    MeshSphere,
    FillPolygon2D,
    MeshBooleanCSG,
    Count
};

inline const char* GeoNodeTypeName(GeoNodeType t) noexcept {
    static constexpr const char* kNames[] = {
        "Mesh Grid",
        "Mesh Cube",
        "Set Position (FastNoise)",
        "Transform Geometry",
        "Distribute Points on Faces",
        "Instance on Points",
        "Object Info (Scene Entity)",
        "Terrain Surface Sampler (PCG)",
        "Spline / Curve Sampler (PCG)",
        "Self-Pruning / Poisson (PCG)",
        "Density Noise Filter (PCG)",
        "Slope & Altitude Filter (PCG)",
        "Bounds Exclusion / Diff (PCG)",
        "Randomize Transform (PCG)",
        "Array Duplicate (Linear/Radial)",
        "Mesh Cylinder",
        "Mesh Sphere",
        "Fill Polygon 2D (earcut)",
        "Mesh Boolean CSG (Manifold)"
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

    // Primitive / Grid / Sampler params
    f32  sizeX     = 16.0f;
    f32  sizeZ     = 16.0f;
    i32  subdivX   = 16;
    i32  subdivZ   = 16;

    // FastNoiseLite params
    i32  noiseType      = 0;     // 0=OpenSimplex2, 1=Perlin, 2=Cellular(Voronoi), 3=Value
    f32  noiseScale     = 0.15f;
    f32  noiseStrength  = 1.4f;
    i32  noiseSeed      = 1337;

    // Transform / Array params
    Vec3 translation    = Vec3::Zero();
    Vec3 rotationDeg    = Vec3::Zero();
    Vec3 scale          = Vec3::One();
    i32  arrayCount     = 6;
    bool arrayRadial    = false;
    f32  arrayRadius    = 4.0f;

    // Scene & PCG params
    std::string targetEntityName;  // ObjectInfo / InstanceOnPoints source entity
    std::string excludeTag = "Road"; // BoundsExclusion tag filter
    f32  excludePadding = 1.5f;
    f32  pruneRadius    = 1.5f;    // SelfPruning minimum distance
    f32  densityThreshold = 0.0f;  // DensityNoiseFilter threshold [-1..1]
    f32  minAltitude    = -10.0f;
    f32  maxAltitude    = 50.0f;
    f32  maxSlopeDeg    = 35.0f;
    bool copyCollider   = false;

    // CSG Boolean params (Manifold)
    i32  csgOp          = 1;       // 0=Union, 1=Difference, 2=Intersection
    f32  csgCutRadius   = 1.2f;

    // Scatter / Instance params
    i32         pointCount      = 24;
    f32         minScale        = 0.75f;
    f32         maxScale        = 1.35f;
    f32         alignToNormal   = 0.5f;
    f32         randomYawDeg    = 360.0f;
    f32         posJitter       = 0.25f;
    std::string instanceAsset;
    Vec3        instanceColor   = Vec3(0.30f, 0.72f, 0.32f);
};

inline f32 GeoHash2D(i32 x, i32 z, i32 seed) noexcept {
    u32 h = static_cast<u32>(x) * 374761393u + static_cast<u32>(z) * 668265263u + static_cast<u32>(seed) * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return static_cast<f32>((h ^ (h >> 16u)) & 0xFFFFu) / 65535.0f;
}

inline FastNoiseLite MakeFastNoise(i32 noiseType, f32 freq, i32 seed) noexcept {
    FastNoiseLite fnl(seed);
    fnl.SetFrequency(std::max(0.001f, freq));
    fnl.SetFractalType(FastNoiseLite::FractalType_FBm);
    fnl.SetFractalOctaves(4);
    switch (noiseType) {
        case 1:  fnl.SetNoiseType(FastNoiseLite::NoiseType_Perlin);       break;
        case 2:  fnl.SetNoiseType(FastNoiseLite::NoiseType_Cellular);     break;
        case 3:  fnl.SetNoiseType(FastNoiseLite::NoiseType_Value);        break;
        default: fnl.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2); break;
    }
    return fnl;
}

inline f32 GeoFbmField(const Vec3& pos, f32 scale, i32 seed, i32 noiseType = 0) noexcept {
    FastNoiseLite fnl = MakeFastNoise(noiseType, scale, seed);
    return fnl.GetNoise(pos.x, pos.y, pos.z);
}

struct GeoGraphAsset {
    std::string name = "Procedural_PCG_Graph";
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
        g.name = "Strata_GeoPCG_Starter";

        auto& grid = g.AddNode(GeoNodeType::TerrainSurfaceSampler, "Terrain Sampler", 25.0f, 50.0f);
        grid.sizeX = 24.0f;
        grid.sizeZ = 24.0f;
        grid.pointCount = 48;
        grid.noiseSeed = 42;

        auto& prune = g.AddNode(GeoNodeType::SelfPruning, "Self-Pruning (Poisson)", 230.0f, 50.0f);
        prune.pruneRadius = 1.8f;

        auto& randT = g.AddNode(GeoNodeType::RandomizeTransform, "Randomize Transform", 435.0f, 50.0f);
        randT.minScale = 0.7f;
        randT.maxScale = 1.4f;
        randT.randomYawDeg = 360.0f;

        auto& inst = g.AddNode(GeoNodeType::InstanceOnPoints, "Instance Scene Object", 640.0f, 50.0f);
        inst.instanceColor = Vec3(0.28f, 0.72f, 0.36f);

        return g;
    }

    // Evaluates the unified Geometry + PCG Stream (optionally reading live entities & terrain from sceneReg)
    GeoSet Evaluate(entt::registry* sceneReg = nullptr) const {
        GeoSet geo;

        for (const auto& n : nodes) {
            if (!n.enabled) continue;

            switch (n.type) {
                case GeoNodeType::ObjectInfo: {
                    geo.activeSourceEntity = n.targetEntityName;
                    if (sceneReg && !n.targetEntityName.empty()) {
                        for (auto [e, tag] : sceneReg->view<TagComponent>().each()) {
                            if (tag.name != n.targetEntityName) continue;
                            if (const auto* mc = sceneReg->try_get<MeshComponent>(e)) {
                                if (!mc->cpuVertices.empty()) {
                                    geo.vertices.clear();
                                    geo.vertices.reserve(mc->cpuVertices.size());
                                    for (const auto& p : mc->cpuVertices) {
                                        GeoVertex gv;
                                        gv.position = p;
                                        geo.vertices.push_back(gv);
                                    }
                                    geo.indices = mc->cpuIndices;
                                }
                            }
                            break;
                        }
                    }
                    break;
                }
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
                case GeoNodeType::MeshCylinder: {
                    geo.vertices.clear();
                    geo.indices.clear();
                    const i32 segs = std::clamp(n.subdivX, 6, 48);
                    const f32 rad = std::max(0.1f, n.sizeX * 0.5f);
                    const f32 h   = std::max(0.1f, n.sizeZ);
                    for (i32 i = 0; i < segs; ++i) {
                        const f32 ang = (static_cast<f32>(i) / static_cast<f32>(segs)) * 6.2831853f;
                        const f32 cx = std::cos(ang), sz = std::sin(ang);
                        geo.vertices.push_back({ Vec3(cx * rad, 0.0f, sz * rad), Vec3(cx, 0.0f, sz), Vec2(static_cast<f32>(i) / segs, 0.0f) });
                        geo.vertices.push_back({ Vec3(cx * rad, h,    sz * rad), Vec3(cx, 0.0f, sz), Vec2(static_cast<f32>(i) / segs, 1.0f) });
                    }
                    for (i32 i = 0; i < segs; ++i) {
                        const u32 a = static_cast<u32>(i * 2);
                        const u32 b = static_cast<u32>(((i + 1) % segs) * 2);
                        geo.indices.push_back(a); geo.indices.push_back(b); geo.indices.push_back(a + 1);
                        geo.indices.push_back(b); geo.indices.push_back(b + 1); geo.indices.push_back(a + 1);
                    }
                    break;
                }
                case GeoNodeType::MeshSphere: {
                    geo.vertices.clear();
                    geo.indices.clear();
                    const i32 rings = std::clamp(n.subdivZ, 4, 24);
                    const i32 segs  = std::clamp(n.subdivX, 6, 32);
                    const f32 rad   = std::max(0.1f, n.sizeX * 0.5f);
                    for (i32 r = 0; r <= rings; ++r) {
                        const f32 v = static_cast<f32>(r) / static_cast<f32>(rings);
                        const f32 phi = v * 3.14159265f;
                        for (i32 s = 0; s <= segs; ++s) {
                            const f32 u = static_cast<f32>(s) / static_cast<f32>(segs);
                            const f32 th = u * 6.2831853f;
                            Vec3 nrm(std::sin(phi) * std::cos(th), std::cos(phi), std::sin(phi) * std::sin(th));
                            geo.vertices.push_back({ nrm * rad, nrm, Vec2(u, v) });
                        }
                    }
                    const u32 stride = static_cast<u32>(segs + 1);
                    for (i32 r = 0; r < rings; ++r) {
                        for (i32 s = 0; s < segs; ++s) {
                            u32 i0 = static_cast<u32>(r) * stride + static_cast<u32>(s);
                            geo.indices.push_back(i0); geo.indices.push_back(i0 + stride); geo.indices.push_back(i0 + 1);
                            geo.indices.push_back(i0 + 1); geo.indices.push_back(i0 + stride); geo.indices.push_back(i0 + stride + 1);
                        }
                    }
                    break;
                }
                case GeoNodeType::FillPolygon2D: {
                    // Triangulate a procedural star/polygon loop in XZ using mapbox::earcut
                    geo.vertices.clear();
                    geo.indices.clear();
                    const i32 sides = std::clamp(n.subdivX, 3, 32);
                    const f32 rad = std::max(0.2f, n.sizeX * 0.5f);
                    std::vector<std::array<f32, 2>> ring;
                    ring.reserve(static_cast<size_t>(sides));
                    for (i32 i = 0; i < sides; ++i) {
                        const f32 ang = (static_cast<f32>(i) / static_cast<f32>(sides)) * 6.2831853f;
                        const f32 r = rad * (1.0f + GeoFbmField(Vec3(std::cos(ang), 0.0f, std::sin(ang)), n.noiseScale, n.noiseSeed, n.noiseType) * 0.25f);
                        const f32 px = std::cos(ang) * r;
                        const f32 pz = std::sin(ang) * r;
                        ring.push_back({ px, pz });
                        geo.vertices.push_back({ Vec3(px, 0.0f, pz), Vec3(0.0f, 1.0f, 0.0f), Vec2(px / rad * 0.5f + 0.5f, pz / rad * 0.5f + 0.5f) });
                    }
#if defined(STRATA_HAS_EARCUT) && STRATA_HAS_EARCUT
                    std::vector<std::vector<std::array<f32, 2>>> polygon = { ring };
                    geo.indices = mapbox::earcut<u32>(polygon);
#else
                    for (u32 i = 1; i + 1 < static_cast<u32>(sides); ++i) {
                        geo.indices.push_back(0); geo.indices.push_back(i); geo.indices.push_back(i + 1);
                    }
#endif
                    break;
                }
                case GeoNodeType::MeshBooleanCSG: {
#if defined(STRATA_HAS_MANIFOLD) && STRATA_HAS_MANIFOLD
                    if (geo.vertices.size() >= 4 && geo.indices.size() >= 12) {
                        manifold::MeshGL inMesh;
                        inMesh.numProp = 3;
                        inMesh.vertProperties.reserve(geo.vertices.size() * 3u);
                        for (const auto& v : geo.vertices) {
                            inMesh.vertProperties.push_back(v.position.x);
                            inMesh.vertProperties.push_back(v.position.y);
                            inMesh.vertProperties.push_back(v.position.z);
                        }
                        inMesh.triVerts = geo.indices;
                        manifold::Manifold baseM(inMesh);
                        manifold::Manifold cutter = manifold::Manifold::Sphere(std::max(0.1f, n.csgCutRadius))
                            .Translate({ n.translation.x, n.translation.y, n.translation.z });
                        manifold::Manifold result = (n.csgOp == 0) ? (baseM + cutter)
                                                  : (n.csgOp == 2) ? (baseM ^ cutter)
                                                                   : (baseM - cutter);
                        manifold::MeshGL outM = result.GetMeshGL();
                        if (!outM.vertProperties.empty() && !outM.triVerts.empty()) {
                            const size_t nv = outM.vertProperties.size() / outM.numProp;
                            geo.vertices.resize(nv);
                            for (size_t i = 0; i < nv; ++i) {
                                geo.vertices[i].position = Vec3(
                                    outM.vertProperties[i * outM.numProp + 0],
                                    outM.vertProperties[i * outM.numProp + 1],
                                    outM.vertProperties[i * outM.numProp + 2]);
                                geo.vertices[i].normal = Vec3(0.0f, 1.0f, 0.0f);
                            }
                            geo.indices = outM.triVerts;
                        }
                    }
#endif
                    break;
                }
                case GeoNodeType::SetPositionNoise: {
                    FastNoiseLite fnl = MakeFastNoise(n.noiseType, n.noiseScale, n.noiseSeed);
                    for (auto& v : geo.vertices) {
                        v.position.y += fnl.GetNoise(v.position.x, v.position.z) * n.noiseStrength;
                    }
                    for (auto& p : geo.points) {
                        p.position.y += fnl.GetNoise(p.position.x, p.position.z) * n.noiseStrength;
                    }
                    break;
                }
                case GeoNodeType::TransformGeometry: {
                    const Mat4 rotM = Mat4::RotationEuler(Vec3(DegToRad(n.rotationDeg.x), DegToRad(n.rotationDeg.y), DegToRad(n.rotationDeg.z)));
                    auto xform = [&](const Vec3& p) {
                        Vec3 s(p.x * n.scale.x, p.y * n.scale.y, p.z * n.scale.z);
                        return Vec3(
                            rotM.m[0] * s.x + rotM.m[4] * s.y + rotM.m[8]  * s.z + n.translation.x,
                            rotM.m[1] * s.x + rotM.m[5] * s.y + rotM.m[9]  * s.z + n.translation.y,
                            rotM.m[2] * s.x + rotM.m[6] * s.y + rotM.m[10] * s.z + n.translation.z);
                    };
                    for (auto& v : geo.vertices) v.position = xform(v.position);
                    for (auto& p : geo.points)   p.position = xform(p.position);
                    break;
                }
                case GeoNodeType::TerrainSurfaceSampler: {
                    geo.points.clear();
                    const i32 count = std::clamp(n.pointCount, 1, 512);
                    const f32 halfX = n.sizeX * 0.5f;
                    const f32 halfZ = n.sizeZ * 0.5f;
                    for (i32 i = 0; i < count; ++i) {
                        const f32 rx = GeoHash2D(i, 11, n.noiseSeed);
                        const f32 rz = GeoHash2D(i, 29, n.noiseSeed);
                        const f32 wx = n.translation.x - halfX + rx * n.sizeX;
                        const f32 wz = n.translation.z - halfZ + rz * n.sizeZ;
                        f32 wy = n.translation.y;
                        Vec3 nrm(0.0f, 1.0f, 0.0f);
                        if (sceneReg) {
                            const f32 hC = SampleSceneGroundHeight(*sceneReg, wx, wz, n.translation.y);
                            wy = hC;
                            const f32 hX = SampleSceneGroundHeight(*sceneReg, wx + 0.5f, wz, hC);
                            const f32 hZ = SampleSceneGroundHeight(*sceneReg, wx, wz + 0.5f, hC);
                            Vec3 tX(0.5f, hX - hC, 0.0f);
                            Vec3 tZ(0.0f, hZ - hC, 0.5f);
                            nrm = tZ.Cross(tX).Normalized();
                            if (nrm.y < 0.0f) nrm = nrm * -1.0f;
                        }
                        GeoPoint pt;
                        pt.position = Vec3(wx, wy, wz);
                        pt.normal   = nrm;
                        pt.id       = static_cast<u32>(i);
                        geo.points.push_back(pt);
                    }
                    break;
                }
                case GeoNodeType::SplineSampler: {
                    geo.points.clear();
                    const i32 count = std::clamp(n.pointCount, 2, 256);
                    const f32 len = std::max(1.0f, n.sizeX);
                    const f32 amp = n.sizeZ * 0.25f;
                    for (i32 i = 0; i < count; ++i) {
                        const f32 t = static_cast<f32>(i) / static_cast<f32>(count - 1);
                        const f32 wx = n.translation.x + (t - 0.5f) * len;
                        const f32 wz = n.translation.z + std::sin(t * 6.2831853f) * amp;
                        const f32 dx = len;
                        const f32 dz = std::cos(t * 6.2831853f) * amp * 6.2831853f;
                        f32 wy = n.translation.y;
                        if (sceneReg) {
                            wy = SampleSceneGroundHeight(*sceneReg, wx, wz, n.translation.y);
                        }
                        GeoPoint pt;
                        pt.position = Vec3(wx, wy, wz);
                        pt.rotation = Vec3(0.0f, std::atan2(dx, dz), 0.0f);
                        pt.id       = static_cast<u32>(i);
                        geo.points.push_back(pt);
                    }
                    break;
                }
                case GeoNodeType::DistributePointsOnFaces: {
                    geo.points.clear();
                    if (geo.vertices.empty()) break;
                    const i32 count = std::clamp(n.pointCount, 1, 512);
                    for (i32 i = 0; i < count; ++i) {
                        f32 r0 = GeoHash2D(i, 7, n.noiseSeed);
                        size_t vIdx = static_cast<size_t>(r0 * static_cast<f32>(geo.vertices.size() - 1));
                        const auto& v = geo.vertices[vIdx];
                        GeoPoint pt;
                        pt.position = v.position;
                        pt.normal   = v.normal;
                        pt.rotation = Vec3(0.0f, GeoHash2D(i, 19, n.noiseSeed) * 6.2831853f, 0.0f);
                        pt.id       = static_cast<u32>(i);
                        geo.points.push_back(pt);
                    }
                    break;
                }
                case GeoNodeType::SelfPruning: {
                    // UE5 PCG Self-Pruning (Poisson-Disk radius filtering)
                    const f32 rSq = n.pruneRadius * n.pruneRadius;
                    std::vector<GeoPoint> kept;
                    kept.reserve(geo.points.size());
                    for (const auto& pt : geo.points) {
                        bool overlap = false;
                        for (const auto& k : kept) {
                            const Vec3 d = pt.position - k.position;
                            if ((d.x * d.x + d.y * d.y + d.z * d.z) < rSq) {
                                overlap = true;
                                break;
                            }
                        }
                        if (!overlap) kept.push_back(pt);
                    }
                    geo.points = std::move(kept);
                    break;
                }
                case GeoNodeType::DensityNoiseFilter: {
                    FastNoiseLite fnl = MakeFastNoise(n.noiseType, n.noiseScale, n.noiseSeed);
                    std::vector<GeoPoint> kept;
                    kept.reserve(geo.points.size());
                    for (auto pt : geo.points) {
                        const f32 val = fnl.GetNoise(pt.position.x, pt.position.z);
                        if (val >= n.densityThreshold) {
                            pt.density = std::clamp((val + 1.0f) * 0.5f, 0.0f, 1.0f);
                            kept.push_back(pt);
                        }
                    }
                    geo.points = std::move(kept);
                    break;
                }
                case GeoNodeType::SlopeAltitudeFilter: {
                    const f32 minDotUp = std::cos(DegToRad(std::clamp(n.maxSlopeDeg, 0.0f, 89.0f)));
                    std::vector<GeoPoint> kept;
                    kept.reserve(geo.points.size());
                    for (const auto& pt : geo.points) {
                        if (pt.position.y >= n.minAltitude && pt.position.y <= n.maxAltitude && pt.normal.y >= minDotUp) {
                            kept.push_back(pt);
                        }
                    }
                    geo.points = std::move(kept);
                    break;
                }
                case GeoNodeType::BoundsExclusion: {
                    // UE5 PCG Difference: remove points overlapping scene entities with matching Tag
                    if (!sceneReg || n.excludeTag.empty()) break;
                    struct ExBox { Vec3 bmin, bmax; };
                    std::vector<ExBox> boxes;
                    for (auto [e, tag, tr] : sceneReg->view<TagComponent, TransformComponent>().each()) {
                        if (tag.tag != n.excludeTag && tag.name != n.excludeTag) continue;
                        const Mat4 wm = ComputeEntityWorldMatrix(*sceneReg, e);
                        const Vec3 pos(wm.m[12], wm.m[13], wm.m[14]);
                        Vec3 half(std::abs(tr.scale.x) * 0.5f + n.excludePadding,
                                  std::abs(tr.scale.y) * 0.5f + n.excludePadding,
                                  std::abs(tr.scale.z) * 0.5f + n.excludePadding);
                        boxes.push_back({ pos - half, pos + half });
                    }
                    if (!boxes.empty()) {
                        std::vector<GeoPoint> kept;
                        kept.reserve(geo.points.size());
                        for (const auto& pt : geo.points) {
                            bool blocked = false;
                            for (const auto& b : boxes) {
                                if (pt.position.x >= b.bmin.x && pt.position.x <= b.bmax.x &&
                                    pt.position.z >= b.bmin.z && pt.position.z <= b.bmax.z) {
                                    blocked = true;
                                    break;
                                }
                            }
                            if (!blocked) kept.push_back(pt);
                        }
                        geo.points = std::move(kept);
                    }
                    break;
                }
                case GeoNodeType::RandomizeTransform: {
                    for (size_t i = 0; i < geo.points.size(); ++i) {
                        auto& pt = geo.points[i];
                        const f32 rS  = GeoHash2D(static_cast<i32>(i), 31, n.noiseSeed);
                        const f32 rY  = GeoHash2D(static_cast<i32>(i), 43, n.noiseSeed);
                        const f32 rJx = GeoHash2D(static_cast<i32>(i), 53, n.noiseSeed) * 2.0f - 1.0f;
                        const f32 rJz = GeoHash2D(static_cast<i32>(i), 67, n.noiseSeed) * 2.0f - 1.0f;
                        const f32 sc  = n.minScale + (n.maxScale - n.minScale) * rS;
                        pt.position.x += rJx * n.posJitter;
                        pt.position.z += rJz * n.posJitter;
                        pt.rotation.y += DegToRad(rY * n.randomYawDeg);
                        pt.scale       = Vec3(sc, sc, sc);
                    }
                    break;
                }
                case GeoNodeType::ArrayDuplicate: {
                    const i32 cnt = std::clamp(n.arrayCount, 1, 256);
                    const std::string srcName = !n.targetEntityName.empty() ? n.targetEntityName : geo.activeSourceEntity;
                    for (i32 i = 0; i < cnt; ++i) {
                        GeoInstance inst;
                        inst.sourceEntityName = srcName;
                        inst.color            = n.instanceColor;
                        inst.copyCollider     = n.copyCollider;
                        if (n.arrayRadial) {
                            const f32 ang = (static_cast<f32>(i) / static_cast<f32>(cnt)) * 6.2831853f;
                            inst.position = Vec3(std::cos(ang) * n.arrayRadius, 0.0f, std::sin(ang) * n.arrayRadius) + n.translation;
                            inst.rotation = Vec3(0.0f, -ang, 0.0f);
                        } else {
                            inst.position = n.translation * static_cast<f32>(i);
                            inst.rotation = Vec3(DegToRad(n.rotationDeg.x), DegToRad(n.rotationDeg.y), DegToRad(n.rotationDeg.z)) * static_cast<f32>(i);
                        }
                        inst.scale = n.scale;
                        geo.instances.push_back(std::move(inst));
                    }
                    break;
                }
                case GeoNodeType::InstanceOnPoints: {
                    geo.instances.clear();
                    const std::string srcName = !n.targetEntityName.empty() ? n.targetEntityName : geo.activeSourceEntity;
                    for (size_t i = 0; i < geo.points.size(); ++i) {
                        const auto& pt = geo.points[i];
                        GeoInstance inst;
                        inst.sourceEntityName = srcName;
                        inst.assetPath        = n.instanceAsset;
                        inst.position         = pt.position;
                        inst.rotation         = pt.rotation;
                        if (pt.scale.x == 1.0f && pt.scale.y == 1.0f && pt.scale.z == 1.0f) {
                            const f32 r = GeoHash2D(static_cast<i32>(i), 37, n.noiseSeed);
                            const f32 sc = n.minScale + (n.maxScale - n.minScale) * r;
                            inst.scale = Vec3(sc, sc, sc);
                        } else {
                            inst.scale = pt.scale;
                        }
                        inst.color        = n.instanceColor;
                        inst.copyCollider = n.copyCollider;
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
                { "sizeX", n.sizeX }, { "sizeZ", n.sizeZ }, { "subdivX", n.subdivX }, { "subdivZ", n.subdivZ },
                { "noiseType", n.noiseType }, { "noiseScale", n.noiseScale }, { "noiseStrength", n.noiseStrength }, { "noiseSeed", n.noiseSeed },
                { "translation", { n.translation.x, n.translation.y, n.translation.z } },
                { "rotationDeg", { n.rotationDeg.x, n.rotationDeg.y, n.rotationDeg.z } },
                { "scale", { n.scale.x, n.scale.y, n.scale.z } },
                { "arrayCount", n.arrayCount }, { "arrayRadial", n.arrayRadial }, { "arrayRadius", n.arrayRadius },
                { "targetEntityName", n.targetEntityName }, { "excludeTag", n.excludeTag }, { "excludePadding", n.excludePadding },
                { "pruneRadius", n.pruneRadius }, { "densityThreshold", n.densityThreshold },
                { "minAltitude", n.minAltitude }, { "maxAltitude", n.maxAltitude }, { "maxSlopeDeg", n.maxSlopeDeg },
                { "copyCollider", n.copyCollider }, { "csgOp", n.csgOp }, { "csgCutRadius", n.csgCutRadius },
                { "pointCount", n.pointCount }, { "minScale", n.minScale }, { "maxScale", n.maxScale },
                { "randomYawDeg", n.randomYawDeg }, { "posJitter", n.posJitter },
                { "instanceAsset", n.instanceAsset },
                { "instanceColor", { n.instanceColor.x, n.instanceColor.y, n.instanceColor.z } }
            });
        }
        std::ofstream f(path);
        if (!f.is_open()) return false;
        f << j.dump(2);
        return true;
    }

    bool LoadFromFile(const std::string& path) {
        std::ifstream f(path);
        if (!f.is_open()) return false;
        try {
            nlohmann::json j;
            f >> j;
            name = j.value("name", "GeoGraph");
            nodes.clear();
            nextNodeId = 1;
            if (j.contains("nodes") && j["nodes"].is_array()) {
                for (const auto& jn : j["nodes"]) {
                    GeoNode n;
                    n.id = jn.value("id", nextNodeId++);
                    nextNodeId = std::max(nextNodeId, n.id + 1);
                    n.type = static_cast<GeoNodeType>(jn.value("type", 0));
                    n.name = jn.value("name", "GeoNode");
                    n.enabled = jn.value("enabled", true);
                    if (jn.contains("pos") && jn["pos"].size() == 2) { n.posX = jn["pos"][0]; n.posY = jn["pos"][1]; }
                    n.sizeX = jn.value("sizeX", 16.0f); n.sizeZ = jn.value("sizeZ", 16.0f);
                    n.subdivX = jn.value("subdivX", 16); n.subdivZ = jn.value("subdivZ", 16);
                    n.noiseType = jn.value("noiseType", 0);
                    n.noiseScale = jn.value("noiseScale", 0.15f); n.noiseStrength = jn.value("noiseStrength", 1.4f);
                    n.noiseSeed = jn.value("noiseSeed", 1337);
                    if (jn.contains("translation") && jn["translation"].size() == 3)
                        n.translation = Vec3(jn["translation"][0], jn["translation"][1], jn["translation"][2]);
                    if (jn.contains("rotationDeg") && jn["rotationDeg"].size() == 3)
                        n.rotationDeg = Vec3(jn["rotationDeg"][0], jn["rotationDeg"][1], jn["rotationDeg"][2]);
                    if (jn.contains("scale") && jn["scale"].size() == 3)
                        n.scale = Vec3(jn["scale"][0], jn["scale"][1], jn["scale"][2]);
                    n.arrayCount = jn.value("arrayCount", 6);
                    n.arrayRadial = jn.value("arrayRadial", false);
                    n.arrayRadius = jn.value("arrayRadius", 4.0f);
                    n.targetEntityName = jn.value("targetEntityName", "");
                    n.excludeTag = jn.value("excludeTag", "Road");
                    n.excludePadding = jn.value("excludePadding", 1.5f);
                    n.pruneRadius = jn.value("pruneRadius", 1.5f);
                    n.densityThreshold = jn.value("densityThreshold", 0.0f);
                    n.minAltitude = jn.value("minAltitude", -10.0f);
                    n.maxAltitude = jn.value("maxAltitude", 50.0f);
                    n.maxSlopeDeg = jn.value("maxSlopeDeg", 35.0f);
                    n.copyCollider = jn.value("copyCollider", false);
                    n.csgOp = jn.value("csgOp", 1);
                    n.csgCutRadius = jn.value("csgCutRadius", 1.2f);
                    n.pointCount = jn.value("pointCount", 24);
                    n.minScale = jn.value("minScale", 0.75f); n.maxScale = jn.value("maxScale", 1.35f);
                    n.randomYawDeg = jn.value("randomYawDeg", 360.0f);
                    n.posJitter = jn.value("posJitter", 0.25f);
                    n.instanceAsset = jn.value("instanceAsset", "");
                    if (jn.contains("instanceColor") && jn["instanceColor"].size() == 3)
                        n.instanceColor = Vec3(jn["instanceColor"][0], jn["instanceColor"][1], jn["instanceColor"][2]);
                    nodes.push_back(std::move(n));
                }
            }
            return true;
        } catch (...) {
            return false;
        }
    }
};

} // namespace StrataEngine::Procedural
