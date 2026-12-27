#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "Gameplay/RecastDetourPlugin.hpp"
#include "Procedural/ProceduralTerrainAndPCG.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <queue>
#include <string>
#include <vector>

namespace StrataEngine::Gameplay {

struct NavMeshConfig {
    Vec3 boundsMin     = Vec3(-30.0f, -2.0f, -30.0f);
    Vec3 boundsMax     = Vec3( 30.0f, 10.0f,  30.0f);
    f32  cellSize      = 0.85f;
    f32  agentRadius   = 0.45f;
    f32  maxStepHeight = 0.65f;
    f32  groundY       = 0.0f;
};

struct NavMeshDebugSettings {
    bool showNavMesh     = false;
    bool showVisionCones = true;
    bool showPaths       = true;
    bool showStateLabels = true;

    static NavMeshDebugSettings& Get() noexcept {
        static NavMeshDebugSettings inst;
        return inst;
    }
};

class NavMeshGrid {
public:
    NavMeshConfig    config{};
    u32              gridW = 0;
    u32              gridH = 0;
    u32              walkableCount = 0;
    std::vector<u8>  walkable; // 1 = walkable, 0 = blocked
    std::vector<f32> height;

    bool IsBaked() const noexcept { return gridW > 0 && gridH > 0 && walkable.size() == static_cast<size_t>(gridW) * gridH; }

    Vec3 CellToWorld(u32 gx, u32 gz) const noexcept {
        const size_t idx = static_cast<size_t>(gz) * gridW + gx;
        const f32 y = (idx < height.size()) ? height[idx] : config.groundY;
        return Vec3(
            config.boundsMin.x + (static_cast<f32>(gx) + 0.5f) * config.cellSize,
            y,
            config.boundsMin.z + (static_cast<f32>(gz) + 0.5f) * config.cellSize);
    }

    bool WorldToCell(const Vec3& wp, int& outX, int& outZ) const noexcept {
        if (!IsBaked()) return false;
        outX = static_cast<int>(std::floor((wp.x - config.boundsMin.x) / config.cellSize));
        outZ = static_cast<int>(std::floor((wp.z - config.boundsMin.z) / config.cellSize));
        return outX >= 0 && outZ >= 0 && outX < static_cast<int>(gridW) && outZ < static_cast<int>(gridH);
    }

    bool IsCellWalkable(int gx, int gz) const noexcept {
        if (gx < 0 || gz < 0 || gx >= static_cast<int>(gridW) || gz >= static_cast<int>(gridH)) return false;
        return walkable[static_cast<size_t>(gz) * gridW + static_cast<size_t>(gx)] != 0u;
    }

