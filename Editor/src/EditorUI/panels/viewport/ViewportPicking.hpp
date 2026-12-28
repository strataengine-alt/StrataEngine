#pragma once

#include "Assets/StaticMeshCache.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/viewport/ViewportTypes.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace StrataEngine::ViewportDetail {

inline bool InvertMat4(const Mat4& src, Mat4& outInv) noexcept {
    const f32* m = src.m;
    f32 inv[16]{};

    inv[0] = m[5]  * m[10] * m[15] - m[5]  * m[11] * m[14] - m[9]  * m[6]  * m[15]
           + m[9]  * m[7]  * m[14] + m[13] * m[6]  * m[11] - m[13] * m[7]  * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4]  * m[11] * m[14] + m[8]  * m[6]  * m[15]
           - m[8]  * m[7]  * m[14] - m[12] * m[6]  * m[11] + m[12] * m[7]  * m[10];
    inv[8] = m[4]  * m[9]  * m[15] - m[4]  * m[11] * m[13] - m[8]  * m[5]  * m[15]
           + m[8]  * m[7]  * m[13] + m[12] * m[5]  * m[11] - m[12] * m[7]  * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4]  * m[10] * m[13] + m[8]  * m[5]  * m[14]
            - m[8]  * m[6] * m[13] - m[12] * m[5]  * m[10] + m[12] * m[6]  * m[9];

    inv[1] = -m[1] * m[10] * m[15] + m[1]  * m[11] * m[14] + m[9]  * m[2]  * m[15]
           - m[9]  * m[3]  * m[14] - m[13] * m[2]  * m[11] + m[13] * m[3]  * m[10];
    inv[5] = m[0]  * m[10] * m[15] - m[0]  * m[11] * m[14] - m[8]  * m[2]  * m[15]
           + m[8]  * m[3]  * m[14] + m[12] * m[2]  * m[11] - m[12] * m[3]  * m[10];
    inv[9] = -m[0] * m[9]  * m[15] + m[0]  * m[11] * m[13] + m[8]  * m[1]  * m[15]
           - m[8]  * m[3]  * m[13] - m[12] * m[1]  * m[11] + m[12] * m[3]  * m[9];
    inv[13] = m[0] * m[9]  * m[14] - m[0]  * m[10] * m[13] - m[8]  * m[1]  * m[14]
            + m[8] * m[2]  * m[13] + m[12] * m[1]  * m[10] - m[12] * m[2]  * m[9];

    inv[2] = m[1]  * m[6]  * m[15] - m[1]  * m[7]  * m[14] - m[5]  * m[2]  * m[15]
           + m[5]  * m[3]  * m[14] + m[13] * m[2]  * m[7]  - m[13] * m[3]  * m[6];
    inv[6] = -m[0] * m[6]  * m[15] + m[0]  * m[7]  * m[14] + m[4]  * m[2]  * m[15]
           - m[4]  * m[3]  * m[14] - m[12] * m[2]  * m[7]  + m[12] * m[3]  * m[6];
    inv[10] = m[0] * m[5]  * m[15] - m[0]  * m[7]  * m[13] - m[4]  * m[1]  * m[15]
            + m[4] * m[3]  * m[13] + m[12] * m[1]  * m[7]  - m[12] * m[3]  * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0]  * m[6]  * m[13] + m[4]  * m[1]  * m[14]
            - m[4]  * m[2] * m[13] - m[12] * m[1]  * m[6]  + m[12] * m[2]  * m[5];

    inv[3] = -m[1] * m[6]  * m[11] + m[1]  * m[7]  * m[10] + m[5]  * m[2]  * m[11]
           - m[5]  * m[3]  * m[10] - m[9]  * m[2]  * m[7]  + m[9]  * m[3]  * m[6];
    inv[7] = m[0]  * m[6]  * m[11] - m[0]  * m[7]  * m[10] - m[4]  * m[2]  * m[11]
           + m[4]  * m[3]  * m[10] + m[8]  * m[2]  * m[7]  - m[8]  * m[3]  * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0]  * m[7]  * m[9]  + m[4]  * m[1]  * m[11]
            - m[4]  * m[3] * m[9]  - m[8]  * m[1]  * m[7]  + m[8]  * m[3]  * m[5];
    inv[15] = m[0]  * m[5] * m[10] - m[0]  * m[6]  * m[9]  - m[4]  * m[1]  * m[10]
            + m[4]  * m[2] * m[9]  + m[8]  * m[1]  * m[6]  - m[8]  * m[2]  * m[5];

    const f32 det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (std::abs(det) < 1e-8f) return false;

    const f32 invDet = 1.0f / det;
    for (int i = 0; i < 16; ++i) outInv.m[i] = inv[i] * invDet;
    return true;
}

