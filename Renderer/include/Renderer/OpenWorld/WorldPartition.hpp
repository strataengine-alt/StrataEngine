#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "Renderer/Baking/StrataBake.hpp"
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Renderer {

struct WorldCellCoord {
    i32 x = 0;
    i32 z = 0;

    bool operator==(const WorldCellCoord& o) const noexcept { return x == o.x && z == o.z; }
};

struct WorldCellCoordHash {
    size_t operator()(const WorldCellCoord& c) const noexcept {
        return (static_cast<size_t>(static_cast<u32>(c.x)) << 32) ^ static_cast<size_t>(static_cast<u32>(c.z));
    }
};

struct WorldCellInfo {
    WorldCellCoord coord{};
    u32  entityCount   = 0;
    bool loaded        = true;
    bool hasBakedBrick = false;
    bool hasCellFile   = false;
    std::string brickPath;
    std::string cellManifestPath;
    std::vector<entt::entity> entities;
};

struct WorldPartitionSettings {
    bool enabled              = false; // Off by default until enabled or Open-World vista spawned
    f32  cellSize             = 64.0f; // 64m / 128m / 256m spatial partition cells
    i32  streamRadiusCells    = 2;     // Loads (2R+1)^2 cells around camera
    i32  unloadHysteresis     = 1;     // Extra ring before unloading to avoid boundary popping
    bool streamBakeBricks     = true;  // Auto-loads per-cell .sbake brick into VRAM when entering a cell
    bool cullOutOfRangeCells  = true;  // Toggles entity visibility outside streaming radius
};

class WorldPartitionSystem {
public:
    static WorldPartitionSystem& Get() noexcept;

    WorldPartitionSettings& GetSettings() noexcept { return settings_; }
    const WorldCellCoord&   GetCameraCell() const noexcept { return cameraCell_; }
    const WorldCellCoord&   GetActiveBrickCell() const noexcept { return activeBrickCell_; }
    bool                    HasActiveBrick() const noexcept { return hasActiveBrick_; }
    u32                     GetLoadedCellCount() const noexcept { return loadedCellCount_; }
    u32                     GetStreamedEntitiesCount() const noexcept { return activeEntitiesCount_; }
    u32                     GetCulledEntitiesCount() const noexcept { return culledEntitiesCount_; }

    const std::unordered_map<WorldCellCoord, WorldCellInfo, WorldCellCoordHash>& GetCells() const noexcept {
        return cells_;
    }

    WorldCellCoord WorldToCell(const Vec3& pos) const noexcept;
    std::string    GetBrickPathForCell(WorldCellCoord cell) const;
    std::string    GetCellManifestPath(WorldCellCoord cell) const;

    // Updates spatial cell membership, visibility streaming, and automatic per-cell .sbake brick streaming
    void UpdateStreaming(entt::registry* registry, const Vec3& cameraPos);

    // Bakes a dedicated 3D Volumetric Probe Brick for the camera's current World Partition cell
    bool BakeCellBrick(entt::registry* registry, WorldCellCoord cell, const BakeMeshResolver& meshResolver = {});

    // Exports per-cell entity manifests (.scell.json) following the Piccolo World Partition pattern
    u32 ExportCellManifests(entt::registry* registry) const;

private:
    WorldPartitionSystem() = default;

    WorldPartitionSettings settings_{};
    WorldCellCoord         cameraCell_{ 0, 0 };
    WorldCellCoord         activeBrickCell_{ 0x7FFFFFFF, 0x7FFFFFFF };
    bool                   hasActiveBrick_ = false;
    u32                    loadedCellCount_ = 0;
    u32                    activeEntitiesCount_ = 0;
    u32                    culledEntitiesCount_ = 0;

    std::unordered_map<WorldCellCoord, WorldCellInfo, WorldCellCoordHash> cells_;
};

} // namespace StrataEngine::Renderer
