#pragma once

#include "Core/PluginSystem.hpp"
#include "Core/Types.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#if defined(STRATA_PLUGIN_RECAST) && STRATA_PLUGIN_RECAST
#include <recastnavigation/Recast.h>
#include <recastnavigation/DetourNavMesh.h>
#include <recastnavigation/DetourNavMeshBuilder.h>
#include <recastnavigation/DetourNavMeshQuery.h>
#include <recastnavigation/DetourCrowd.h>
#endif

namespace StrataEngine::Gameplay {

class RecastDetourNavMesh {
public:
    RecastDetourNavMesh() = default;
    ~RecastDetourNavMesh() { Clear(); }

    RecastDetourNavMesh(const RecastDetourNavMesh&) = delete;
    RecastDetourNavMesh& operator=(const RecastDetourNavMesh&) = delete;

    static constexpr bool IsCompiledIn() noexcept {
#if defined(STRATA_PLUGIN_RECAST) && STRATA_PLUGIN_RECAST
        return true;
#else
        return false;
#endif
    }

    static bool IsPluginActive() noexcept {
        return IsCompiledIn() && Core::PluginManager::Get().IsEnabled("recast_detour");
    }

    bool IsBaked() const noexcept {
#if defined(STRATA_PLUGIN_RECAST) && STRATA_PLUGIN_RECAST
        return navMesh_ != nullptr && navQuery_ != nullptr;
#else
        return false;
#endif
    }

    void Clear() noexcept {
#if defined(STRATA_PLUGIN_RECAST) && STRATA_PLUGIN_RECAST
        if (crowd_)    { dtFreeCrowd(crowd_);           crowd_    = nullptr; }
        if (navQuery_) { dtFreeNavMeshQuery(navQuery_); navQuery_ = nullptr; }
        if (navMesh_)  { dtFreeNavMesh(navMesh_);       navMesh_  = nullptr; }
#endif
        polyCount_ = 0;
    }

    u32 GetPolyCount() const noexcept { return polyCount_; }