inline Vec3 TransformPoint(const Mat4& m, const Vec3& p) noexcept {
    const f32 x = m.m[0] * p.x + m.m[4] * p.y + m.m[8]  * p.z + m.m[12];
    const f32 y = m.m[1] * p.x + m.m[5] * p.y + m.m[9]  * p.z + m.m[13];
    const f32 z = m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14];
    const f32 w = m.m[3] * p.x + m.m[7] * p.y + m.m[11] * p.z + m.m[15];
    if (std::abs(w) > 1e-6f) {
        const f32 invW = 1.0f / w;
        return Vec3(x * invW, y * invW, z * invW);
    }
    return Vec3(x, y, z);
}

inline Vec3 TransformVector(const Mat4& m, const Vec3& v) noexcept {
    return Vec3(
        m.m[0] * v.x + m.m[4] * v.y + m.m[8]  * v.z,
        m.m[1] * v.x + m.m[5] * v.y + m.m[9]  * v.z,
        m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z
    );
}

inline bool IsPureGroupContainer(const entt::registry* reg, entt::entity e) noexcept {
    if (!reg || !reg->valid(e)) return false;
    const auto* tag = reg->try_get<TagComponent>(e);
    const bool taggedGroup = (tag && tag->tag == "Group");
    const bool hasRenderable =
        reg->all_of<MeshComponent>(e) ||
        reg->all_of<LightComponent>(e) ||
        reg->all_of<CameraComponent>(e) ||
        reg->all_of<AudioSourceComponent>(e) ||
        reg->all_of<ParticleEmitterComponent>(e) ||
        reg->all_of<ClothComponent>(e);
    return taggedGroup && !hasRenderable;
}

inline bool IsHiddenOrLockedRecursive(const entt::registry* reg, entt::entity e) noexcept {
    entt::entity cur = e;
    int guard = 0;
    while (guard++ < 32 && reg->valid(cur)) {
        if (const auto* tag = reg->try_get<TagComponent>(cur)) {
            if (!tag->visible || tag->locked) return true;
        }
        if (!reg->all_of<ParentComponent>(cur)) break;
        cur = reg->get<ParentComponent>(cur).parent;
    }
    return false;
}

struct SelectionFilter {
    bool meshes       = true;
    bool sprites2D    = true;
    bool lights       = true;
    bool cameras      = true;
    bool terrain      = true;
    bool triggers     = true;
    bool charactersAI = true;
};

inline bool PassesSelectionFilter(const entt::registry* reg, entt::entity e, const SelectionFilter& f) noexcept {
    if (!reg || !reg->valid(e)) return false;
    const auto* tag = reg->try_get<TagComponent>(e);
    if (reg->all_of<LightComponent>(e))  return f.lights;
    if (reg->all_of<CameraComponent>(e)) return f.cameras;
    if (reg->all_of<TriggerVolumeComponent>(e) || (tag && tag->tag == "Trigger")) return f.triggers;
    if (tag && tag->tag == "Terrain") return f.terrain;
    if (reg->all_of<CharacterControllerComponent>(e) || reg->all_of<AIAgentComponent>(e)) return f.charactersAI;
    if (reg->all_of<Sprite2DComponent>(e) && !reg->all_of<MeshComponent>(e)) return f.sprites2D;
    return f.meshes;
}

inline bool RayTriangleMT(const Vec3& orig, const Vec3& dir, const Vec3& v0, const Vec3& v1, const Vec3& v2, f32& outT) noexcept {
    const Vec3 e1 = v1 - v0;
    const Vec3 e2 = v2 - v0;
    const Vec3 p  = dir.Cross(e2);
    const f32 det = e1.Dot(p);
    if (std::abs(det) < 1e-7f) return false;
    const f32 invDet = 1.0f / det;
    const Vec3 tvec  = orig - v0;
    const f32 u      = tvec.Dot(p) * invDet;
    if (u < 0.0f || u > 1.0f) return false;
    const Vec3 q = tvec.Cross(e1);
    const f32 v  = dir.Dot(q) * invDet;
    if (v < 0.0f || u + v > 1.0f) return false;
    const f32 t = e2.Dot(q) * invDet;
    if (t > 1e-4f) { outT = t; return true; }
    return false;
}

