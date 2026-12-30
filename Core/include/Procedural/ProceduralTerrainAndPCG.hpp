#pragma once

#include "Core/ECS.hpp"
#include "RHI/Device.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace StrataEngine::Procedural {

struct TerrainVertex {
    f32 pos[3];
    f32 normal[3];
    f32 uv[2];
};

struct TerrainConfig {
    u32 gridResolution = 48;
    f32 worldSize      = 24.0f;
    f32 heightScale    = 3.2f;
    f32 noiseFrequency = 0.16f;
    u32 seed           = 1337u;
};

struct PCGConfig {
    u32 candidateSamples = 180;
    f32 minSpacing       = 1.35f;
    f32 minAltitude      = 0.10f;
    f32 maxAltitude      = 2.60f;
    f32 maxSlopeDeg      = 32.0f;
    u32 seed             = 4242u;
};

inline u32 HashU32(u32 x) noexcept {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

inline f32 Hash2D(i32 ix, i32 iz, u32 seed) noexcept {
    u32 h = HashU32(static_cast<u32>(ix) * 374761393u + static_cast<u32>(iz) * 668265263u + seed * 1442695041u);
    return static_cast<f32>(h & 0x00FFFFFFu) / static_cast<f32>(0x01000000u);
}

inline f32 ValueNoise2D(f32 x, f32 z, u32 seed) noexcept {
    i32 x0 = static_cast<i32>(std::floor(x));
    i32 z0 = static_cast<i32>(std::floor(z));
    f32 fx = x - static_cast<f32>(x0);
    f32 fz = z - static_cast<f32>(z0);

    f32 u = fx * fx * (3.0f - 2.0f * fx);
    f32 v = fz * fz * (3.0f - 2.0f * fz);

    f32 n00 = Hash2D(x0,     z0,     seed);
    f32 n10 = Hash2D(x0 + 1, z0,     seed);
    f32 n01 = Hash2D(x0,     z0 + 1, seed);
    f32 n11 = Hash2D(x0 + 1, z0 + 1, seed);

    f32 nx0 = n00 + (n10 - n00) * u;
    f32 nx1 = n01 + (n11 - n01) * u;
    return nx0 + (nx1 - nx0) * v;
}

inline f32 SampleTerrainHeight(f32 wx, f32 wz, const TerrainConfig& cfg) noexcept {
    f32 amp = 1.0f;
    f32 freq = cfg.noiseFrequency;
    f32 sum = 0.0f;
    f32 norm = 0.0f;

    for (int oct = 0; oct < 4; ++oct) {
        sum  += ValueNoise2D(wx * freq, wz * freq, cfg.seed + static_cast<u32>(oct) * 97u) * amp;
        norm += amp;
        amp  *= 0.5f;
        freq *= 2.05f;
    }

    f32 h = (norm > 1e-5f) ? (sum / norm) : 0.0f;
    return (h - 0.35f) * cfg.heightScale;
}

inline Vec3 SampleTerrainNormal(f32 wx, f32 wz, const TerrainConfig& cfg) noexcept {
    constexpr f32 eps = 0.25f;
    f32 hL = SampleTerrainHeight(wx - eps, wz, cfg);
    f32 hR = SampleTerrainHeight(wx + eps, wz, cfg);
    f32 hD = SampleTerrainHeight(wx, wz - eps, cfg);
    f32 hU = SampleTerrainHeight(wx, wz + eps, cfg);
    return Vec3(hL - hR, 2.0f * eps, hD - hU).Normalized();
}

inline std::string EncodeTerrainUri(const TerrainConfig& cfg) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "procedural://terrain?res=%u&size=%.3f&height=%.3f&freq=%.5f&seed=%u",
                  cfg.gridResolution, cfg.worldSize, cfg.heightScale, cfg.noiseFrequency, cfg.seed);
    return std::string(buf);
}

