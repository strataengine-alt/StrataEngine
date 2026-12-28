#pragma once

#include "Animation/StrataSkeleton.hpp"
#include "Core/Types.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <limits>
#include <queue>
#include <string>
#include <vector>

namespace StrataEngine::Animation {

// Mixamo-style anatomical landmarks in mesh-local (or world) space.
struct AutoRigLandmarks {
    Vec3 chin       = Vec3( 0.00f, 1.56f, 0.04f);
    Vec3 groin      = Vec3( 0.00f, 0.88f, 0.00f);
    Vec3 leftWrist  = Vec3( 0.72f, 1.38f, 0.00f);
    Vec3 rightWrist = Vec3(-0.72f, 1.38f, 0.00f);
    Vec3 leftElbow  = Vec3( 0.44f, 1.38f, -0.02f);
    Vec3 rightElbow = Vec3(-0.44f, 1.38f, -0.02f);
    Vec3 leftKnee   = Vec3( 0.11f, 0.48f,  0.02f);
    Vec3 rightKnee  = Vec3(-0.11f, 0.48f,  0.02f);
    Vec3 leftAnkle  = Vec3( 0.11f, 0.08f,  0.00f);
    Vec3 rightAnkle = Vec3(-0.11f, 0.08f,  0.00f);

    bool mirrorX    = true;
    f32  meshMinY   = 0.0f;
    f32  meshMaxY   = 1.78f;

    void EnforceSymmetryFromLeft() noexcept {
        if (!mirrorX) return;
        const f32 cx = groin.x;
        rightWrist = Vec3(2.0f * cx - leftWrist.x, leftWrist.y, leftWrist.z);
        rightElbow = Vec3(2.0f * cx - leftElbow.x, leftElbow.y, leftElbow.z);
        rightKnee  = Vec3(2.0f * cx - leftKnee.x,  leftKnee.y,  leftKnee.z);
        rightAnkle = Vec3(2.0f * cx - leftAnkle.x, leftAnkle.y, leftAnkle.z);
        chin.x     = cx;
    }

    static AutoRigLandmarks AutoDetectFromBounds(const Vec3& bmin, const Vec3& bmax) noexcept {
        AutoRigLandmarks lm{};
        const f32 cx = 0.5f * (bmin.x + bmax.x);
        const f32 cz = 0.5f * (bmin.z + bmax.z);
        const f32 h  = std::max(0.2f, bmax.y - bmin.y);
        const f32 w  = std::max(0.2f, bmax.x - bmin.x);

        lm.meshMinY   = bmin.y;
        lm.meshMaxY   = bmax.y;
        lm.chin       = Vec3(cx, bmin.y + h * 0.84f, cz + (bmax.z - bmin.z) * 0.08f);
        lm.groin      = Vec3(cx, bmin.y + h * 0.49f, cz);
        lm.leftElbow  = Vec3(cx + w * 0.28f, bmin.y + h * 0.76f, cz - (bmax.z - bmin.z) * 0.04f);
        lm.leftWrist  = Vec3(cx + w * 0.44f, bmin.y + h * 0.74f, cz);
        lm.leftKnee   = Vec3(cx + w * 0.09f, bmin.y + h * 0.27f, cz + (bmax.z - bmin.z) * 0.04f);
        lm.leftAnkle  = Vec3(cx + w * 0.09f, bmin.y + h * 0.05f, cz);
        lm.mirrorX    = true;
        lm.EnforceSymmetryFromLeft();
        return lm;
    }
};

struct SkinVertexWeights {
    u16 boneIndices[4] = { 0, 0, 0, 0 };
    f32 boneWeights[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
};

struct AutoRigSettings {
    u32 voxelResolution  = 48;    // 32 (fast) / 48 (balanced) / 64 (high detail)
    u32 smoothIterations = 4;     // Laplacian smoothing passes over mesh topology
    f32 falloffPower     = 3.5f;  // Higher = crisper joint transitions, lower = softer blend
    f32 smoothFactor     = 0.45f; // Per-iteration Laplacian blend factor
};

struct AutoRigResult {
    SkeletonAsset                  skeleton;
    std::vector<SkinVertexWeights> vertexWeights;
    u32                            voxelResolution = 0;
    u32                            occupiedVoxels  = 0;
    f32                            durationMs      = 0.0f;
    bool                           success         = false;
    std::string                    message;

