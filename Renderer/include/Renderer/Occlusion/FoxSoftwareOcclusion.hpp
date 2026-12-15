#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "Occlusion/OcclusionSettings.hpp"
#include "Renderer/Occlusion/IOcclusionSystem.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

namespace StrataEngine::Renderer {

class FoxSoftwareOcclusion final : public IOcclusionSystem {
public:
    const char* GetName() const noexcept override { return "Fox Engine Software Occlusion (CPU)"; }
    OcclusionMode GetMode() const noexcept override { return OcclusionMode::FoxSoftwareCPU; }

    void BeginFrame(
        const entt::registry& registry,
        const Vec3& cameraPos,
        const Mat4& viewProj,
        const OcclusionSettings& settings) noexcept override
    {
        auto& stats = GetGlobalOcclusionStats();

        // En modo Freeze, mantenemos intacto el Z-Buffer y la matriz viewProj_ congelada
        if (settings.freezeOcclusion && hasValidBuffer_) {
            stats.activeOccluders = lastActiveOccluders_;
            return;
        }

        const auto t0 = std::chrono::high_resolution_clock::now();

        width_  = std::clamp(settings.foxSoftwareWidth,  64u, 512u);
        height_ = std::clamp(settings.foxSoftwareHeight, 36u, 288u);
        tileW_  = (width_  + 3u) / 4u;
        tileH_  = (height_ + 3u) / 4u;

        const size_t pixelCount = static_cast<size_t>(width_) * height_;
        const size_t tileCount  = static_cast<size_t>(tileW_) * tileH_;
        depthBuffer_.assign(pixelCount, 1.0f);
        tileMaxDepth_.assign(tileCount, 1.0f);
        viewProj_ = viewProj;

        struct OccluderCandidate {
            Vec3 minWS;
            Vec3 maxWS;
            f32  score;
        };

        std::vector<OccluderCandidate> candidates;
        candidates.reserve(64);

        for (auto [entity, tr] : registry.view<TransformComponent>().each()) {
            if (const auto* tag = registry.try_get<TagComponent>(entity); tag && !tag->visible) continue;
            if (registry.all_of<LightComponent>(entity) || registry.all_of<ClothComponent>(entity)) continue;
            if (const auto* tag = registry.try_get<TagComponent>(entity);
                tag && (tag->tag == "Terrain" || tag->name.find("Terrain") != std::string::npos)) {
                continue;
            }

            const Vec3 absScale(std::abs(tr.scale.x), std::abs(tr.scale.y), std::abs(tr.scale.z));
            const f32 maxDim = std::max({ absScale.x, absScale.y, absScale.z });
            if (maxDim < settings.foxMinOccluderSize) continue;

            // Solo considerar oclusores con voStrataBake sólido real
            const f32 minDim = std::min({ absScale.x, absScale.y, absScale.z });
            if (minDim < 0.08f) continue;

            const Mat4 world = ComputeEntityWorldMatrix(registry, entity);
            const Vec3 center(world.m[12], world.m[13], world.m[14]);
            // Reducir ligeramente (92%) para rasterización conservadora sin auto-oclusión
            const Vec3 half = absScale * 0.46f;

            const f32 distSq = std::max((center - cameraPos).LengthSq(), 0.25f);
            const f32 area   = absScale.x * absScale.y + absScale.y * absScale.z + absScale.z * absScale.x;
            candidates.push_back({ center - half, center + half, area / distSq });
        }

        const u32 maxOcc = std::clamp(settings.foxMaxOccluders, 1u, 128u);
        if (candidates.size() > maxOcc) {
            std::partial_sort(
                candidates.begin(),
                candidates.begin() + maxOcc,
                candidates.end(),
                [](const OccluderCandidate& a, const OccluderCandidate& b) { return a.score > b.score; }
            );
            candidates.resize(maxOcc);
        }

        for (const auto& occ : candidates) {
            RasterizeBoxOccluder(occ.minWS, occ.maxWS);
        }

        BuildTileMaxDepth();

        lastActiveOccluders_  = static_cast<u32>(candidates.size());
        stats.activeOccluders = lastActiveOccluders_;
        hasValidBuffer_       = true;

        const auto t1 = std::chrono::high_resolution_clock::now();
        stats.cpuTimeMs = std::chrono::duration<f32, std::milli>(t1 - t0).count();
    }

