#include "Renderer/OpenWorld/WorldPartition.hpp"
#include "Core/PathResolver.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace StrataEngine::Renderer {

WorldPartitionSystem& WorldPartitionSystem::Get() noexcept {
    static WorldPartitionSystem instance;
    return instance;
}

WorldCellCoord WorldPartitionSystem::WorldToCell(const Vec3& pos) const noexcept {
    const f32 sz = std::max(8.0f, settings_.cellSize);
    return WorldCellCoord{
        static_cast<i32>(std::floor(pos.x / sz)),
        static_cast<i32>(std::floor(pos.z / sz))
    };
}

std::string WorldPartitionSystem::GetBrickPathForCell(WorldCellCoord cell) const {
    char name[96]{};
    std::snprintf(name, sizeof(name), "brick_%d_%d.sbake", cell.x, cell.z);
    return (Core::PathResolver::GetContentDir() / "Baked" / "Bricks" / name).generic_string();
}

std::string WorldPartitionSystem::GetCellManifestPath(WorldCellCoord cell) const {
    char name[96]{};
    std::snprintf(name, sizeof(name), "cell_%d_%d.scell.json", cell.x, cell.z);
    return (Core::PathResolver::GetContentDir() / "WorldPartition" / name).generic_string();
}

void WorldPartitionSystem::UpdateStreaming(entt::registry* registry, const Vec3& cameraPos) {
    cameraCell_ = WorldToCell(cameraPos);
    const auto prevCells = cells_;
    cells_.clear();
    loadedCellCount_     = 0;
    activeEntitiesCount_ = 0;
    culledEntitiesCount_ = 0;

    if (!registry) return;

    const i32 radius     = std::clamp(settings_.streamRadiusCells, 1, 8);
    const i32 hysteresis = std::clamp(settings_.unloadHysteresis, 0, 4);
    namespace fs = std::filesystem;
    std::error_code ec;

    for (auto [entity, tr] : registry->view<TransformComponent>().each()) {
        // Never cull lights, cameras, or groups
        if (registry->all_of<LightComponent>(entity) || registry->all_of<CameraComponent>(entity)) continue;
        auto* tag = registry->try_get<TagComponent>(entity);
        if (tag && (tag->tag == "Group" || tag->tag == "Terrain")) continue;

        const Mat4 world = ComputeEntityWorldMatrix(*registry, entity);
        const Vec3 wPos(world.m[12], world.m[13], world.m[14]);
        const WorldCellCoord c = WorldToCell(wPos);

        const i32 distChebyshev = std::max(std::abs(c.x - cameraCell_.x), std::abs(c.z - cameraCell_.z));
        bool wasLoaded = false;
        if (auto prevIt = prevCells.find(c); prevIt != prevCells.end()) {
            wasLoaded = prevIt->second.loaded;
        }
        const i32 effectiveRadius = wasLoaded ? (radius + hysteresis) : radius;
        const bool inRange = !settings_.enabled || (distChebyshev <= effectiveRadius);

        auto& info = cells_[c];
        info.coord = c;
        info.entityCount++;
        info.loaded = inRange;
        info.entities.push_back(entity);
        if (info.brickPath.empty()) {
            info.brickPath = GetBrickPathForCell(c);
            info.hasBakedBrick = fs::exists(info.brickPath, ec);
        }
        if (info.cellManifestPath.empty()) {
            info.cellManifestPath = GetCellManifestPath(c);
            info.hasCellFile = fs::exists(info.cellManifestPath, ec);
        }

        if (settings_.enabled && settings_.cullOutOfRangeCells) {
            if (auto* mc = registry->try_get<MeshComponent>(entity)) {
                mc->visible = inRange;
            }
        }
        if (inRange) activeEntitiesCount_++;
        else culledEntitiesCount_++;
    }

    for (const auto& [coord, info] : cells_) {
        if (info.loaded) loadedCellCount_++;
    }

    // Automatic per-cell .sbake brick streaming as the camera crosses cell boundaries
    if (settings_.enabled && settings_.streamBakeBricks) {
        if (!hasActiveBrick_ || !(activeBrickCell_ == cameraCell_)) {
            const std::string brickPath = GetBrickPathForCell(cameraCell_);
            if (fs::exists(brickPath, ec)) {
                if (StrataBakeSystem::Get().LoadFromFile(brickPath)) {
                    activeBrickCell_ = cameraCell_;
                    hasActiveBrick_  = true;
                }
            }
        }
    }
}

u32 WorldPartitionSystem::ExportCellManifests(entt::registry* registry) const {
    if (!registry) return 0;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(Core::PathResolver::GetContentDir() / "WorldPartition", ec);

    u32 exported = 0;
    for (const auto& [coord, info] : cells_) {
        nlohmann::json j;
        j["format"] = "strata_world_cell_v1";
        j["cellX"] = coord.x;
        j["cellZ"] = coord.z;
        j["cellSize"] = settings_.cellSize;
        j["brickPath"] = info.brickPath;
        j["entities"] = nlohmann::json::array();

        for (entt::entity e : info.entities) {
            if (!registry->valid(e)) continue;
            nlohmann::json ej;
            if (auto* tag = registry->try_get<TagComponent>(e)) {
                ej["name"] = tag->name;
                ej["tag"]  = tag->tag;
            }
            if (auto* tr = registry->try_get<TransformComponent>(e)) {
                ej["position"] = { tr->position.x, tr->position.y, tr->position.z };
                ej["rotation"] = { tr->rotation.x, tr->rotation.y, tr->rotation.z };
                ej["scale"]    = { tr->scale.x, tr->scale.y, tr->scale.z };
            }
            if (auto* mc = registry->try_get<MeshComponent>(e)) {
                ej["sourcePath"] = mc->sourcePath;
                ej["meshIndex"]  = mc->meshIndex;
            }
            j["entities"].push_back(std::move(ej));
        }

        std::ofstream f(GetCellManifestPath(coord));
        if (f.is_open()) {
            f << j.dump(2);
            exported++;
        }
    }
    return exported;
}

bool WorldPartitionSystem::BakeCellBrick(entt::registry* registry, WorldCellCoord cell, const BakeMeshResolver& meshResolver) {
    if (!registry) return false;
    auto& bake = StrataBakeSystem::Get();
    auto& cfg  = bake.GetConfig();

    const f32 sz = std::max(8.0f, settings_.cellSize);
    const f32 minX = static_cast<f32>(cell.x) * sz;
    const f32 minZ = static_cast<f32>(cell.z) * sz;
    const f32 pad  = 4.0f;

    const bool savedAutoFit = cfg.autoFitBounds;
    const Vec3 savedMin = cfg.customBoundsMin;
    const Vec3 savedMax = cfg.customBoundsMax;

    cfg.autoFitBounds   = false;
    cfg.customBoundsMin = Vec3(minX - pad, -2.0f, minZ - pad);
    cfg.customBoundsMax = Vec3(minX + sz + pad, 24.0f, minZ + sz + pad);

    const bool ok = bake.BakeScene(registry, meshResolver);
    if (ok) {
        const std::string outPath = GetBrickPathForCell(cell);
        bake.SaveToFile(outPath);
        activeBrickCell_ = cell;
        hasActiveBrick_  = true;
    }

    cfg.autoFitBounds   = savedAutoFit;
    cfg.customBoundsMin = savedMin;
    cfg.customBoundsMax = savedMax;
    return ok;
}

} // namespace StrataEngine::Renderer