    bool BakeFromTriangles(const std::vector<Vec3>& vertices,
                           const std::vector<int>& indices,
                           f32 cellSize = 0.3f,
                           f32 cellHeight = 0.2f,
                           f32 agentRadius = 0.45f,
                           f32 agentHeight = 1.8f,
                           f32 agentMaxClimb = 0.65f,
                           f32 agentMaxSlopeDeg = 45.0f) noexcept {
        Clear();
        if (!IsPluginActive() || vertices.empty() || indices.size() < 3) return false;

#if defined(STRATA_PLUGIN_RECAST) && STRATA_PLUGIN_RECAST
        std::vector<float> verts(vertices.size() * 3u);
        float bmin[3] = { vertices[0].x, vertices[0].y, vertices[0].z };
        float bmax[3] = { vertices[0].x, vertices[0].y, vertices[0].z };
        for (size_t i = 0; i < vertices.size(); ++i) {
            verts[i * 3u + 0u] = vertices[i].x;
            verts[i * 3u + 1u] = vertices[i].y;
            verts[i * 3u + 2u] = vertices[i].z;
            bmin[0] = std::min(bmin[0], vertices[i].x); bmax[0] = std::max(bmax[0], vertices[i].x);
            bmin[1] = std::min(bmin[1], vertices[i].y); bmax[1] = std::max(bmax[1], vertices[i].y);
            bmin[2] = std::min(bmin[2], vertices[i].z); bmax[2] = std::max(bmax[2], vertices[i].z);
        }

        rcConfig cfg{};
        cfg.cs                     = std::max(0.1f, cellSize);
        cfg.ch                     = std::max(0.05f, cellHeight);
        cfg.walkableSlopeAngle     = agentMaxSlopeDeg;
        cfg.walkableHeight         = static_cast<int>(std::ceil(agentHeight / cfg.ch));
        cfg.walkableClimb          = static_cast<int>(std::floor(agentMaxClimb / cfg.ch));
        cfg.walkableRadius         = static_cast<int>(std::ceil(agentRadius / cfg.cs));
        cfg.maxEdgeLen             = static_cast<int>(12.0f / cfg.cs);
        cfg.maxSimplificationError = 1.3f;
        cfg.minRegionArea          = 64;
        cfg.mergeRegionArea        = 400;
        cfg.maxVertsPerPoly        = 6;
        cfg.detailSampleDist       = cfg.cs * 6.0f;
        cfg.detailSampleMaxError   = cfg.ch * 1.0f;
        rcVcopy(cfg.bmin, bmin);
        rcVcopy(cfg.bmax, bmax);
        rcCalcGridSize(cfg.bmin, cfg.bmax, cfg.cs, &cfg.width, &cfg.height);

        rcContext ctx(false);
        rcHeightfield* solid = rcAllocHeightfield();
        if (!solid || !rcCreateHeightfield(&ctx, *solid, cfg.width, cfg.height, cfg.bmin, cfg.bmax, cfg.cs, cfg.ch)) {
            rcFreeHeightField(solid);
            return false;
        }

        const int ntris = static_cast<int>(indices.size() / 3u);
        std::vector<unsigned char> triAreas(static_cast<size_t>(ntris), 0u);
        rcMarkWalkableTriangles(&ctx, cfg.walkableSlopeAngle, verts.data(), static_cast<int>(vertices.size()), indices.data(), ntris, triAreas.data());
        rcRasterizeTriangles(&ctx, verts.data(), static_cast<int>(vertices.size()), indices.data(), triAreas.data(), ntris, *solid, cfg.walkableClimb);

        rcFilterLowHangingWalkableObstacles(&ctx, cfg.walkableClimb, *solid);
        rcFilterLedgeSpans(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid);
        rcFilterWalkableLowHeightSpans(&ctx, cfg.walkableHeight, *solid);

        rcCompactHeightfield* chf = rcAllocCompactHeightfield();
        if (!chf || !rcBuildCompactHeightfield(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid, *chf)) {
            rcFreeHeightField(solid);
            rcFreeCompactHeightfield(chf);
            return false;
        }
        rcFreeHeightField(solid);

        rcErodeWalkableArea(&ctx, cfg.walkableRadius, *chf);
        rcBuildDistanceField(&ctx, *chf);
        rcBuildRegions(&ctx, *chf, 0, cfg.minRegionArea, cfg.mergeRegionArea);

        rcContourSet* cset = rcAllocContourSet();
        if (!cset || !rcBuildContours(&ctx, *chf, cfg.maxSimplificationError, cfg.maxEdgeLen, *cset)) {
            rcFreeCompactHeightfield(chf);
            rcFreeContourSet(cset);
            return false;
        }

        rcPolyMesh* pmesh = rcAllocPolyMesh();
        if (!pmesh || !rcBuildPolyMesh(&ctx, *cset, cfg.maxVertsPerPoly, *pmesh)) {
            rcFreeCompactHeightfield(chf);
            rcFreeContourSet(cset);
            rcFreePolyMesh(pmesh);
            return false;
        }

        for (int i = 0; i < pmesh->npolys; ++i) {
            if (pmesh->areas[i] == RC_WALKABLE_AREA) pmesh->flags[i] = 1;
        }

        rcPolyMeshDetail* dmesh = rcAllocPolyMeshDetail();
        if (!dmesh || !rcBuildPolyMeshDetail(&ctx, *pmesh, *chf, cfg.detailSampleDist, cfg.detailSampleMaxError, *dmesh)) {
            rcFreeCompactHeightfield(chf);
            rcFreeContourSet(cset);
            rcFreePolyMesh(pmesh);
            rcFreePolyMeshDetail(dmesh);
            return false;
        }

        rcFreeCompactHeightfield(chf);
        rcFreeContourSet(cset);

        dtNavMeshCreateParams params{};
        params.verts            = pmesh->verts;
        params.vertCount        = pmesh->nverts;
        params.polys            = pmesh->polys;
        params.polyAreas        = pmesh->areas;
        params.polyFlags        = pmesh->flags;
        params.polyCount        = pmesh->npolys;
        params.nvp              = pmesh->nvp;
        params.detailMeshes     = dmesh->meshes;
        params.detailVerts      = dmesh->verts;
        params.detailVertsCount = dmesh->nverts;
        params.detailTris       = dmesh->tris;
        params.detailTriCount   = dmesh->ntris;
        params.walkableHeight   = agentHeight;
        params.walkableRadius   = agentRadius;
        params.walkableClimb    = agentMaxClimb;
        rcVcopy(params.bmin, pmesh->bmin);
        rcVcopy(params.bmax, pmesh->bmax);
        params.cs               = cfg.cs;
        params.ch               = cfg.ch;
        params.buildBvTree      = true;

        unsigned char* navData = nullptr;
        int navDataSize = 0;
        const bool built = dtCreateNavMeshData(&params, &navData, &navDataSize);
        polyCount_ = static_cast<u32>(pmesh->npolys);
        rcFreePolyMesh(pmesh);
        rcFreePolyMeshDetail(dmesh);

        if (!built || !navData) return false;

        navMesh_ = dtAllocNavMesh();
        if (!navMesh_ || dtStatusFailed(navMesh_->init(navData, navDataSize, DT_TILE_FREE_DATA))) {
            dtFree(navData);
            Clear();
            return false;
        }

        navQuery_ = dtAllocNavMeshQuery();
        if (!navQuery_ || dtStatusFailed(navQuery_->init(navMesh_, 2048))) {
            Clear();
            return false;
        }

        crowd_ = dtAllocCrowd();
        if (crowd_) {
            crowd_->init(64, agentRadius, navMesh_);
        }
        return true;
#else
        (void)cellSize; (void)cellHeight; (void)agentRadius;
        (void)agentHeight; (void)agentMaxClimb; (void)agentMaxSlopeDeg;
        return false;
#endif
    }

