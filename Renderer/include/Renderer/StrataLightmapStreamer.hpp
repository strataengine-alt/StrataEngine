#pragma once

#include "Core/Types.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace StrataEngine::StrataGI {

// Cabecera binaria .stratalm v2 (Fox-Strata v7)
struct StrataLightmapFileHeaderV2 {
    u32 magic           = 0x4D4C5453u; // 'STLM'
    u32 version         = 2;
    u32 baseWidth       = 2048;
    u32 baseHeight      = 2048;
    u32 mipCount        = 10;          // 2048 -> 4
    u32 residentTailMip = 4;           // Mip 4 (128x128) hasta Mip 9 (4x4) siempre residentes
    u32 basisLayers     = 4;           // Sol, Cielo, Interior, Emisivos
    u32 reserved        = 0;
};

struct StrataMipEntry {
    u64 fileOffset      = 0;
    u32 basisArrayBytes = 0; // 4 capas x BC6H_UF16
    u32 dirLobeBytes    = 0; // 1 capa  x BC7_UNORM
    u32 bentNormalBytes = 0; // 1 capa  x BC5_UNORM

    constexpr u32 TotalBytes() const noexcept {
        return basisArrayBytes + dirLobeBytes + bentNormalBytes;
    }
};

struct ZoneBoundingSphere {
    Vec3 center = Vec3::Zero();
    f32  radius = 16.0f;
};

struct StreamedLightmapZoneInfo {
    std::filesystem::path filePath;
    StrataLightmapFileHeaderV2 header{};
    std::vector<StrataMipEntry> mipTable;
    ZoneBoundingSphere bounds{};
    u32 currentResidentMip = 4;
    u32 targetMip          = 4;
    u64 lastUsedFrame      = 0;
    u64 residentVramBytes  = 0;
};

class StrataLightmapStreamer {
public:
    static constexpr u64 kDefaultVramBudgetBytes = 64ull * 1024ull * 1024ull; // 64 MB

    explicit StrataLightmapStreamer(u64 vramBudgetBytes = kDefaultVramBudgetBytes) noexcept
        : vramBudget_(vramBudgetBytes) {}

    bool RegisterZoneMetadata(const std::filesystem::path& path, const ZoneBoundingSphere& bounds) {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) return false;

        StreamedLightmapZoneInfo zone{};
        zone.filePath = path;
        zone.bounds   = bounds;
        file.read(reinterpret_cast<char*>(&zone.header), sizeof(zone.header));
        if (zone.header.magic != 0x4D4C5453u || zone.header.version != 2) return false;

        zone.mipTable.resize(zone.header.mipCount);
        file.read(reinterpret_cast<char*>(zone.mipTable.data()),
                  static_cast<std::streamsize>(zone.mipTable.size() * sizeof(StrataMipEntry)));

        zone.currentResidentMip = zone.header.residentTailMip;
        zone.targetMip          = zone.header.residentTailMip;
        zones_.push_back(std::move(zone));
        return true;
    }

    void UpdateTargetMips(const Vec3& cameraPos, u64 frameIndex) noexcept {
        for (auto& z : zones_) {
            Vec3 diff = cameraPos - z.bounds.center;
            f32 distToEdge = std::max(0.0f, diff.Length() - z.bounds.radius);

            u32 desired = z.header.residentTailMip;
            if      (distToEdge < 8.0f)  desired = 0;
            else if (distToEdge < 18.0f) desired = 1;
            else if (distToEdge < 36.0f) desired = 2;
            else if (distToEdge < 70.0f) desired = 3;

            z.targetMip = std::min(desired, z.header.residentTailMip);
            if (distToEdge < 100.0f) z.lastUsedFrame = frameIndex;
        }
    }

    u64 GetUsedVramBytes() const noexcept { return usedVramBytes_; }
    u64 GetVramBudgetBytes() const noexcept { return vramBudget_; }
    size_t GetZoneCount() const noexcept { return zones_.size(); }

private:
    u64 vramBudget_    = kDefaultVramBudgetBytes;
    u64 usedVramBytes_ = 0;
    std::vector<StreamedLightmapZoneInfo> zones_;
};

} // namespace StrataEngine::StrataGI