    bool SaveSkinWeightsJson(const std::string& path) const {
        nlohmann::json j;
        j["format"]      = "strata_skin_v1";
        j["skeleton"]    = skeleton.name;
        j["boneCount"]   = skeleton.bones.size();
        j["vertexCount"] = vertexWeights.size();
        auto& arr = j["weights"] = nlohmann::json::array();
        for (const auto& vw : vertexWeights) {
            arr.push_back({
                vw.boneIndices[0], vw.boneIndices[1], vw.boneIndices[2], vw.boneIndices[3],
                vw.boneWeights[0], vw.boneWeights[1], vw.boneWeights[2], vw.boneWeights[3]
            });
        }
        std::ofstream f(path);
        if (!f.is_open()) return false;
        f << j.dump();
        return true;
    }
};

class StrataAutoRigger {
public:
    // Builds the canonical 22-bone StrataHumanoid skeleton fitted to the Mixamo-style landmarks.
    static SkeletonAsset BuildHumanoidSkeleton(const AutoRigLandmarks& inLm, const std::string& name = "AutoRig_Humanoid") {
        AutoRigLandmarks lm = inLm;
        if (lm.mirrorX) lm.EnforceSymmetryFromLeft();

        const f32 cx = lm.groin.x;
        const f32 cz = lm.groin.z;
        const f32 torsoH = std::max(0.15f, lm.chin.y - lm.groin.y);

        // Compute world positions for all 22 canonical StrataHumanoid joints
        const Vec3 pHips        = lm.groin + Vec3(0.0f, torsoH * 0.08f, 0.0f);
        const Vec3 pSpine       = Vec3(cx, lm.groin.y + torsoH * 0.34f, cz);
        const Vec3 pChest       = Vec3(cx, lm.groin.y + torsoH * 0.68f, cz);
        const Vec3 pNeck        = Vec3(cx, lm.chin.y - torsoH * 0.08f, cz);
        const Vec3 pHead        = Vec3(cx, std::max(lm.chin.y + torsoH * 0.14f, lm.meshMaxY - torsoH * 0.12f), cz);

        const f32 shoulderY     = lm.groin.y + torsoH * 0.82f;
        const f32 lShoulderX    = cx + (lm.leftElbow.x - cx) * 0.24f;
        const f32 rShoulderX    = cx + (lm.rightElbow.x - cx) * 0.24f;
        const f32 lUpperArmX    = cx + (lm.leftElbow.x - cx) * 0.48f;
        const f32 rUpperArmX    = cx + (lm.rightElbow.x - cx) * 0.48f;

        const Vec3 pLShoulder   = Vec3(lShoulderX, shoulderY, cz);
        const Vec3 pLUpperArm   = Vec3(lUpperArmX, lm.leftElbow.y + torsoH * 0.04f, cz);
        const Vec3 pLLowerArm   = lm.leftElbow;
        const Vec3 pLHand       = lm.leftWrist;

        const Vec3 pRShoulder   = Vec3(rShoulderX, shoulderY, cz);
        const Vec3 pRUpperArm   = Vec3(rUpperArmX, lm.rightElbow.y + torsoH * 0.04f, cz);
        const Vec3 pRLowerArm   = lm.rightElbow;
        const Vec3 pRHand       = lm.rightWrist;

        const Vec3 pLUpperLeg   = Vec3(lm.leftKnee.x,  lm.groin.y + torsoH * 0.02f, cz);
        const Vec3 pLLowerLeg   = lm.leftKnee;
        const Vec3 pLFoot       = lm.leftAnkle;
        const Vec3 pLToe        = Vec3(lm.leftAnkle.x, lm.meshMinY + 0.02f, lm.leftAnkle.z + torsoH * 0.16f);

        const Vec3 pRUpperLeg   = Vec3(lm.rightKnee.x, lm.groin.y + torsoH * 0.02f, cz);
        const Vec3 pRLowerLeg   = lm.rightKnee;
        const Vec3 pRFoot       = lm.rightAnkle;
        const Vec3 pRToe        = Vec3(lm.rightAnkle.x, lm.meshMinY + 0.02f, lm.rightAnkle.z + torsoH * 0.16f);

        SkeletonAsset skel;
        skel.name = name;
        std::vector<Vec3> worldPos;
        auto add = [&](const char* bname, i32 parent, HumanoidRole role, const Vec3& wp, const char* tag = "") -> i32 {
            SkeletonBone b;
            b.name        = bname;
            b.parentIndex = parent;
            b.role        = role;
            b.chainTag    = tag;
            b.bindPos     = (parent >= 0) ? (wp - worldPos[static_cast<size_t>(parent)]) : wp;
            worldPos.push_back(wp);
            skel.bones.push_back(std::move(b));
            return static_cast<i32>(skel.bones.size()) - 1;
        };

        const i32 hips   = add("Hips",           -1,     HumanoidRole::Hips,          pHips,       "spine");
        const i32 spine  = add("Spine",          hips,   HumanoidRole::Spine,         pSpine,      "spine");
        const i32 chest  = add("Chest",          spine,  HumanoidRole::Chest,         pChest,      "spine");
        const i32 uChest = add("UpperChest",     chest,  HumanoidRole::UpperChest,    (pChest + pNeck) * 0.5f, "spine");
        const i32 neck   = add("Neck",           uChest, HumanoidRole::Neck,          pNeck,       "spine");
        add("Head",                              neck,   HumanoidRole::Head,          pHead,       "spine");

        const i32 lSh    = add("LeftShoulder",   uChest, HumanoidRole::LeftShoulder,  pLShoulder,  "arm_l");
        const i32 lUA    = add("LeftUpperArm",   lSh,    HumanoidRole::LeftUpperArm,  pLUpperArm,  "arm_l");
        const i32 lLA    = add("LeftLowerArm",   lUA,    HumanoidRole::LeftLowerArm,  pLLowerArm,  "arm_l");
        add("LeftHand",                          lLA,    HumanoidRole::LeftHand,      pLHand,      "arm_l");

        const i32 rSh    = add("RightShoulder",  uChest, HumanoidRole::RightShoulder, pRShoulder,  "arm_r");
        const i32 rUA    = add("RightUpperArm",  rSh,    HumanoidRole::RightUpperArm, pRUpperArm,  "arm_r");
        const i32 rLA    = add("RightLowerArm",  rUA,    HumanoidRole::RightLowerArm, pRLowerArm,  "arm_r");
        add("RightHand",                         rLA,    HumanoidRole::RightHand,     pRHand,      "arm_r");

        const i32 lUL    = add("LeftUpperLeg",   hips,   HumanoidRole::LeftUpperLeg,  pLUpperLeg,  "leg_l");
        const i32 lLL    = add("LeftLowerLeg",   lUL,    HumanoidRole::LeftLowerLeg,  pLLowerLeg,  "leg_l");
        const i32 lFt    = add("LeftFoot",       lLL,    HumanoidRole::LeftFoot,      pLFoot,      "leg_l");
        add("LeftToes",                          lFt,    HumanoidRole::LeftToes,      pLToe,       "leg_l");

        const i32 rUL    = add("RightUpperLeg",  hips,   HumanoidRole::RightUpperLeg, pRUpperLeg,  "leg_r");
        const i32 rLL    = add("RightLowerLeg",  rUL,    HumanoidRole::RightLowerLeg, pRLowerLeg,  "leg_r");
        const i32 rFt    = add("RightFoot",      rLL,    HumanoidRole::RightFoot,     pRFoot,      "leg_r");
        add("RightToes",                         rFt,    HumanoidRole::RightToes,     pRToe,       "leg_r");

        return skel;
    }