inline void PickEntityInViewport(
    entt::registry* reg,
    const Vec3& cameraPos,
    const Mat4& viewProj,
    f32 imageMinX,
    f32 imageMinY,
    f32 imageWidth,
    f32 imageHeight,
    f32 mouseX,
    f32 mouseY,
    const SelectionFilter& filter = SelectionFilter{}) noexcept
{
    if (!reg || imageWidth <= 1.0f || imageHeight <= 1.0f) return;

    const f32 u = (mouseX - imageMinX) / imageWidth;
    const f32 v = (mouseY - imageMinY) / imageHeight;
    if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) return;

    const f32 ndcX = 2.0f * u - 1.0f;
    const f32 ndcY = 1.0f - 2.0f * v;

    Mat4 invViewProj{};
    if (!InvertMat4(viewProj, invViewProj)) return;

    // Auto-detect Standard-Z vs Reversed-Z so ray ALWAYS shoots forward from cameraPos!
    const Vec3 pt0 = TransformPoint(invViewProj, Vec3(ndcX, ndcY, 0.0f));
    const Vec3 pt1 = TransformPoint(invViewProj, Vec3(ndcX, ndcY, 1.0f));
    const bool z0IsNear = ((pt0 - cameraPos).Length() < (pt1 - cameraPos).Length());
    const Vec3 nearPt = z0IsNear ? pt0 : pt1;
    const Vec3 farPt  = z0IsNear ? pt1 : pt0;
    const Vec3 rayOrigin = cameraPos;
    const Vec3 rayDir    = (farPt - nearPt).Normalized();

    entt::entity closestObject  = entt::null;
    f32 bestObjectT             = std::numeric_limits<f32>::max();
    entt::entity closestTerrain = entt::null;
    f32 bestTerrainT            = std::numeric_limits<f32>::max();

    for (auto [entity, tr] : reg->view<TransformComponent>().each()) {
        if (IsHiddenOrLockedRecursive(reg, entity)) continue;
        if (IsPureGroupContainer(reg, entity)) continue;
        if (!PassesSelectionFilter(reg, entity, filter)) continue;

        if (const auto* mc = reg->try_get<MeshComponent>(entity); mc && !mc->visible) continue;

        // Exact billboard quad intersection for Sprite2D entities
        if (const auto* sp = reg->try_get<Sprite2DComponent>(entity); sp && !reg->all_of<MeshComponent>(entity)) {
            if (!sp->visible) continue;
            const Mat4 ew = ComputeEntityWorldMatrix(*reg, entity);
            const Vec3 ePos(ew.m[12], ew.m[13], ew.m[14]);
            const f32 w = std::max(0.05f, sp->size.x * std::abs(tr.scale.x));
            const f32 h = std::max(0.05f, sp->size.y * std::abs(tr.scale.y));
            const f32 yaw = std::atan2(cameraPos.x - ePos.x, cameraPos.z - ePos.z);
            const Mat4 spWorld = Mat4::Translation(ePos) * Mat4::RotationY(yaw) *
                                 Mat4::Translation(Vec3((0.5f - sp->pivot.x) * w, -sp->pivot.y * h + sp->groundOffsetY, 0.0f)) *
                                 Mat4::Scale(Vec3(w, h, 0.1f));
            Mat4 invSp{};
            if (InvertMat4(spWorld, invSp)) {
                const Vec3 lo = TransformPoint(invSp, rayOrigin);
                const Vec3 ld = TransformVector(invSp, rayDir);
                f32 hitT = 0.0f;
                if (RayIntersectAABB(lo, ld, Vec3(-0.5f, 0.0f, -0.5f), Vec3(0.5f, 1.0f, 0.5f), hitT)) {
                    const Vec3 hitW = TransformPoint(spWorld, lo + ld * hitT);
                    const f32 worldT = (hitW - rayOrigin).Length();
                    if (worldT < bestObjectT) { bestObjectT = worldT; closestObject = entity; }
                }
            }
            continue;
        }

        const Mat4 world = reg->all_of<ClothComponent>(entity) ? Mat4::Identity() : ComputeEntityWorldMatrix(*reg, entity);
        Mat4 invWorld{};
        if (!InvertMat4(world, invWorld)) continue;

        const Vec3 localOrigin = TransformPoint(invWorld, rayOrigin);
        const Vec3 localDir    = TransformVector(invWorld, rayDir);

        Vec3 localMin(-0.5f, -0.5f, -0.5f);
        Vec3 localMax( 0.5f,  0.5f,  0.5f);

        const auto* mc = reg->try_get<MeshComponent>(entity);
        const std::vector<Assets::Vertex>* cachedVerts = nullptr;
        const std::vector<u32>* cachedIndices = nullptr;
        if (mc && mc->cpuVertices.empty() && !mc->sourcePath.empty()) {
            Assets::StaticMeshCache::Get().GetCachedMeshTriangles(mc->sourcePath, mc->meshIndex, cachedVerts, cachedIndices);
        }

        if (mc && !mc->cpuVertices.empty()) {
            localMin = Vec3(std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max());
            localMax = Vec3(std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest());
            for (const auto& pt : mc->cpuVertices) {
                localMin.x = std::min(localMin.x, pt.x);
                localMin.y = std::min(localMin.y, pt.y);
                localMin.z = std::min(localMin.z, pt.z);
                localMax.x = std::max(localMax.x, pt.x);
                localMax.y = std::max(localMax.y, pt.y);
                localMax.z = std::max(localMax.z, pt.z);
            }
        } else if (mc && mc->hasBounds) {
            localMin = mc->boundsMin;
            localMax = mc->boundsMax;
        } else if (cachedVerts && !cachedVerts->empty()) {
            localMin = Vec3(std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max());
            localMax = Vec3(std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest());
            for (const auto& cv : *cachedVerts) {
                localMin.x = std::min(localMin.x, cv.position.x);
                localMin.y = std::min(localMin.y, cv.position.y);
                localMin.z = std::min(localMin.z, cv.position.z);
                localMax.x = std::max(localMax.x, cv.position.x);
                localMax.y = std::max(localMax.y, cv.position.y);
                localMax.z = std::max(localMax.z, cv.position.z);
            }
        }

        f32 t = 0.0f;
        if (RayIntersectAABB(localOrigin, localDir, localMin, localMax, t)) {
            bool hitExact = true;
            if (mc && !mc->cpuVertices.empty() && mc->cpuIndices.size() >= 3u) {
                hitExact = false;
                f32 bestTriT = std::numeric_limits<f32>::max();
                const size_t triCount = mc->cpuIndices.size() / 3u;
                for (size_t ti = 0; ti < triCount; ++ti) {
                    const u32 i0 = mc->cpuIndices[ti * 3u + 0u];
                    const u32 i1 = mc->cpuIndices[ti * 3u + 1u];
                    const u32 i2 = mc->cpuIndices[ti * 3u + 2u];
                    if (i0 >= mc->cpuVertices.size() || i1 >= mc->cpuVertices.size() || i2 >= mc->cpuVertices.size()) continue;
                    f32 triT = 0.0f;
                    if (RayTriangleMT(localOrigin, localDir, mc->cpuVertices[i0], mc->cpuVertices[i1], mc->cpuVertices[i2], triT) && triT < bestTriT) {
                        bestTriT = triT;
                        hitExact = true;
                    }
                }
                if (hitExact) t = bestTriT;
            } else if (cachedVerts && cachedIndices && cachedIndices->size() >= 3u) {
                hitExact = false;
                f32 bestTriT = std::numeric_limits<f32>::max();
                const size_t triCount = cachedIndices->size() / 3u;
                for (size_t ti = 0; ti < triCount; ++ti) {
                    const u32 i0 = (*cachedIndices)[ti * 3u + 0u];
                    const u32 i1 = (*cachedIndices)[ti * 3u + 1u];
                    const u32 i2 = (*cachedIndices)[ti * 3u + 2u];
                    if (i0 >= cachedVerts->size() || i1 >= cachedVerts->size() || i2 >= cachedVerts->size()) continue;
                    f32 triT = 0.0f;
                    if (RayTriangleMT(localOrigin, localDir, (*cachedVerts)[i0].position, (*cachedVerts)[i1].position, (*cachedVerts)[i2].position, triT) && triT < bestTriT) {
                        bestTriT = triT;
                        hitExact = true;
                    }
                }
                if (hitExact) t = bestTriT;
            }
            if (!hitExact) continue;

            const Vec3 hitW = TransformPoint(world, localOrigin + localDir * t);
            const f32 worldT = (hitW - rayOrigin).Length();
            if (IsTerrainEntity(*reg, entity)) {
                if (worldT < bestTerrainT) {
                    bestTerrainT = worldT;
                    closestTerrain = entity;
                }
            } else {
                if (worldT < bestObjectT) {
                    bestObjectT = worldT;
                    closestObject = entity;
                }
            }
        }
    }

    entt::entity chosen = (closestObject != entt::null) ? closestObject : closestTerrain;

    // Group-aware selection: select the enclosing Group by default unless that Group is in Edit Group mode
    const entt::entity editingGroup = EditorContext::GetEditingGroup();
    if (chosen != entt::null) {
        const entt::entity enclosingGroup = EditorContext::FindEnclosingGroup(chosen);
        if (enclosingGroup != entt::null) {
            if (editingGroup != enclosingGroup) {
                chosen = enclosingGroup;
            }
        } else if (editingGroup != entt::null) {
            EditorContext::ExitEditingGroup();
        }
    } else if (editingGroup != entt::null) {
        EditorContext::ExitEditingGroup();
    }

    if (ImGui::GetIO().KeyCtrl) {
        if (chosen != entt::null) EditorContext::ToggleEntitySelection(chosen);
    } else {
        EditorContext::SetSelectedEntity(chosen);
    }
}

} // namespace StrataEngine::ViewportDetail