    bool IsVisibleAABB(const Vec3& boxMinWS, const Vec3& boxMaxWS) const noexcept override {
        if (!hasValidBuffer_ || width_ == 0 || height_ == 0) return true;

        const Vec3 corners[8] = {
            { boxMinWS.x, boxMinWS.y, boxMinWS.z },
            { boxMaxWS.x, boxMinWS.y, boxMinWS.z },
            { boxMinWS.x, boxMaxWS.y, boxMinWS.z },
            { boxMaxWS.x, boxMaxWS.y, boxMinWS.z },
            { boxMinWS.x, boxMinWS.y, boxMaxWS.z },
            { boxMaxWS.x, boxMinWS.y, boxMaxWS.z },
            { boxMinWS.x, boxMaxWS.y, boxMaxWS.z },
            { boxMaxWS.x, boxMaxWS.y, boxMaxWS.z }
        };

        f32 minX = 1e9f,  maxX = -1e9f;
        f32 minY = 1e9f,  maxY = -1e9f;
        f32 minZ = 1.0f;

        for (int i = 0; i < 8; ++i) {
            f32 sx = 0.0f, sy = 0.0f, sz = 0.0f, sw = 0.0f;
            ProjectPoint(corners[i], sx, sy, sz, sw);
            // Si alguna esquina está detrás o muy cerca del plano cercano, es visible conservadoramente
            if (sw <= 0.15f) return true;
            minX = std::min(minX, sx);
            maxX = std::max(maxX, sx);
            minY = std::min(minY, sy);
            maxY = std::max(maxY, sy);
            minZ = std::min(minZ, sz);
        }

        if (maxX < 0.0f || minX >= static_cast<f32>(width_) ||
            maxY < 0.0f || minY >= static_cast<f32>(height_)) {
            return true;
        }

        const i32 x0 = std::clamp(static_cast<i32>(std::floor(minX)), 0, static_cast<i32>(width_)  - 1);
        const i32 x1 = std::clamp(static_cast<i32>(std::ceil(maxX)),  0, static_cast<i32>(width_)  - 1);
        const i32 y0 = std::clamp(static_cast<i32>(std::floor(minY)), 0, static_cast<i32>(height_) - 1);
        const i32 y1 = std::clamp(static_cast<i32>(std::ceil(maxY)),  0, static_cast<i32>(height_) - 1);

        const i32 rectArea = (x1 - x0 + 1) * (y1 - y0 + 1);
        const i32 fullArea = static_cast<i32>(width_ * height_);
        // Early-out: objetos que cubren gran parte de la pantalla (pegados a la cámara)
        if (rectArea * 3 >= fullArea) return true;

        const f32 testZ = std::clamp(minZ - 0.0008f, 0.0f, 1.0f);

        // Prueba rápida contra pirámide de bloques 4x4 (max-depth conservador)
        const i32 tx0 = x0 >> 2;
        const i32 tx1 = x1 >> 2;
        const i32 ty0 = y0 >> 2;
        const i32 ty1 = y1 >> 2;

        const f32* tilePtr = tileMaxDepth_.data();
        const size_t tileStride = static_cast<size_t>(tileW_);

        bool potentiallyVisible = false;
        for (i32 ty = ty0; ty <= ty1 && !potentiallyVisible; ++ty) {
            const f32* row = tilePtr + static_cast<size_t>(ty) * tileStride;
            for (i32 tx = tx0; tx <= tx1; ++tx) {
                if (testZ < row[tx]) {
                    potentiallyVisible = true;
                    break;
                }
            }
        }
        if (!potentiallyVisible) return false;

        // Para cajas grandes en pantalla, confiar en el resultado conservador de bloques 4x4
        // evita escanear miles de píxeles en CPU cuando te acercas a un objeto
        if (rectArea > 256) return true;

        // Refinamiento exacto por píxel solo para objetos pequeños/medianos
        const f32* depthPtr = depthBuffer_.data();
        const size_t stride = static_cast<size_t>(width_);
        for (i32 y = y0; y <= y1; ++y) {
            const f32* row = depthPtr + static_cast<size_t>(y) * stride;
            for (i32 x = x0; x <= x1; ++x) {
                if (testZ < row[x]) {
                    return true;
                }
            }
        }
        return false;
    }

private:
    void ProjectPoint(const Vec3& p, f32& outX, f32& outY, f32& outZ, f32& outW) const noexcept {
        const f32 cx = viewProj_.m[0] * p.x + viewProj_.m[4] * p.y + viewProj_.m[8]  * p.z + viewProj_.m[12];
        const f32 cy = viewProj_.m[1] * p.x + viewProj_.m[5] * p.y + viewProj_.m[9]  * p.z + viewProj_.m[13];
        const f32 cz = viewProj_.m[2] * p.x + viewProj_.m[6] * p.y + viewProj_.m[10] * p.z + viewProj_.m[14];
        const f32 cw = viewProj_.m[3] * p.x + viewProj_.m[7] * p.y + viewProj_.m[11] * p.z + viewProj_.m[15];
        outW = cw;
        if (cw <= 1e-4f) return;

        const f32 invW = 1.0f / cw;
        const f32 ndcX = cx * invW;
        const f32 ndcY = cy * invW;
        outX = (ndcX * 0.5f + 0.5f) * static_cast<f32>(width_);
        outY = (0.5f - ndcY * 0.5f) * static_cast<f32>(height_);
        outZ = std::clamp(cz * invW, 0.0f, 1.0f);
    }