    // Geodesic Voxel Binding (Dionne & de Lasa, SCA/SIGGRAPH 2013) + Topological Laplacian Smoothing.
    // Works reliably on dirty / non-manifold game meshes with separate armor, clothing, or accessories.
    static AutoRigResult AutoRigMesh(
        const std::vector<Vec3>& vertices,
        const std::vector<u32>& indices,
        const AutoRigLandmarks& landmarks,
        const AutoRigSettings& settings = {},
        const std::string& skeletonName = "AutoRig_Humanoid")
    {
        auto t0 = std::chrono::high_resolution_clock::now();
        AutoRigResult res{};
        res.skeleton = BuildHumanoidSkeleton(landmarks, skeletonName);

        if (vertices.empty()) {
            res.message = "Mesh has no vertices.";
            return res;
        }

        const u32 boneCount = static_cast<u32>(res.skeleton.bones.size());
        const std::vector<Vec3> bonePos = res.skeleton.ComputeWorldPositions(Vec3::Zero());

        // Compute mesh AABB with small padding
        Vec3 bmin = vertices[0], bmax = vertices[0];
        for (const auto& v : vertices) {
            bmin.x = std::min(bmin.x, v.x); bmin.y = std::min(bmin.y, v.y); bmin.z = std::min(bmin.z, v.z);
            bmax.x = std::max(bmax.x, v.x); bmax.y = std::max(bmax.y, v.y); bmax.z = std::max(bmax.z, v.z);
        }
        const Vec3 ext = bmax - bmin;
        const f32 maxSpan = std::max({ ext.x, ext.y, ext.z, 0.1f });
        const f32 pad = maxSpan * 0.06f;
        bmin = bmin - Vec3(pad, pad, pad);
        bmax = bmax + Vec3(pad, pad, pad);
        const Vec3 paddedExt = bmax - bmin;

        const u32 N = std::clamp(settings.voxelResolution, 24u, 64u);
        res.voxelResolution = N;
        const f32 voxelSize = std::max({ paddedExt.x, paddedExt.y, paddedExt.z }) / static_cast<f32>(N);
        const u32 nx = std::clamp(static_cast<u32>(std::ceil(paddedExt.x / voxelSize)) + 1u, 4u, N + 2u);
        const u32 ny = std::clamp(static_cast<u32>(std::ceil(paddedExt.y / voxelSize)) + 1u, 4u, N + 2u);
        const u32 nz = std::clamp(static_cast<u32>(std::ceil(paddedExt.z / voxelSize)) + 1u, 4u, N + 2u);
        const size_t totalVoxels = static_cast<size_t>(nx) * ny * nz;

        auto vIdx = [nx, ny](u32 x, u32 y, u32 z) noexcept -> size_t {
            return (static_cast<size_t>(z) * ny + y) * nx + x;
        };
        auto posToGrid = [&](const Vec3& p, u32& ox, u32& oy, u32& oz) noexcept {
            ox = static_cast<u32>(std::clamp(static_cast<i32>(std::floor((p.x - bmin.x) / voxelSize)), 0, static_cast<i32>(nx - 1)));
            oy = static_cast<u32>(std::clamp(static_cast<i32>(std::floor((p.y - bmin.y) / voxelSize)), 0, static_cast<i32>(ny - 1)));
            oz = static_cast<u32>(std::clamp(static_cast<i32>(std::floor((p.z - bmin.z) / voxelSize)), 0, static_cast<i32>(nz - 1)));
        };

        // 1. Voxelize mesh vertices & triangle surfaces + 1-voxel dilation for non-manifold robustness
        std::vector<u8> rawOcc(totalVoxels, 0u);
        for (const auto& v : vertices) {
            u32 gx, gy, gz;
            posToGrid(v, gx, gy, gz);
            rawOcc[vIdx(gx, gy, gz)] = 1u;
        }
        const size_t triCount = indices.size() / 3u;
        for (size_t t = 0; t < triCount; ++t) {
            const u32 i0 = indices[t * 3u + 0u];
            const u32 i1 = indices[t * 3u + 1u];
            const u32 i2 = indices[t * 3u + 2u];
            if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) continue;
            const Vec3& a = vertices[i0];
            const Vec3& b = vertices[i1];
            const Vec3& c = vertices[i2];
            const Vec3 samples[4] = { (a + b) * 0.5f, (b + c) * 0.5f, (c + a) * 0.5f, (a + b + c) * (1.0f / 3.0f) };
            for (const auto& s : samples) {
                u32 gx, gy, gz;
                posToGrid(s, gx, gy, gz);
                rawOcc[vIdx(gx, gy, gz)] = 1u;
            }
        }