    void BakeFromRegistry(entt::registry* reg) {
        const f32 cs = std::clamp(config.cellSize, 0.25f, 4.0f);
        config.cellSize = cs;
        const f32 spanX = std::max(cs, config.boundsMax.x - config.boundsMin.x);
        const f32 spanZ = std::max(cs, config.boundsMax.z - config.boundsMin.z);

        gridW = std::clamp(static_cast<u32>(std::ceil(spanX / cs)), 4u, 256u);
        gridH = std::clamp(static_cast<u32>(std::ceil(spanZ / cs)), 4u, 256u);
        walkable.assign(static_cast<size_t>(gridW) * gridH, 1u);
        height.assign(static_cast<size_t>(gridW) * gridH, config.groundY);

        struct ObstacleBox { Vec3 bMin, bMax; };
        std::vector<ObstacleBox> obstacles;

        if (reg) {
            for (auto [e, tr] : reg->view<TransformComponent>().each()) {
                if (reg->all_of<CharacterControllerComponent>(e) || reg->all_of<AIAgentComponent>(e) ||
                    reg->all_of<TriggerVolumeComponent>(e) || reg->all_of<LightComponent>(e) ||
                    reg->all_of<CameraComponent>(e) || reg->all_of<Sprite2DComponent>(e)) {
                    continue;
                }
                const auto* tag = reg->try_get<TagComponent>(e);
                if (tag && (!tag->visible || tag->tag == "Group")) continue;

                const auto* rb   = reg->try_get<RigidBodyComponent>(e);
                const auto* mesh = reg->try_get<MeshComponent>(e);
                if ((!rb || !rb->isStatic) && !mesh) continue;
                // Procedural terrain is the walkable surface, not a blocking wall
                if (mesh && mesh->sourcePath.rfind("procedural://terrain?", 0) == 0) continue;

                const Mat4 w = ComputeEntityWorldMatrix(*reg, e);
                Vec3 bMin, bMax;
                if (mesh && mesh->hasBounds) {
                    bMin = Vec3( 1e30f,  1e30f,  1e30f);
                    bMax = Vec3(-1e30f, -1e30f, -1e30f);
                    const Vec3 c[2] = { mesh->boundsMin, mesh->boundsMax };
                    for (int ix = 0; ix < 2; ++ix)
                        for (int iy = 0; iy < 2; ++iy)
                            for (int iz = 0; iz < 2; ++iz) {
                                const f32 vx = c[ix].x, vy = c[iy].y, vz = c[iz].z;
                                const Vec3 pt(
                                    w.m[0]*vx + w.m[4]*vy + w.m[8]*vz  + w.m[12],
                                    w.m[1]*vx + w.m[5]*vy + w.m[9]*vz  + w.m[13],
                                    w.m[2]*vx + w.m[6]*vy + w.m[10]*vz + w.m[14]);
                                bMin.x = std::min(bMin.x, pt.x); bMin.y = std::min(bMin.y, pt.y); bMin.z = std::min(bMin.z, pt.z);
                                bMax.x = std::max(bMax.x, pt.x); bMax.y = std::max(bMax.y, pt.y); bMax.z = std::max(bMax.z, pt.z);
                            }
                } else {
                    const Vec3 pos(w.m[12], w.m[13], w.m[14]);
                    Vec3 half(std::abs(tr.scale.x) * 0.5f, std::abs(tr.scale.y) * 0.5f, std::abs(tr.scale.z) * 0.5f);
                    if (const auto* col = reg->try_get<ColliderComponent>(e)) {
                        half.x *= col->boxSize.x; half.y *= col->boxSize.y; half.z *= col->boxSize.z;
                    }
                    bMin = pos - half;
                    bMax = pos + half;
                }

                // Skip flat ground slabs (walkable floor)
                const f32 topAboveGround = bMax.y - config.groundY;
                if (topAboveGround <= config.maxStepHeight) continue;
                if (bMin.y > config.groundY + 3.0f) continue; // overhead ceiling

                bMin.x -= config.agentRadius; bMin.z -= config.agentRadius;
                bMax.x += config.agentRadius; bMax.z += config.agentRadius;
                obstacles.push_back({ bMin, bMax });
            }
        }

        // 1. Sample 3D procedural terrain elevation per cell
        if (reg) {
            for (u32 gz = 0; gz < gridH; ++gz) {
                for (u32 gx = 0; gx < gridW; ++gx) {
                    const f32 wx = config.boundsMin.x + (static_cast<f32>(gx) + 0.5f) * config.cellSize;
                    const f32 wz = config.boundsMin.z + (static_cast<f32>(gz) + 0.5f) * config.cellSize;
                    height[static_cast<size_t>(gz) * gridW + gx] =
                        Procedural::SampleSceneGroundHeight(*reg, wx, wz, config.groundY);
                }
            }
        }

        // 2. Mark obstacles & steep cliffs (slope > maxStepHeight) non-walkable
        walkableCount = 0;
        for (u32 gz = 0; gz < gridH; ++gz) {
            for (u32 gx = 0; gx < gridW; ++gx) {
                const size_t idx = static_cast<size_t>(gz) * gridW + gx;
                const Vec3 p = CellToWorld(gx, gz);
                bool blocked = false;
                for (const auto& ob : obstacles) {
                    if (p.x >= ob.bMin.x && p.x <= ob.bMax.x && p.z >= ob.bMin.z && p.z <= ob.bMax.z) {
                        if (ob.bMax.y > p.y + config.maxStepHeight) {
                            blocked = true;
                            break;
                        }
                    }
                }
                // Check neighbor height deltas for impassable cliffs
                if (!blocked) {
                    const f32 hC = height[idx];
                    const int dx4[4] = { 1, -1, 0, 0 };
                    const int dz4[4] = { 0, 0, 1, -1 };
                    for (int k = 0; k < 4; ++k) {
                        int nx = static_cast<int>(gx) + dx4[k];
                        int nz = static_cast<int>(gz) + dz4[k];
                        if (nx >= 0 && nz >= 0 && nx < static_cast<int>(gridW) && nz < static_cast<int>(gridH)) {
                            const f32 hN = height[static_cast<size_t>(nz) * gridW + static_cast<size_t>(nx)];
                            if (std::fabs(hN - hC) > config.maxStepHeight * 1.35f) {
                                blocked = true;
                                break;
                            }
                        }
                    }
                }
                walkable[idx] = blocked ? 0u : 1u;
                if (!blocked) walkableCount++;
            }
        }
    }