    void RasterizeBoxOccluder(const Vec3& bMin, const Vec3& bMax) noexcept {
        const Vec3 v[8] = {
            { bMin.x, bMin.y, bMax.z }, { bMax.x, bMin.y, bMax.z },
            { bMax.x, bMax.y, bMax.z }, { bMin.x, bMax.y, bMax.z },
            { bMin.x, bMin.y, bMin.z }, { bMax.x, bMin.y, bMin.z },
            { bMax.x, bMax.y, bMin.z }, { bMin.x, bMax.y, bMin.z }
        };

        f32 sx[8]{}, sy[8]{}, sz[8]{}, sw[8]{};
        for (int i = 0; i < 8; ++i) {
            ProjectPoint(v[i], sx[i], sy[i], sz[i], sw[i]);
        }

        static constexpr int kTris[12][3] = {
            {0, 1, 2}, {0, 2, 3}, // Front
            {5, 4, 7}, {5, 7, 6}, // Back
            {4, 0, 3}, {4, 3, 7}, // Left
            {1, 5, 6}, {1, 6, 2}, // Right
            {3, 2, 6}, {3, 6, 7}, // Top
            {4, 5, 1}, {4, 1, 0}  // Bottom
        };

        for (int t = 0; t < 12; ++t) {
            const int i0 = kTris[t][0];
            const int i1 = kTris[t][1];
            const int i2 = kTris[t][2];
            if (sw[i0] <= 0.15f || sw[i1] <= 0.15f || sw[i2] <= 0.15f) continue;
            RasterizeTriangle(sx[i0], sy[i0], sz[i0], sx[i1], sy[i1], sz[i1], sx[i2], sy[i2], sz[i2]);
        }
    }