        // Also stamp bone segments into occupancy so internal skeleton voxels are always connected
        for (u32 b = 0; b < boneCount; ++b) {
            const i32 p = res.skeleton.bones[b].parentIndex;
            const Vec3 pA = (p >= 0) ? bonePos[static_cast<size_t>(p)] : bonePos[b];
            const Vec3 pB = bonePos[b];
            constexpr int kSegSteps = 8;
            for (int s = 0; s <= kSegSteps; ++s) {
                const f32 t = static_cast<f32>(s) / static_cast<f32>(kSegSteps);
                u32 gx, gy, gz;
                posToGrid(pA + (pB - pA) * t, gx, gy, gz);
                rawOcc[vIdx(gx, gy, gz)] = 1u;
            }
        }

        std::vector<u8> occ = rawOcc;
        for (u32 z = 1; z + 1 < nz; ++z) {
            for (u32 y = 1; y + 1 < ny; ++y) {
                for (u32 x = 1; x + 1 < nx; ++x) {
                    if (rawOcc[vIdx(x, y, z)]) {
                        occ[vIdx(x - 1, y, z)] = 1u; occ[vIdx(x + 1, y, z)] = 1u;
                        occ[vIdx(x, y - 1, z)] = 1u; occ[vIdx(x, y + 1, z)] = 1u;
                        occ[vIdx(x, y, z - 1)] = 1u; occ[vIdx(x, y, z + 1)] = 1u;
                    }
                }
            }
        }
        u32 occCount = 0;
        for (u8 o : occ) if (o) occCount++;
        res.occupiedVoxels = occCount;

