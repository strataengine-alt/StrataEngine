#include "Renderer/OpenWorld/WorldPartition.hpp"
#include "Core/PathResolver.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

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

void WorldPartitionSystem::UpdateStreaming(entt::registry* registry, const Vec3& cameraPos) {
    cameraCell_ = WorldToCell(cameraPos);
    cells_.clear();
    loadedCellCount_     = 0;
    activeEntitiesCount_ = 0;
    culledEntitiesCount_ = 0;

    if (!registry) return;

    const i32 radius = std::clamp(settings_.streamRadiusCells, 1, 8);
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

        const bool inRange = !settings_.enabled ||
            (std::abs(c.x - cameraCell_.x) <= radius && std::abs(c.z - cameraCell_.z) <= radius);

        auto& info = cells_[c];
        info.coord = c;
        info.entityCount++;
        info.loaded = inRange;
        if (info.brickPath.empty()) {
            info.brickPath = GetBrickPathForCell(c);
            info.hasBakedBrick = fs::exists(info.brickPath, ec);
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