    bool FindNearestWalkable(int& gx, int& gz) const noexcept {
        gx = std::clamp(gx, 0, static_cast<int>(gridW) - 1);
        gz = std::clamp(gz, 0, static_cast<int>(gridH) - 1);
        if (IsCellWalkable(gx, gz)) return true;
        for (int r = 1; r <= 8; ++r) {
            for (int dz = -r; dz <= r; ++dz) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (IsCellWalkable(gx + dx, gz + dz)) {
                        gx += dx; gz += dz;
                        return true;
                    }
                }
            }
        }
        return false;
    }

    bool HasGridLOS(int x0, int z0, int x1, int z1) const noexcept {
        int dx = std::abs(x1 - x0), dz = std::abs(z1 - z0);
        int sx = (x0 < x1) ? 1 : -1, sz = (z0 < z1) ? 1 : -1;
        int err = dx - dz;
        while (true) {
            if (!IsCellWalkable(x0, z0)) return false;
            if (x0 == x1 && z0 == z1) break;
            int e2 = 2 * err;
            if (e2 > -dz) { err -= dz; x0 += sx; }
            if (e2 <  dx) { err += dx; z0 += sz; }
        }
        return true;
    }

    std::vector<Vec3> FindPath(const Vec3& start, const Vec3& goal) const {
        std::vector<Vec3> out;
        if (!IsBaked()) {
            out.push_back(goal);
            return out;
        }
        int sx = 0, sz = 0, gx = 0, gz = 0;
        WorldToCell(start, sx, sz);
        WorldToCell(goal,  gx, gz);
        if (!FindNearestWalkable(sx, sz) || !FindNearestWalkable(gx, gz)) {
            out.push_back(goal);
            return out;
        }
        if (sx == gx && sz == gz) {
            out.push_back(goal);
            return out;
        }

        const size_t total = static_cast<size_t>(gridW) * gridH;
        std::vector<f32> gScore(total, 1e30f);
        std::vector<int> cameFrom(total, -1);
        std::vector<u8>  closed(total, 0u);

        auto idxOf = [&](int x, int z) -> size_t { return static_cast<size_t>(z) * gridW + static_cast<size_t>(x); };
        auto heur  = [&](int x, int z) -> f32 {
            f32 dx = static_cast<f32>(std::abs(gx - x));
            f32 dz = static_cast<f32>(std::abs(gz - z));
            return std::max(dx, dz) + 0.41421356f * std::min(dx, dz);
        };

        struct OpenNode { f32 f; int idx; bool operator>(const OpenNode& o) const noexcept { return f > o.f; } };
        std::priority_queue<OpenNode, std::vector<OpenNode>, std::greater<OpenNode>> open;

        const size_t sIdx = idxOf(sx, sz);
        const size_t gIdx = idxOf(gx, gz);
        gScore[sIdx] = 0.0f;
        open.push({ heur(sx, sz), static_cast<int>(sIdx) });

        constexpr int kDx[8] = { 1, -1, 0, 0,  1,  1, -1, -1 };
        constexpr int kDz[8] = { 0,  0, 1, -1, 1, -1,  1, -1 };
        constexpr f32 kCost[8] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f };

        int expanded = 0;
        bool found = false;
        while (!open.empty() && expanded++ < 4096) {
            const int cur = open.top().idx;
            open.pop();
            if (closed[static_cast<size_t>(cur)]) continue;
            closed[static_cast<size_t>(cur)] = 1u;
            if (static_cast<size_t>(cur) == gIdx) { found = true; break; }

            const int cx = cur % static_cast<int>(gridW);
            const int cz = cur / static_cast<int>(gridW);
            for (int d = 0; d < 8; ++d) {
                const int nx = cx + kDx[d];
                const int nz = cz + kDz[d];
                if (!IsCellWalkable(nx, nz)) continue;
                // Prevent corner cutting on diagonals
                if (d >= 4 && (!IsCellWalkable(cx + kDx[d], cz) || !IsCellWalkable(cx, cz + kDz[d]))) continue;
                const size_t nIdx = idxOf(nx, nz);
                if (closed[nIdx]) continue;
                const f32 tentG = gScore[static_cast<size_t>(cur)] + kCost[d];
                if (tentG < gScore[nIdx]) {
                    gScore[nIdx]   = tentG;
                    cameFrom[nIdx] = cur;
                    open.push({ tentG + heur(nx, nz), static_cast<int>(nIdx) });
                }
            }
        }

        if (!found) {
            out.push_back(goal);
            return out;
        }

        std::vector<std::pair<int, int>> rawCells;
        for (int cur = static_cast<int>(gIdx); cur >= 0; cur = cameFrom[static_cast<size_t>(cur)]) {
            rawCells.push_back({ cur % static_cast<int>(gridW), cur / static_cast<int>(gridW) });
        }
        std::reverse(rawCells.begin(), rawCells.end());

        // String-pulling LOS smoothing for natural diagonal movement
        std::vector<std::pair<int, int>> smooth;
        smooth.push_back(rawCells.front());
        size_t anchor = 0;
        while (anchor + 1 < rawCells.size()) {
            size_t farthest = anchor + 1;
            for (size_t j = rawCells.size() - 1; j > anchor + 1; --j) {
                if (HasGridLOS(rawCells[anchor].first, rawCells[anchor].second, rawCells[j].first, rawCells[j].second)) {
                    farthest = j;
                    break;
                }
            }
            smooth.push_back(rawCells[farthest]);
            anchor = farthest;
        }

        for (size_t i = 1; i < smooth.size(); ++i) {
            out.push_back(CellToWorld(static_cast<u32>(smooth[i].first), static_cast<u32>(smooth[i].second)));
        }
        if (!out.empty()) out.back() = Vec3(goal.x, out.back().y, goal.z);
        return out;
    }

    static bool HasWorldLineOfSight(
        entt::registry* reg,
        const Vec3& from,
        const Vec3& to,
        entt::entity ignoreA = entt::null,
        entt::entity ignoreB = entt::null) noexcept
    {
        if (!reg) return true;
        const Vec3 dir = to - from;
        const f32 dist = dir.Length();
        if (dist < 1e-3f) return true;
        const Vec3 invDir(
            std::abs(dir.x) > 1e-6f ? (1.0f / dir.x) : 1e30f,
            std::abs(dir.y) > 1e-6f ? (1.0f / dir.y) : 1e30f,
            std::abs(dir.z) > 1e-6f ? (1.0f / dir.z) : 1e30f);

        for (auto [e, tr, rb] : reg->view<TransformComponent, RigidBodyComponent>().each()) {
            if (e == ignoreA || e == ignoreB || !rb.isStatic) continue;
            const Mat4 w = ComputeEntityWorldMatrix(*reg, e);
            const Vec3 c(w.m[12], w.m[13], w.m[14]);
            Vec3 half(std::abs(tr.scale.x) * 0.5f, std::abs(tr.scale.y) * 0.5f, std::abs(tr.scale.z) * 0.5f);
            if (const auto* col = reg->try_get<ColliderComponent>(e)) {
                half.x *= col->boxSize.x; half.y *= col->boxSize.y; half.z *= col->boxSize.z;
            }
            // Ignore thin floors below eye height
            if (c.y + half.y < std::min(from.y, to.y) - 0.1f) continue;

            const Vec3 bMin = c - half;
            const Vec3 bMax = c + half;
            f32 t1 = (bMin.x - from.x) * invDir.x, t2 = (bMax.x - from.x) * invDir.x;
            f32 t3 = (bMin.y - from.y) * invDir.y, t4 = (bMax.y - from.y) * invDir.y;
            f32 t5 = (bMin.z - from.z) * invDir.z, t6 = (bMax.z - from.z) * invDir.z;
            f32 tMin = std::max(std::max(std::min(t1, t2), std::min(t3, t4)), std::min(t5, t6));
            f32 tMax = std::min(std::min(std::max(t1, t2), std::max(t3, t4)), std::max(t5, t6));
            if (tMax >= 0.0f && tMin <= tMax && tMin >= 0.02f && tMin <= 0.98f) {
                return false;
            }
        }
        return true;
    }

    bool SaveToFile(const std::string& path) const {
        if (path.empty() || !IsBaked()) return false;
        nlohmann::json j;
        j["boundsMin"]     = { config.boundsMin.x, config.boundsMin.y, config.boundsMin.z };
        j["boundsMax"]     = { config.boundsMax.x, config.boundsMax.y, config.boundsMax.z };
        j["cellSize"]      = config.cellSize;
        j["agentRadius"]   = config.agentRadius;
        j["maxStepHeight"] = config.maxStepHeight;
        j["groundY"]       = config.groundY;
        j["gridW"]         = gridW;
        j["gridH"]         = gridH;
        j["walkable"]      = walkable;
        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << j.dump();
        return true;
    }

    bool LoadFromFile(const std::string& path) {
        std::ifstream in(path);
        if (!in.is_open()) return false;
        try {
            nlohmann::json j;
            in >> j;
            if (j.contains("boundsMin") && j["boundsMin"].size() == 3)
                config.boundsMin = Vec3(j["boundsMin"][0], j["boundsMin"][1], j["boundsMin"][2]);
            if (j.contains("boundsMax") && j["boundsMax"].size() == 3)
                config.boundsMax = Vec3(j["boundsMax"][0], j["boundsMax"][1], j["boundsMax"][2]);
            config.cellSize      = j.value("cellSize", 0.85f);
            config.agentRadius   = j.value("agentRadius", 0.45f);
            config.maxStepHeight = j.value("maxStepHeight", 0.65f);
            config.groundY       = j.value("groundY", 0.0f);
            gridW                = j.value("gridW", 0u);
            gridH                = j.value("gridH", 0u);
            walkable             = j.value("walkable", std::vector<u8>{});
            height.assign(static_cast<size_t>(gridW) * gridH, config.groundY);
            walkableCount = 0;
            for (u8 v : walkable) if (v) walkableCount++;
            return IsBaked();
        } catch (...) {
            return false;
        }
    }
};

class NavMeshManager {
public:
    static NavMeshManager& Get() noexcept {
        static NavMeshManager inst;
        return inst;
    }
    NavMeshGrid         grid;
    RecastDetourNavMesh recast;
};

} // namespace StrataEngine::Gameplay