        // 2. Multi-source Geodesic Dijkstra inside the voxel volume per bone
        constexpr f32 kInf = 1e9f;
        std::vector<f32> boneDistGrid(totalVoxels * boneCount, kInf);

        struct PQNode {
            f32 d;
            u32 idx;
            bool operator>(const PQNode& o) const noexcept { return d > o.d; }
        };

        const i32 kOff[6][3] = { {-1,0,0},{1,0,0},{0,-1,0},{0,1,0},{0,0,-1},{0,0,1} };

        for (u32 b = 0; b < boneCount; ++b) {
            f32* dist = boneDistGrid.data() + static_cast<size_t>(b) * totalVoxels;
            std::priority_queue<PQNode, std::vector<PQNode>, std::greater<PQNode>> pq;

            const i32 parent = res.skeleton.bones[b].parentIndex;
            const Vec3 pA = (parent >= 0) ? bonePos[static_cast<size_t>(parent)] : bonePos[b];
            const Vec3 pB = bonePos[b];
            constexpr int kSeedSteps = 8;
            for (int s = 0; s <= kSeedSteps; ++s) {
                const f32 t = static_cast<f32>(s) / static_cast<f32>(kSeedSteps);
                u32 gx, gy, gz;
                posToGrid(pA + (pB - pA) * t, gx, gy, gz);
                const u32 idx = static_cast<u32>(vIdx(gx, gy, gz));
                if (dist[idx] > 0.0f) {
                    dist[idx] = 0.0f;
                    pq.push({ 0.0f, idx });
                }
            }

            while (!pq.empty()) {
                const PQNode cur = pq.top();
                pq.pop();
                if (cur.d > dist[cur.idx]) continue;

                const u32 z = cur.idx / (nx * ny);
                const u32 rem = cur.idx % (nx * ny);
                const u32 y = rem / nx;
                const u32 x = rem % nx;

                for (int n = 0; n < 6; ++n) {
                    const i32 nxI = static_cast<i32>(x) + kOff[n][0];
                    const i32 nyI = static_cast<i32>(y) + kOff[n][1];
                    const i32 nzI = static_cast<i32>(z) + kOff[n][2];
                    if (nxI < 0 || nyI < 0 || nzI < 0 ||
                        nxI >= static_cast<i32>(nx) || nyI >= static_cast<i32>(ny) || nzI >= static_cast<i32>(nz)) {
                        continue;
                    }
                    const u32 nIdx = static_cast<u32>(vIdx(static_cast<u32>(nxI), static_cast<u32>(nyI), static_cast<u32>(nzI)));
                    // Penalize traversing empty air heavily (12x) so geodesics stay inside limbs!
                    const f32 stepCost = occ[nIdx] ? voxelSize : (voxelSize * 12.0f);
                    const f32 nd = cur.d + stepCost;
                    if (nd < dist[nIdx]) {
                        dist[nIdx] = nd;
                        pq.push({ nd, nIdx });
                    }
                }
            }
        }