inline bool PopulateProceduralTerrainMesh(MeshComponent& mc, const TerrainConfig& cfg) {
    const u32 res = std::clamp(cfg.gridResolution, 8u, 128u);
    const f32 halfSize = cfg.worldSize * 0.5f;
    const f32 step = cfg.worldSize / static_cast<f32>(res - 1u);

    std::vector<TerrainVertex> verts;
    std::vector<Vec3> cpuVerts;
    verts.reserve(static_cast<size_t>(res) * res);
    cpuVerts.reserve(static_cast<size_t>(res) * res);

    // Uniform world-space UVs (1 tile every 4 meters) so PBR textures map cleanly without stretch
    constexpr f32 kUvMetersPerTile = 4.0f;
    for (u32 z = 0; z < res; ++z) {
        for (u32 x = 0; x < res; ++x) {
            f32 wx = -halfSize + static_cast<f32>(x) * step;
            f32 wz = -halfSize + static_cast<f32>(z) * step;
            f32 wy = SampleTerrainHeight(wx, wz, cfg);
            Vec3 n = SampleTerrainNormal(wx, wz, cfg);
            f32 u  = (wx + halfSize) / kUvMetersPerTile;
            f32 v  = (wz + halfSize) / kUvMetersPerTile;
            verts.push_back({ { wx, wy, wz }, { n.x, n.y, n.z }, { u, v } });
            cpuVerts.push_back(Vec3(wx, wy, wz));
        }
    }

    std::vector<u32> indices;
    indices.reserve(static_cast<size_t>(res - 1u) * (res - 1u) * 6u);
    for (u32 z = 0; z < res - 1u; ++z) {
        for (u32 x = 0; x < res - 1u; ++x) {
            u32 i00 = z * res + x;
            u32 i10 = z * res + (x + 1u);
            u32 i01 = (z + 1u) * res + x;
            u32 i11 = (z + 1u) * res + (x + 1u);
            indices.push_back(i00); indices.push_back(i01); indices.push_back(i10);
            indices.push_back(i10); indices.push_back(i01); indices.push_back(i11);
        }
    }

    auto& gpu = RHI::GpuDevice::Get();
    RHI::BufferDesc vbDesc{
        verts.size() * sizeof(TerrainVertex),
        sizeof(TerrainVertex),
        RHI::BufferUsage::Vertex,
        RHI::CpuAccess::Write
    };
    RHI::Handle vb = gpu.CreateBuffer(vbDesc);
    if (void* ptr = gpu.MapBuffer(vb)) {
        std::memcpy(ptr, verts.data(), vbDesc.size);
        gpu.UnmapBuffer(vb);
    }

    RHI::BufferDesc ibDesc{
        indices.size() * sizeof(u32),
        sizeof(u32),
        RHI::BufferUsage::Index,
        RHI::CpuAccess::Write
    };
    RHI::Handle ib = gpu.CreateBuffer(ibDesc);
    if (void* ptr = gpu.MapBuffer(ib)) {
        std::memcpy(ptr, indices.data(), ibDesc.size);
        gpu.UnmapBuffer(ib);
    }

    mc.mesh        = vb;
    mc.indexBuffer = ib;
    mc.vertexCount = static_cast<u32>(verts.size());
    mc.indexCount  = static_cast<u32>(indices.size());
    mc.sourcePath  = EncodeTerrainUri(cfg);
    mc.cpuVertices = std::move(cpuVerts);
    mc.cpuIndices  = std::move(indices);
    return vb.Valid() && ib.Valid();
}

inline bool TryRebuildProceduralTerrainFromUri(MeshComponent& mc, const std::string& uri) {
    if (uri.rfind("procedural://terrain?", 0) != 0) return false;
    TerrainConfig cfg{};
    unsigned int res = cfg.gridResolution, seed = cfg.seed;
    float size = cfg.worldSize, height = cfg.heightScale, freq = cfg.noiseFrequency;
    if (std::sscanf(uri.c_str(), "procedural://terrain?res=%u&size=%f&height=%f&freq=%f&seed=%u",
                    &res, &size, &height, &freq, &seed) >= 4) {
        cfg.gridResolution = res;
        cfg.worldSize      = size;
        cfg.heightScale    = height;
        cfg.noiseFrequency = freq;
        cfg.seed           = seed;
    }
    return PopulateProceduralTerrainMesh(mc, cfg);
}

inline entt::entity BuildProceduralTerrainEntity(entt::registry& reg, const TerrainConfig& cfg) {
    auto entity = reg.create();
    auto& tag = reg.emplace<TagComponent>(entity);
    tag.name = "Procedural_Terrain";
    tag.tag  = "Terrain";

    auto& tr = reg.emplace<TransformComponent>(entity);
    tr.position = Vec3::Zero();
    tr.shadowCacheDirty = true;

    auto& mat = reg.emplace<MaterialComponent>(entity);
    mat.albedo = Vec3(0.32f, 0.42f, 0.28f);
    mat.roughness = 0.85f;
    mat.metallic = 0.0f;
    mat.porosity = 0.75f;

    auto& mc = reg.emplace<MeshComponent>(entity);
    mc.castShadow = true;
    mc.visible    = true;
    PopulateProceduralTerrainMesh(mc, cfg);

    // Añadir RigidBody estático + MeshCollider listo para Jolt Physics
    auto& rb = reg.emplace<RigidBodyComponent>(entity);
    rb.isStatic = true;
    rb.friction = 0.7f;
    auto& col = reg.emplace<ColliderComponent>(entity);
    col.type = ColliderComponent::Type::Mesh;

    return entity;
}