    void RasterizeTriangle(
        f32 x0, f32 y0, f32 z0,
        f32 x1, f32 y1, f32 z1,
        f32 x2, f32 y2, f32 z2) noexcept
    {
        f32 area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
        if (std::abs(area) < 1e-3f) return;

        // Normalizar orientación para usar siempre pruebas >= 0
        if (area < 0.0f) {
            std::swap(x1, x2);
            std::swap(y1, y2);
            std::swap(z1, z2);
            area = -area;
        }

        const i32 minX = std::clamp(static_cast<i32>(std::floor(std::min({ x0, x1, x2 }))), 0, static_cast<i32>(width_)  - 1);
        const i32 maxX = std::clamp(static_cast<i32>(std::ceil (std::max({ x0, x1, x2 }))), 0, static_cast<i32>(width_)  - 1);
        const i32 minY = std::clamp(static_cast<i32>(std::floor(std::min({ y0, y1, y2 }))), 0, static_cast<i32>(height_) - 1);
        const i32 maxY = std::clamp(static_cast<i32>(std::ceil (std::max({ y0, y1, y2 }))), 0, static_cast<i32>(height_) - 1);

        const f32 invArea = 1.0f / area;

        // Coeficientes incrementales de las funciones de arista
        const f32 a0 = (y1 - y2) * invArea;
        const f32 b0 = (x2 - x1) * invArea;
        const f32 a1 = (y2 - y0) * invArea;
        const f32 b1 = (x0 - x2) * invArea;

        const f32 startX = static_cast<f32>(minX) + 0.5f;
        const f32 startY = static_cast<f32>(minY) + 0.5f;

        f32 w0Row = ((x1 - startX) * (y2 - startY) - (y1 - startY) * (x2 - startX)) * invArea;
        f32 w1Row = ((x2 - startX) * (y0 - startY) - (y2 - startY) * (x0 - startX)) * invArea;

        const f32 dzdx = a0 * (z0 - z2) + a1 * (z1 - z2);
        const f32 dzdy = b0 * (z0 - z2) + b1 * (z1 - z2);
        f32 zRow = w0Row * z0 + w1Row * z1 + (1.0f - w0Row - w1Row) * z2;

        f32* depthPtr = depthBuffer_.data();
        const size_t stride = static_cast<size_t>(width_);

        for (i32 y = minY; y <= maxY; ++y) {
            f32 w0 = w0Row;
            f32 w1 = w1Row;
            f32 z  = zRow;
            f32* row = depthPtr + static_cast<size_t>(y) * stride;

            for (i32 x = minX; x <= maxX; ++x) {
                if (w0 >= 0.0f && w1 >= 0.0f && (w0 + w1) <= 1.0f) {
                    if (z < row[x]) row[x] = z;
                }
                w0 += a0;
                w1 += a1;
                z  += dzdx;
            }

            w0Row += b0;
            w1Row += b1;
            zRow  += dzdy;
        }
    }

    void BuildTileMaxDepth() noexcept {
        const f32* depthPtr = depthBuffer_.data();
        f32* tilePtr        = tileMaxDepth_.data();
        const size_t stride = static_cast<size_t>(width_);
        const size_t tStride = static_cast<size_t>(tileW_);

        for (u32 ty = 0; ty < tileH_; ++ty) {
            const u32 yStart = ty * 4u;
            const u32 yEnd   = std::min(yStart + 4u, height_);
            f32* tileRow = tilePtr + static_cast<size_t>(ty) * tStride;
            for (u32 tx = 0; tx < tileW_; ++tx) {
                const u32 xStart = tx * 4u;
                const u32 xEnd   = std::min(xStart + 4u, width_);
                f32 maxZ = 0.0f;
                for (u32 y = yStart; y < yEnd; ++y) {
                    const f32* row = depthPtr + static_cast<size_t>(y) * stride;
                    for (u32 x = xStart; x < xEnd; ++x) {
                        if (row[x] > maxZ) maxZ = row[x];
                    }
                }
                tileRow[tx] = maxZ;
            }
        }
    }

    u32  width_  = 256;
    u32  height_ = 144;
    u32  tileW_  = 64;
    u32  tileH_  = 36;
    bool hasValidBuffer_ = false;
    u32  lastActiveOccluders_ = 0;
    Mat4 viewProj_ = Mat4::Identity();

    std::vector<f32> depthBuffer_;
    std::vector<f32> tileMaxDepth_;
};

} // namespace StrataEngine::Renderer