        // 3. Map voxel geodesic distances to per-vertex full weight vectors
        const size_t vCount = vertices.size();
        const f32 power = std::clamp(settings.falloffPower, 1.5f, 8.0f);
        const f32 eps   = std::max(voxelSize * 0.5f, 1e-3f);
        std::vector<f32> fullW(vCount * boneCount, 0.0f);

        for (size_t i = 0; i < vCount; ++i) {
            u32 gx, gy, gz;
            posToGrid(vertices[i], gx, gy, gz);
            const size_t vi = vIdx(gx, gy, gz);

            f32 sumW = 0.0f;
            for (u32 b = 0; b < boneCount; ++b) {
                const f32 gd = boneDistGrid[static_cast<size_t>(b) * totalVoxels + vi];
                const f32 w  = 1.0f / std::pow(gd + eps, power);
                fullW[i * boneCount + b] = w;
                sumW += w;
            }
            if (sumW > 1e-8f) {
                const f32 inv = 1.0f / sumW;
                for (u32 b = 0; b < boneCount; ++b) fullW[i * boneCount + b] *= inv;
            } else {
                fullW[i * boneCount + 0] = 1.0f;
            }
        }

        // 4. Topological Laplacian weight smoothing over mesh adjacency
        if (settings.smoothIterations > 0 && triCount > 0) {
            std::vector<std::vector<u32>> adj(vCount);
            for (size_t t = 0; t < triCount; ++t) {
                const u32 a = indices[t * 3u + 0u];
                const u32 b = indices[t * 3u + 1u];
                const u32 c = indices[t * 3u + 2u];
                if (a >= vCount || b >= vCount || c >= vCount) continue;
                adj[a].push_back(b); adj[a].push_back(c);
                adj[b].push_back(a); adj[b].push_back(c);
                adj[c].push_back(a); adj[c].push_back(b);
            }
            std::vector<f32> nextW(fullW.size(), 0.0f);
            const f32 alpha = std::clamp(settings.smoothFactor, 0.05f, 0.85f);
            for (u32 iter = 0; iter < settings.smoothIterations; ++iter) {
                for (size_t i = 0; i < vCount; ++i) {
                    const auto& nb = adj[i];
                    if (nb.empty()) {
                        for (u32 b = 0; b < boneCount; ++b) nextW[i * boneCount + b] = fullW[i * boneCount + b];
                        continue;
                    }
                    const f32 invNb = 1.0f / static_cast<f32>(nb.size());
                    for (u32 b = 0; b < boneCount; ++b) {
                        f32 avg = 0.0f;
                        for (u32 j : nb) avg += fullW[j * boneCount + b];
                        avg *= invNb;
                        nextW[i * boneCount + b] = fullW[i * boneCount + b] * (1.0f - alpha) + avg * alpha;
                    }
                }
                fullW.swap(nextW);
            }
        }

        // 5. Extract Top-4 bone influences per vertex and normalize for GPU SkinnedMesh.hlsl
        res.vertexWeights.resize(vCount);
        for (size_t i = 0; i < vCount; ++i) {
            std::array<std::pair<f32, u16>, 4> top4 = {
                std::make_pair(0.0f, u16(0)), std::make_pair(0.0f, u16(0)),
                std::make_pair(0.0f, u16(0)), std::make_pair(0.0f, u16(0))
            };
            for (u32 b = 0; b < boneCount; ++b) {
                const f32 w = fullW[i * boneCount + b];
                if (w > top4[3].first) {
                    top4[3] = { w, static_cast<u16>(b) };
                    for (int k = 3; k > 0 && top4[k].first > top4[k - 1].first; --k) {
                        std::swap(top4[k], top4[k - 1]);
                    }
                }
            }
            f32 sum4 = top4[0].first + top4[1].first + top4[2].first + top4[3].first;
            if (sum4 < 1e-6f) {
                top4[0] = { 1.0f, 0 };
                sum4 = 1.0f;
            }
            auto& dst = res.vertexWeights[i];
            for (int k = 0; k < 4; ++k) {
                dst.boneIndices[k] = top4[k].second;
                dst.boneWeights[k] = top4[k].first / sum4;
            }
        }

