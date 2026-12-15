#pragma once

#include "Core/Types.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace StrataEngine::Renderer {

static constexpr u32 kDecimaStaticTileSize = 64u;
static constexpr u32 kDecimaMaxHiZMips     = 8u;

// Instancia compacta de 16 bytes (estilo Decima Engine) para máxima coherencia L2
struct alignas(16) DecimaQueryInstance {
    f32 centerWS[3]; // Centro del AABB en espacio mundo
    f32 radius;      // Radio envolvente conservador (> 0)
};
static_assert(sizeof(DecimaQueryInstance) == 16, "DecimaQueryInstance debe medir exactamente 16 bytes.");

// Bloque espacial de hasta 64 instancias ordenadas por código 3D Morton
struct alignas(16) DecimaStaticTile {
    f32 aabbMin[3];
    u32 firstInstance;
    f32 aabbMax[3];
    u32 instanceCount;
};
static_assert(sizeof(DecimaStaticTile) == 32, "DecimaStaticTile debe medir exactamente 32 bytes.");

struct alignas(16) DecimaHiZCB {
    u32 srcWidth;
    u32 srcHeight;
    u32 dstWidth;
    u32 dstHeight;
    u32 reversedZ;   // 0 = Standard-Z (0 cerca, 1 lejos), 1 = Reversed-Z (1 cerca, 0 lejos)
    u32 _pad[3];
};

struct alignas(16) DecimaCullCB {
    f32 viewProj[16];
    u32 hiZWidth;
    u32 hiZHeight;
    u32 hiZMipCount;
    u32 instanceCount;
    u32 passIndex;   // 0 = Pass 1 (Hi-Z previo), 1 = Pass 2 (Rescate sobre Hi-Z actual)
    u32 reversedZ;
    u32 _pad[2];
};

// Expansión de 10 bits para curva Z-Order 3D (Morton Code de 30 bits)
inline u32 ExpandBits10(u32 v) noexcept {
    v = (v * 0x00010001u) & 0xFF0000FFu;
    v = (v * 0x00000101u) & 0x0F00F00Fu;
    v = (v * 0x00000011u) & 0xC30C30C3u;
    v = (v * 0x00000005u) & 0x49249249u;
    return v;
}

inline u32 EncodeMorton3D(f32 x, f32 y, f32 z) noexcept {
    const f32 cx = Clamp(x * 1024.0f, 0.0f, 1023.0f);
    const f32 cy = Clamp(y * 1024.0f, 0.0f, 1023.0f);
    const f32 cz = Clamp(z * 1024.0f, 0.0f, 1023.0f);
    return (ExpandBits10(static_cast<u32>(cx)) << 2u) |
           (ExpandBits10(static_cast<u32>(cy)) << 1u) |
            ExpandBits10(static_cast<u32>(cz));
}

// Ordena instancias por 3D Morton y construye StaticTiles de 64 instancias
inline void BuildDecimaStaticTiles(
    std::vector<DecimaQueryInstance>& instances,
    std::vector<DecimaStaticTile>& outTiles)
{
    outTiles.clear();
    if (instances.empty()) return;

    Vec3 worldMin(1e9f, 1e9f, 1e9f);
    Vec3 worldMax(-1e9f, -1e9f, -1e9f);
    for (const auto& inst : instances) {
        worldMin.x = std::min(worldMin.x, inst.centerWS[0]);
        worldMin.y = std::min(worldMin.y, inst.centerWS[1]);
        worldMin.z = std::min(worldMin.z, inst.centerWS[2]);
        worldMax.x = std::max(worldMax.x, inst.centerWS[0]);
        worldMax.y = std::max(worldMax.y, inst.centerWS[1]);
        worldMax.z = std::max(worldMax.z, inst.centerWS[2]);
    }

    const Vec3 extent(
        std::max(worldMax.x - worldMin.x, 1e-3f),
        std::max(worldMax.y - worldMin.y, 1e-3f),
        std::max(worldMax.z - worldMin.z, 1e-3f)
    );

    struct IndexedMorton {
        u32 morton;
        u32 index;
    };
    std::vector<IndexedMorton> order(instances.size());
    for (u32 i = 0; i < static_cast<u32>(instances.size()); ++i) {
        const auto& p = instances[i].centerWS;
        order[i] = {
            EncodeMorton3D((p[0] - worldMin.x) / extent.x,
                           (p[1] - worldMin.y) / extent.y,
                           (p[2] - worldMin.z) / extent.z),
            i
        };
    }

    std::sort(order.begin(), order.end(), [](const IndexedMorton& a, const IndexedMorton& b) {
        return a.morton < b.morton;
    });

    std::vector<DecimaQueryInstance> sorted(instances.size());
    for (size_t i = 0; i < order.size(); ++i) {
        sorted[i] = instances[order[i].index];
    }
    instances = std::move(sorted);

    const u32 total = static_cast<u32>(instances.size());
    for (u32 base = 0; base < total; base += kDecimaStaticTileSize) {
        const u32 count = std::min(kDecimaStaticTileSize, total - base);
        DecimaStaticTile tile{};
        tile.firstInstance = base;
        tile.instanceCount = count;
        tile.aabbMin[0] = tile.aabbMin[1] = tile.aabbMin[2] =  1e9f;
        tile.aabbMax[0] = tile.aabbMax[1] = tile.aabbMax[2] = -1e9f;

        for (u32 j = 0; j < count; ++j) {
            const auto& inst = instances[base + j];
            const f32 r = std::max(inst.radius, 0.05f);
            for (int c = 0; c < 3; ++c) {
                tile.aabbMin[c] = std::min(tile.aabbMin[c], inst.centerWS[c] - r);
                tile.aabbMax[c] = std::max(tile.aabbMax[c], inst.centerWS[c] + r);
            }
        }
        outTiles.push_back(tile);
    }
}

} // namespace StrataEngine::Renderer