inline u32 ScatterPCGBiome(entt::registry& reg, const TerrainConfig& terrainCfg, const PCGConfig& pcgCfg, bool respectWaterLevel = false, f32 waterLevelY = 0.0f) {
    const f32 halfSize = terrainCfg.worldSize * 0.46f;
    const f32 minCosSlope = std::cos(DegToRad(Clamp(pcgCfg.maxSlopeDeg, 1.0f, 89.0f)));
    const f32 minSpacingSq = pcgCfg.minSpacing * pcgCfg.minSpacing;
    const f32 effMinAlt = respectWaterLevel ? std::max(pcgCfg.minAltitude, waterLevelY + 0.35f) : pcgCfg.minAltitude;

    std::vector<Vec3> acceptedPoints;
    acceptedPoints.reserve(pcgCfg.candidateSamples);

    u32 rng = pcgCfg.seed * 747796405u + 2891336453u;
    auto rand01 = [&]() -> f32 {
        rng = HashU32(rng + 1u);
        return static_cast<f32>(rng & 0x00FFFFFFu) / static_cast<f32>(0x01000000u);
    };

    u32 spawned = 0;
    for (u32 i = 0; i < pcgCfg.candidateSamples; ++i) {
        f32 wx = (rand01() * 2.0f - 1.0f) * halfSize;
        f32 wz = (rand01() * 2.0f - 1.0f) * halfSize;
        f32 wy = SampleTerrainHeight(wx, wz, terrainCfg);
        Vec3 n = SampleTerrainNormal(wx, wz, terrainCfg);

        if (wy < effMinAlt || wy > pcgCfg.maxAltitude) continue;
        if (n.y < minCosSlope) continue;

        bool tooClose = false;
        for (const auto& p : acceptedPoints) {
            f32 dx = p.x - wx;
            f32 dz = p.z - wz;
            if (dx * dx + dz * dz < minSpacingSq) {
                tooClose = true;
                break;
            }
        }
        if (tooClose) continue;

        acceptedPoints.push_back(Vec3(wx, wy, wz));

        const bool isRock = (n.y < 0.90f) || (rand01() > 0.65f);
        auto e = reg.create();
        auto& tag = reg.emplace<TagComponent>(e);
        tag.name = (isRock ? "PCG_Rock_" : "PCG_Tree_") + std::to_string(spawned);
        tag.tag  = "PCG";

        auto& tr = reg.emplace<TransformComponent>(e);
        f32 s = 0.45f + rand01() * 0.75f;
        tr.rotation = Vec3(0.0f, rand01() * 6.283185f, 0.0f);
        if (isRock) {
            tr.scale = Vec3(s * 0.9f, s * 0.55f, s * 0.85f);
            tr.position = Vec3(wx, wy + tr.scale.y * 0.35f, wz);
        } else {
            tr.scale = Vec3(s * 0.55f, s * 1.85f, s * 0.55f);
            tr.position = Vec3(wx, wy + tr.scale.y * 0.48f, wz);
        }
        tr.shadowCacheDirty = true;

        auto& mat = reg.emplace<MaterialComponent>(e);
        if (isRock) {
            mat.albedo = Vec3(0.46f, 0.45f, 0.43f);
            mat.roughness = 0.88f;
            mat.porosity = 0.45f;
            mat.lobeModel = MaterialComponent::LobeModel::StandardGGX;
        } else {
            mat.albedo = Vec3(0.18f + rand01() * 0.12f, 0.44f + rand01() * 0.16f, 0.18f);
            mat.roughness = 0.78f;
            mat.porosity = 0.85f;
            mat.lobeModel = MaterialComponent::LobeModel::CharlieSheen;
            mat.sheenColor = Vec3(0.45f, 0.65f, 0.35f);
        }

        spawned++;
    }

    return spawned;
}

// Evaluates the exact surface height Y of any procedural://terrain entity under (worldX, worldZ).
// Returns std::max(baseGroundY, terrainSurfaceY) so characters walk cleanly over hills & valleys.
inline f32 SampleSceneGroundHeight(entt::registry& reg, f32 worldX, f32 worldZ, f32 baseGroundY = 0.0f) noexcept {
    f32 bestY = baseGroundY;
    auto view = reg.view<TransformComponent, MeshComponent>();
    for (auto e : view) {
        const auto& mc = view.get<MeshComponent>(e);
        if (mc.sourcePath.rfind("procedural://terrain?", 0) != 0) continue;

        TerrainConfig cfg{};
        const char* q = mc.sourcePath.c_str() + 21;
        unsigned int res = 48u, seed = 1337u;
        float size = 24.0f, height = 3.2f, freq = 0.16f;
        if (std::sscanf(q, "res=%u&size=%f&height=%f&freq=%f&seed=%u", &res, &size, &height, &freq, &seed) >= 4) {
            cfg.gridResolution = res;
            cfg.worldSize      = size;
            cfg.heightScale    = height;
            cfg.noiseFrequency = freq;
            cfg.seed           = seed;
        }

        const auto& tr = view.get<TransformComponent>(e);
        const f32 sx = (std::abs(tr.scale.x) > 1e-4f) ? tr.scale.x : 1.0f;
        const f32 sy = (std::abs(tr.scale.y) > 1e-4f) ? tr.scale.y : 1.0f;
        const f32 sz = (std::abs(tr.scale.z) > 1e-4f) ? tr.scale.z : 1.0f;
        const f32 lx = (worldX - tr.position.x) / sx;
        const f32 lz = (worldZ - tr.position.z) / sz;
        const f32 half = cfg.worldSize * 0.5f;
        if (lx >= -half && lx <= half && lz >= -half && lz <= half) {
            const f32 localH = SampleTerrainHeight(lx, lz, cfg);
            const f32 worldH = tr.position.y + localH * sy;
            if (worldH > bestY) bestY = worldH;
        }
    }
    return bestY;
}

} // namespace StrataEngine::Procedural