        auto t1 = std::chrono::high_resolution_clock::now();
        res.durationMs = std::chrono::duration<f32, std::milli>(t1 - t0).count();
        res.success    = true;
        res.message    = "Auto-Rig complete (22 StrataHumanoid bones + Geodesic Voxel Binding).";
        return res;
    }

    enum class TestPose : u8 {
        BindPose = 0,
        APose,
        Breathing,
        WaveArm,
        WalkCycle,
        Count
    };

    static const char* TestPoseName(TestPose p) noexcept {
        static constexpr const char* kNames[] = { "Bind / T-Pose", "A-Pose", "Breathing (Live)", "Wave Arm (Live)", "Walk Cycle (Live)" };
        const auto idx = static_cast<size_t>(p);
        return idx < static_cast<size_t>(TestPose::Count) ? kNames[idx] : "Bind / T-Pose";
    }

    // Evaluates hierarchical bone delta transforms (relative to bind pose) for real-time LBS preview.
    static void EvaluateTestPose(
        const SkeletonAsset& skel,
        TestPose pose,
        f32 timeSec,
        std::vector<Mat4>& outBoneDeltas,
        std::vector<Vec3>& outPosedBonePositions) noexcept
    {
        const size_t n = skel.bones.size();
        outBoneDeltas.assign(n, Mat4::Identity());
        const std::vector<Vec3> bindPos = skel.ComputeWorldPositions(Vec3::Zero());
        outPosedBonePositions = bindPos;
        if (n == 0 || pose == TestPose::BindPose) return;

        std::vector<Mat4> worldXform(n, Mat4::Identity());

        for (size_t i = 0; i < n; ++i) {
            const auto& b = skel.bones[i];
            Vec3 rotEuler = Vec3::Zero();
            Vec3 posOff   = Vec3::Zero();

            const f32 s1 = std::sin(timeSec * 3.5f);
            const f32 s2 = std::sin(timeSec * 2.2f);
            const f32 c1 = std::cos(timeSec * 3.5f);

            if (pose == TestPose::APose) {
                if (b.role == HumanoidRole::LeftUpperArm)  rotEuler.z = -0.62f;
                if (b.role == HumanoidRole::RightUpperArm) rotEuler.z =  0.62f;
            } else if (pose == TestPose::Breathing) {
                if (b.role == HumanoidRole::Chest || b.role == HumanoidRole::UpperChest) {
                    rotEuler.x = s2 * 0.045f;
                    posOff.y   = s2 * 0.012f;
                }
                if (b.role == HumanoidRole::LeftUpperArm)  rotEuler.z = -0.52f + s2 * 0.05f;
                if (b.role == HumanoidRole::RightUpperArm) rotEuler.z =  0.52f - s2 * 0.05f;
                if (b.role == HumanoidRole::Head)          rotEuler.y = std::sin(timeSec * 1.1f) * 0.14f;
            } else if (pose == TestPose::WaveArm) {
                if (b.role == HumanoidRole::RightUpperArm) { rotEuler.z = 1.15f; rotEuler.x = -0.25f; }
                if (b.role == HumanoidRole::RightLowerArm) { rotEuler.z = 0.85f + std::sin(timeSec * 6.0f) * 0.45f; }
                if (b.role == HumanoidRole::LeftUpperArm)  { rotEuler.z = -0.55f; }
                if (b.role == HumanoidRole::Head)          { rotEuler.z = std::sin(timeSec * 3.0f) * 0.08f; }
            } else if (pose == TestPose::WalkCycle) {
                if (b.role == HumanoidRole::Hips)          { posOff.y = std::abs(c1) * 0.04f; rotEuler.y = s1 * 0.08f; }
                if (b.role == HumanoidRole::LeftUpperLeg)  { rotEuler.x =  s1 * 0.48f; }
                if (b.role == HumanoidRole::LeftLowerLeg)  { rotEuler.x = -std::max(0.0f, -c1) * 0.65f; }
                if (b.role == HumanoidRole::RightUpperLeg) { rotEuler.x = -s1 * 0.48f; }
                if (b.role == HumanoidRole::RightLowerLeg) { rotEuler.x = -std::max(0.0f,  c1) * 0.65f; }
                if (b.role == HumanoidRole::LeftUpperArm)  { rotEuler.z = -0.55f; rotEuler.x = -s1 * 0.42f; }
                if (b.role == HumanoidRole::RightUpperArm) { rotEuler.z =  0.55f; rotEuler.x =  s1 * 0.42f; }
                if (b.role == HumanoidRole::LeftLowerArm)  { rotEuler.x =  0.25f; }
                if (b.role == HumanoidRole::RightLowerArm) { rotEuler.x =  0.25f; }
            }

            Mat4 localM = Mat4::Translation(b.bindPos + posOff) * Mat4::RotationEuler(rotEuler);
            if (b.parentIndex >= 0 && static_cast<size_t>(b.parentIndex) < i) {
                worldXform[i] = worldXform[static_cast<size_t>(b.parentIndex)] * localM;
            } else {
                worldXform[i] = localM;
            }

            outPosedBonePositions[i] = Vec3(worldXform[i].m[12], worldXform[i].m[13], worldXform[i].m[14]);
            // Delta transform taking a bind-pose world point p -> posed world point: worldXform * T(-bindPos)
            outBoneDeltas[i] = worldXform[i] * Mat4::Translation(bindPos[i] * -1.0f);
        }
    }