    bool FindPath(const Vec3& start, const Vec3& end, std::vector<Vec3>& outWaypoints) const noexcept {
        outWaypoints.clear();
        if (!IsPluginActive() || !IsBaked()) return false;

#if defined(STRATA_PLUGIN_RECAST) && STRATA_PLUGIN_RECAST
        dtQueryFilter filter;
        filter.setIncludeFlags(0xFFFF);
        filter.setExcludeFlags(0);

        const float extents[3] = { 2.0f, 4.0f, 2.0f };
        const float sp[3] = { start.x, start.y, start.z };
        const float ep[3] = { end.x, end.y, end.z };
        float nearestStart[3]{}, nearestEnd[3]{};
        dtPolyRef startRef = 0, endRef = 0;

        navQuery_->findNearestPoly(sp, extents, &filter, &startRef, nearestStart);
        navQuery_->findNearestPoly(ep, extents, &filter, &endRef, nearestEnd);
        if (!startRef || !endRef) return false;

        dtPolyRef polys[256]{};
        int npolys = 0;
        navQuery_->findPath(startRef, endRef, nearestStart, nearestEnd, &filter, polys, &npolys, 256);
        if (npolys <= 0) return false;

        float straightPath[256 * 3]{};
        int nstraight = 0;
        navQuery_->findStraightPath(nearestStart, nearestEnd, polys, npolys, straightPath, nullptr, nullptr, &nstraight, 256);
        if (nstraight <= 0) return false;

        outWaypoints.reserve(static_cast<size_t>(nstraight));
        for (int i = 0; i < nstraight; ++i) {
            outWaypoints.emplace_back(straightPath[i * 3 + 0], straightPath[i * 3 + 1], straightPath[i * 3 + 2]);
        }
        return true;
#else
        (void)start; (void)end;
        return false;
#endif
    }

private:
#if defined(STRATA_PLUGIN_RECAST) && STRATA_PLUGIN_RECAST
    dtNavMesh*      navMesh_  = nullptr;
    dtNavMeshQuery* navQuery_ = nullptr;
    dtCrowd*        crowd_    = nullptr;
#endif
    u32 polyCount_ = 0;
};

} // namespace StrataEngine::Gameplay