    static void EvaluateLinearBlendSkinning(
        const std::vector<Vec3>& bindVertsWS,
        const std::vector<SkinVertexWeights>& weights,
        const std::vector<Mat4>& boneDeltas,
        std::vector<Vec3>& outDeformedWS) noexcept
    {
        const size_t n = bindVertsWS.size();
        outDeformedWS.resize(n);
        if (weights.size() != n || boneDeltas.empty()) {
            outDeformedWS = bindVertsWS;
            return;
        }
        const size_t bCount = boneDeltas.size();
        for (size_t i = 0; i < n; ++i) {
            const Vec3& p = bindVertsWS[i];
            const auto& vw = weights[i];
            Vec3 acc = Vec3::Zero();
            for (int k = 0; k < 4; ++k) {
                const f32 w = vw.boneWeights[k];
                if (w <= 1e-5f) continue;
                const size_t bIdx = std::min(static_cast<size_t>(vw.boneIndices[k]), bCount - 1u);
                const Mat4& m = boneDeltas[bIdx];
                acc.x += w * (m.m[0] * p.x + m.m[4] * p.y + m.m[8]  * p.z + m.m[12]);
                acc.y += w * (m.m[1] * p.x + m.m[5] * p.y + m.m[9]  * p.z + m.m[13]);
                acc.z += w * (m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]);
            }
            outDeformedWS[i] = acc;
        }
    }
};

// Shared live preview state read by ViewportPanel (3D Skeleton + Weight Heatmap) & written by AnimIKPanel.
struct AutoRigLivePreviewState {
    static AutoRigLivePreviewState& Get() noexcept {
        static AutoRigLivePreviewState inst;
        return inst;
    }

    bool                           active           = false;
    bool                           showSkeleton     = true;
    bool                           showHeatmap      = true;
    int                            inspectBoneIndex = 0;
    StrataAutoRigger::TestPose     testPose         = StrataAutoRigger::TestPose::BindPose;
    f32                            poseTimeSec      = 0.0f;

    SkeletonAsset                  skeleton;
    std::vector<Vec3>              bindVerticesWS;
    std::vector<Vec3>              deformedVerticesWS;
    std::vector<SkinVertexWeights> vertexWeights;
    std::vector<Vec3>              posedBonePositionsWS;
};

} // namespace StrataEngine::Animation
