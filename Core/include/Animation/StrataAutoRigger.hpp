#pragma once

#include "Animation/StrataProceduralRig.hpp"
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
#include <unordered_map>
#include <vector>

namespace StrataEngine::Animation {

// Mixamo-style anatomical landmarks (13 pins) in mesh-local or world space.
struct AutoRigLandmarks {
    Vec3 head          = Vec3( 0.00f, 1.70f,  0.00f);
    Vec3 chin          = Vec3( 0.00f, 1.54f,  0.04f);
    Vec3 groin         = Vec3( 0.00f, 0.88f,  0.00f);
    Vec3 leftShoulder  = Vec3( 0.19f, 1.44f,  0.00f);
    Vec3 rightShoulder = Vec3(-0.19f, 1.44f,  0.00f);
    Vec3 leftElbow     = Vec3( 0.42f, 1.24f, -0.02f);
    Vec3 rightElbow    = Vec3(-0.42f, 1.24f, -0.02f);
    Vec3 leftWrist     = Vec3( 0.64f, 1.04f,  0.00f);
    Vec3 rightWrist    = Vec3(-0.64f, 1.04f,  0.00f);
    Vec3 leftKnee      = Vec3( 0.11f, 0.48f,  0.02f);
    Vec3 rightKnee     = Vec3(-0.11f, 0.48f,  0.02f);
    Vec3 leftAnkle     = Vec3( 0.11f, 0.08f,  0.00f);
    Vec3 rightAnkle    = Vec3(-0.11f, 0.08f,  0.00f);

    bool mirrorX       = true;
    f32  meshMinY      = 0.0f;
    f32  meshMaxY      = 1.78f;

    void EnforceSymmetryFromLeft() noexcept {
        if (!mirrorX) return;
        const f32 cx = groin.x;
        rightShoulder = Vec3(2.0f * cx - leftShoulder.x, leftShoulder.y, leftShoulder.z);
        rightElbow    = Vec3(2.0f * cx - leftElbow.x,    leftElbow.y,    leftElbow.z);
        rightWrist    = Vec3(2.0f * cx - leftWrist.x,    leftWrist.y,    leftWrist.z);
        rightKnee     = Vec3(2.0f * cx - leftKnee.x,     leftKnee.y,     leftKnee.z);
        rightAnkle    = Vec3(2.0f * cx - leftAnkle.x,    leftAnkle.y,    leftAnkle.z);
        head.x        = cx;
        chin.x        = cx;
    }

    void EnforceSymmetryFromRight() noexcept {
        if (!mirrorX) return;
        const f32 cx = groin.x;
        leftShoulder = Vec3(2.0f * cx - rightShoulder.x, rightShoulder.y, rightShoulder.z);
        leftElbow    = Vec3(2.0f * cx - rightElbow.x,    rightElbow.y,    rightElbow.z);
        leftWrist    = Vec3(2.0f * cx - rightWrist.x,    rightWrist.y,    rightWrist.z);
        leftKnee     = Vec3(2.0f * cx - rightKnee.x,     rightKnee.y,     rightKnee.z);
        leftAnkle    = Vec3(2.0f * cx - rightAnkle.x,    rightAnkle.y,    rightAnkle.z);
        head.x       = cx;
        chin.x       = cx;
    }

    static AutoRigLandmarks AutoDetectFromBounds(const Vec3& bmin, const Vec3& bmax) noexcept {
        AutoRigLandmarks lm{};
        const f32 cx = 0.5f * (bmin.x + bmax.x);
        const f32 cz = 0.5f * (bmin.z + bmax.z);
        const f32 h  = std::max(0.2f, bmax.y - bmin.y);
        const f32 w  = std::max(0.2f, bmax.x - bmin.x);
        const f32 d  = std::max(0.1f, bmax.z - bmin.z);

        lm.meshMinY      = bmin.y;
        lm.meshMaxY      = bmax.y;
        lm.head          = Vec3(cx, bmin.y + h * 0.94f, cz);
        lm.chin          = Vec3(cx, bmin.y + h * 0.84f, cz + d * 0.08f);
        lm.groin         = Vec3(cx, bmin.y + h * 0.49f, cz);
        lm.leftShoulder  = Vec3(cx + w * 0.14f, bmin.y + h * 0.80f, cz);
        lm.leftElbow     = Vec3(cx + w * 0.28f, bmin.y + h * 0.67f, cz - d * 0.04f);
        lm.leftWrist     = Vec3(cx + w * 0.42f, bmin.y + h * 0.55f, cz);
        lm.leftKnee      = Vec3(cx + w * 0.09f, bmin.y + h * 0.27f, cz + d * 0.04f);
        lm.leftAnkle     = Vec3(cx + w * 0.09f, bmin.y + h * 0.05f, cz);
        lm.mirrorX       = true;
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
    u32 smoothIterations = 8;     // Position-welded Laplacian smoothing passes for progressive joint bending
    f32 falloffPower     = 2.4f;  // Smooth progressive falloff across joints
    f32 smoothFactor     = 0.55f; // Per-iteration Laplacian blend factor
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

        // Compute world positions for all 22 canonical StrataHumanoid joints from the 13 Mixamo landmarks
        const f32 avgShoulderY  = 0.5f * (lm.leftShoulder.y + lm.rightShoulder.y);
        const f32 avgShoulderZ  = 0.5f * (lm.leftShoulder.z + lm.rightShoulder.z);
        const Vec3 pHips        = lm.groin + Vec3(0.0f, torsoH * 0.08f, 0.0f);
        const Vec3 pSpine       = Vec3(cx, lm.groin.y + torsoH * 0.34f, cz);
        const Vec3 pChest       = Vec3(cx, lm.groin.y + torsoH * 0.64f, 0.5f * (cz + avgShoulderZ));
        const Vec3 pUpperChest  = Vec3(cx, avgShoulderY - torsoH * 0.04f, avgShoulderZ);
        const Vec3 pNeck        = Vec3(cx, lm.chin.y - torsoH * 0.06f, 0.5f * (lm.chin.z + avgShoulderZ));
        const Vec3 pHead        = lm.head;

        const Vec3 pLShoulder   = (pUpperChest + lm.leftShoulder) * 0.5f;
        const Vec3 pLUpperArm   = lm.leftShoulder;
        const Vec3 pLLowerArm   = lm.leftElbow;
        const Vec3 pLHand       = lm.leftWrist;

        const Vec3 pRShoulder   = (pUpperChest + lm.rightShoulder) * 0.5f;
        const Vec3 pRUpperArm   = lm.rightShoulder;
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
        const i32 uChest = add("UpperChest",     chest,  HumanoidRole::UpperChest,    pUpperChest, "spine");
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

        // Compute anatomical bone segments: each bone b owns the segment [bonePos[b] -> primary child]
        // (e.g. LeftUpperArm owns Shoulder->Elbow, LeftLowerArm owns Elbow->Wrist, LeftUpperLeg owns Hip->Knee)
        std::vector<Vec3> boneSegA(boneCount);
        std::vector<Vec3> boneSegB(boneCount);
        for (u32 b = 0; b < boneCount; ++b) {
            boneSegA[b] = bonePos[b];
            Vec3 childSum = Vec3::Zero();
            u32  childCnt = 0u;
            for (u32 c = 0; c < boneCount; ++c) {
                if (res.skeleton.bones[c].parentIndex == static_cast<i32>(b)) {
                    // For UpperChest, prefer Neck so spine segment stays centered instead of pulling to shoulders
                    if (res.skeleton.bones[b].role == HumanoidRole::UpperChest &&
                        res.skeleton.bones[c].role != HumanoidRole::Neck) continue;
                    // For Hips, prefer Spine so hips segment stays centered
                    if (res.skeleton.bones[b].role == HumanoidRole::Hips &&
                        res.skeleton.bones[c].role != HumanoidRole::Spine) continue;
                    childSum = childSum + bonePos[c];
                    childCnt++;
                }
            }
            if (childCnt > 0u) {
                boneSegB[b] = childSum * (1.0f / static_cast<f32>(childCnt));
            } else {
                // Leaf bone (Head, Hand, Toes): extend slightly along parent->bone direction
                const i32 p = res.skeleton.bones[b].parentIndex;
                Vec3 dir = (p >= 0) ? (bonePos[b] - bonePos[static_cast<size_t>(p)]) : Vec3::Up();
                const f32 len = dir.Length();
                const f32 extLen = (len > 1e-4f) ? std::min(len * 0.45f, maxSpan * 0.10f) : (maxSpan * 0.06f);
                dir = (len > 1e-4f) ? (dir * (1.0f / len)) : Vec3::Up();
                boneSegB[b] = bonePos[b] + dir * extLen;
            }
        }

        // Also stamp bone segments into occupancy so internal skeleton voxels are always connected
        for (u32 b = 0; b < boneCount; ++b) {
            const Vec3 pA = boneSegA[b];
            const Vec3 pB = boneSegB[b];
            constexpr int kSegSteps = 10;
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

            const Vec3 pA = boneSegA[b];
            const Vec3 pB = boneSegB[b];
            constexpr int kSeedSteps = 10;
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

        // 3. Position-Welded Vertex Grouping (stitches UV seams & hard-edge splits so mesh NEVER tears!)
        const size_t vCount = vertices.size();
        const f32 weldScale = 10000.0f / std::max(maxSpan, 0.1f);
        auto hashPos = [weldScale](const Vec3& p) noexcept -> u64 {
            const i64 ix = static_cast<i64>(std::llround(p.x * weldScale));
            const i64 iy = static_cast<i64>(std::llround(p.y * weldScale));
            const i64 iz = static_cast<i64>(std::llround(p.z * weldScale));
            u64 h = static_cast<u64>(ix) * 73856093ull;
            h ^= static_cast<u64>(iy) * 19349663ull;
            h ^= static_cast<u64>(iz) * 83492791ull;
            return h;
        };

        std::unordered_map<u64, u32> weldMap;
        weldMap.reserve(vCount);
        std::vector<u32>  vertToWeld(vCount, 0u);
        std::vector<Vec3> weldPos;
        weldPos.reserve(vCount / 2u + 1u);
        for (size_t i = 0; i < vCount; ++i) {
            const u64 h = hashPos(vertices[i]);
            auto it = weldMap.find(h);
            if (it == weldMap.end()) {
                const u32 wid = static_cast<u32>(weldPos.size());
                weldMap.emplace(h, wid);
                weldPos.push_back(vertices[i]);
                vertToWeld[i] = wid;
            } else {
                vertToWeld[i] = it->second;
            }
        }
        const size_t wCount = weldPos.size();

        // Trilinear interpolation helper on voxel distance grid + continuous point-to-segment distance
        auto sampleTrilinearDist = [&](u32 b, const Vec3& p) noexcept -> f32 {
            const f32* dist = boneDistGrid.data() + static_cast<size_t>(b) * totalVoxels;
            const f32 fx = std::clamp((p.x - bmin.x) / voxelSize - 0.5f, 0.0f, static_cast<f32>(nx - 1u));
            const f32 fy = std::clamp((p.y - bmin.y) / voxelSize - 0.5f, 0.0f, static_cast<f32>(ny - 1u));
            const f32 fz = std::clamp((p.z - bmin.z) / voxelSize - 0.5f, 0.0f, static_cast<f32>(nz - 1u));
            const u32 x0 = static_cast<u32>(std::floor(fx)), x1 = std::min(x0 + 1u, nx - 1u);
            const u32 y0 = static_cast<u32>(std::floor(fy)), y1 = std::min(y0 + 1u, ny - 1u);
            const u32 z0 = static_cast<u32>(std::floor(fz)), z1 = std::min(z0 + 1u, nz - 1u);
            const f32 tx = fx - static_cast<f32>(x0);
            const f32 ty = fy - static_cast<f32>(y0);
            const f32 tz = fz - static_cast<f32>(z0);

            const f32 c000 = dist[vIdx(x0, y0, z0)], c100 = dist[vIdx(x1, y0, z0)];
            const f32 c010 = dist[vIdx(x0, y1, z0)], c110 = dist[vIdx(x1, y1, z0)];
            const f32 c001 = dist[vIdx(x0, y0, z1)], c101 = dist[vIdx(x1, y0, z1)];
            const f32 c011 = dist[vIdx(x0, y1, z1)], c111 = dist[vIdx(x1, y1, z1)];
            const f32 c00 = c000 + (c100 - c000) * tx;
            const f32 c10 = c010 + (c110 - c010) * tx;
            const f32 c01 = c001 + (c101 - c001) * tx;
            const f32 c11 = c011 + (c111 - c011) * tx;
            const f32 c0  = c00 + (c10 - c00) * ty;
            const f32 c1  = c01 + (c11 - c01) * ty;
            return c0 + (c1 - c0) * tz;
        };

        auto pointToSegDist = [](const Vec3& p, const Vec3& a, const Vec3& b) noexcept -> f32 {
            const Vec3 ab = b - a;
            const f32 len2 = ab.x * ab.x + ab.y * ab.y + ab.z * ab.z;
            const f32 t = (len2 > 1e-8f) ? std::clamp(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y + (p.z - a.z) * ab.z) / len2, 0.0f, 1.0f) : 0.0f;
            const Vec3 q = a + ab * t;
            return (p - q).Length();
        };

        // 4. Compute smooth per-welded-vertex weight vectors (Trilinear Geodesic + Bone Capsule Blend)
        const f32 power = std::clamp(settings.falloffPower, 1.2f, 6.0f);
        const f32 eps   = std::max(voxelSize * 1.15f, maxSpan * 0.025f);
        std::vector<f32> fullW(wCount * boneCount, 0.0f);

        for (size_t i = 0; i < wCount; ++i) {
            const Vec3& p = weldPos[i];
            f32 sumW = 0.0f;
            for (u32 b = 0; b < boneCount; ++b) {
                const f32 gd = sampleTrilinearDist(b, p);
                const f32 sd = pointToSegDist(p, boneSegA[b], boneSegB[b]);
                // Blend geodesic voxel distance (keeps arms/legs isolated) with smooth continuous capsule distance (eliminates voxel staircasing)
                const f32 effD = gd * 0.65f + sd * 0.35f;
                const f32 w    = 1.0f / std::pow(effD + eps, power);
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

        // 5. Position-Welded Topological Laplacian weight smoothing (smooths across UV seams & hard edges!)
        if (settings.smoothIterations > 0 && triCount > 0) {
            std::vector<std::vector<u32>> adj(wCount);
            for (size_t t = 0; t < triCount; ++t) {
                const u32 ia = indices[t * 3u + 0u];
                const u32 ib = indices[t * 3u + 1u];
                const u32 ic = indices[t * 3u + 2u];
                if (ia >= vCount || ib >= vCount || ic >= vCount) continue;
                const u32 a = vertToWeld[ia];
                const u32 b = vertToWeld[ib];
                const u32 c = vertToWeld[ic];
                if (a != b) { adj[a].push_back(b); adj[b].push_back(a); }
                if (b != c) { adj[b].push_back(c); adj[c].push_back(b); }
                if (c != a) { adj[c].push_back(a); adj[a].push_back(c); }
            }
            for (auto& nb : adj) {
                std::sort(nb.begin(), nb.end());
                nb.erase(std::unique(nb.begin(), nb.end()), nb.end());
            }
            std::vector<f32> nextW(fullW.size(), 0.0f);
            const f32 alpha = std::clamp(settings.smoothFactor, 0.05f, 0.85f);
            for (u32 iter = 0; iter < settings.smoothIterations; ++iter) {
                for (size_t i = 0; i < wCount; ++i) {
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

        // 6. Extract Top-4 bone influences per welded vertex and broadcast IDENTICAL weights to all split vertices
        std::vector<SkinVertexWeights> weldedWeights(wCount);
        for (size_t i = 0; i < wCount; ++i) {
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
            auto& dst = weldedWeights[i];
            for (int k = 0; k < 4; ++k) {
                dst.boneIndices[k] = top4[k].second;
                dst.boneWeights[k] = top4[k].first / sum4;
            }
        }

        res.vertexWeights.resize(vCount);
        for (size_t i = 0; i < vCount; ++i) {
            res.vertexWeights[i] = weldedWeights[vertToWeld[i]];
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

    // Dual Quaternion Skinning (Kavan et al., I3D 2007) — eliminates candy-wrapper volume collapse at joints!
    struct DualQuat {
        f32 rx = 0.0f, ry = 0.0f, rz = 0.0f, rw = 1.0f; // Real (rotation) quaternion
        f32 dx = 0.0f, dy = 0.0f, dz = 0.0f, dw = 0.0f; // Dual (translation) quaternion

        static DualQuat FromMatrix(const Mat4& m) noexcept {
            // Orthonormalize upper 3x3 to extract pure rotation quaternion
            Vec3 c0(m.m[0], m.m[1], m.m[2]);
            Vec3 c1(m.m[4], m.m[5], m.m[6]);
            Vec3 c2(m.m[8], m.m[9], m.m[10]);
            if (c0.Length() > 1e-6f) c0 = c0.Normalized(); else c0 = Vec3(1, 0, 0);
            if (c1.Length() > 1e-6f) c1 = c1.Normalized(); else c1 = Vec3(0, 1, 0);
            if (c2.Length() > 1e-6f) c2 = c2.Normalized(); else c2 = Vec3(0, 0, 1);

            const f32 m00 = c0.x, m01 = c1.x, m02 = c2.x;
            const f32 m10 = c0.y, m11 = c1.y, m12 = c2.y;
            const f32 m20 = c0.z, m21 = c1.z, m22 = c2.z;
            const f32 tr = m00 + m11 + m22;
            DualQuat dq{};
            if (tr > 0.0f) {
                const f32 s = std::sqrt(tr + 1.0f) * 2.0f;
                dq.rw = 0.25f * s; dq.rx = (m21 - m12) / s; dq.ry = (m02 - m20) / s; dq.rz = (m10 - m01) / s;
            } else if (m00 > m11 && m00 > m22) {
                const f32 s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
                dq.rw = (m21 - m12) / s; dq.rx = 0.25f * s; dq.ry = (m01 + m10) / s; dq.rz = (m02 + m20) / s;
            } else if (m11 > m22) {
                const f32 s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
                dq.rw = (m02 - m20) / s; dq.rx = (m01 + m10) / s; dq.ry = 0.25f * s; dq.rz = (m12 + m21) / s;
            } else {
                const f32 s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
                dq.rw = (m10 - m01) / s; dq.rx = (m02 + m20) / s; dq.ry = (m12 + m21) / s; dq.rz = 0.25f * s;
            }
            const f32 len = std::sqrt(dq.rx * dq.rx + dq.ry * dq.ry + dq.rz * dq.rz + dq.rw * dq.rw);
            if (len > 1e-6f) { const f32 inv = 1.0f / len; dq.rx *= inv; dq.ry *= inv; dq.rz *= inv; dq.rw *= inv; }

            // Dual part: qd = 0.5 * (t_quat * qr)
            const f32 tx = m.m[12], ty = m.m[13], tz = m.m[14];
            dq.dx =  0.5f * ( tx * dq.rw + ty * dq.rz - tz * dq.ry);
            dq.dy =  0.5f * (-tx * dq.rz + ty * dq.rw + tz * dq.rx);
            dq.dz =  0.5f * ( tx * dq.ry - ty * dq.rx + tz * dq.rw);
            dq.dw = -0.5f * ( tx * dq.rx + ty * dq.ry + tz * dq.rz);
            return dq;
        }

        Vec3 TransformPoint(const Vec3& p) const noexcept {
            const f32 len = std::sqrt(rx * rx + ry * ry + rz * rz + rw * rw);
            if (len < 1e-6f) return p;
            const f32 inv = 1.0f / len;
            const f32 qx = rx * inv, qy = ry * inv, qz = rz * inv, qw = rw * inv;
            const f32 ex = dx * inv, ey = dy * inv, ez = dz * inv, ew = dw * inv;

            // Rotate p by qr: p' = p + 2 * cross(qr.xyz, cross(qr.xyz, p) + qr.w * p)
            const Vec3 rv(qx, qy, qz);
            const Vec3 t1 = rv.Cross(p) + p * qw;
            const Vec3 rotP = p + rv.Cross(t1) * 2.0f;

            // Extract translation t = 2 * (qd * conj(qr))
            const Vec3 dv(ex, ey, ez);
            const Vec3 trans = (dv * qw - rv * ew + rv.Cross(dv)) * 2.0f;
            return rotP + trans;
        }
    };

    static void EvaluateDualQuaternionSkinning(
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
        std::vector<DualQuat> boneDQs(bCount);
        std::vector<f32>      boneScale(bCount, 1.0f);
        for (size_t b = 0; b < bCount; ++b) {
            boneDQs[b] = DualQuat::FromMatrix(boneDeltas[b]);
            const f32 sx = Vec3(boneDeltas[b].m[0], boneDeltas[b].m[1], boneDeltas[b].m[2]).Length();
            const f32 sy = Vec3(boneDeltas[b].m[4], boneDeltas[b].m[5], boneDeltas[b].m[6]).Length();
            const f32 sz = Vec3(boneDeltas[b].m[8], boneDeltas[b].m[9], boneDeltas[b].m[10]).Length();
            boneScale[b] = (sx + sy + sz) / 3.0f;
        }

        for (size_t i = 0; i < n; ++i) {
            const Vec3& p = bindVertsWS[i];
            const auto& vw = weights[i];
            const size_t b0 = std::min(static_cast<size_t>(vw.boneIndices[0]), bCount - 1u);
            const DualQuat& ref = boneDQs[b0];

            DualQuat acc{ 0, 0, 0, 0, 0, 0, 0, 0 };
            bool hasNonUnitScale = false;
            for (int k = 0; k < 4; ++k) {
                f32 w = vw.boneWeights[k];
                if (w <= 1e-5f) continue;
                const size_t bIdx = std::min(static_cast<size_t>(vw.boneIndices[k]), bCount - 1u);
                if (std::abs(boneScale[bIdx] - 1.0f) > 0.02f) hasNonUnitScale = true;
                const DualQuat& dq = boneDQs[bIdx];
                // Antipodality fix: ensure shortest-path hemisphere blending!
                const f32 dot = ref.rx * dq.rx + ref.ry * dq.ry + ref.rz * dq.rz + ref.rw * dq.rw;
                if (dot < 0.0f) w = -w;
                acc.rx += w * dq.rx; acc.ry += w * dq.ry; acc.rz += w * dq.rz; acc.rw += w * dq.rw;
                acc.dx += w * dq.dx; acc.dy += w * dq.dy; acc.dz += w * dq.dz; acc.dw += w * dq.dw;
            }
            if (hasNonUnitScale) {
                // Blend cleanly with LBS when user actively scales a bone with 'R'
                Vec3 lbs = Vec3::Zero();
                for (int k = 0; k < 4; ++k) {
                    const f32 w = vw.boneWeights[k];
                    if (w <= 1e-5f) continue;
                    const Mat4& m = boneDeltas[std::min(static_cast<size_t>(vw.boneIndices[k]), bCount - 1u)];
                    lbs.x += w * (m.m[0] * p.x + m.m[4] * p.y + m.m[8]  * p.z + m.m[12]);
                    lbs.y += w * (m.m[1] * p.x + m.m[5] * p.y + m.m[9]  * p.z + m.m[13]);
                    lbs.z += w * (m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]);
                }
                outDeformedWS[i] = lbs;
            } else {
                outDeformedWS[i] = acc.TransformPoint(p);
            }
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

// 3D NURBS-style wireframe control ring descriptor rendered & picked directly in the Viewport.
struct RigControlRing {
    u32         entityId = 0xFFFFFFFFu;
    std::string name;
    Vec3        centerWS = Vec3::Zero();
    Vec3        axisU    = Vec3(1.0f, 0.0f, 0.0f);
    Vec3        axisV    = Vec3(0.0f, 0.0f, 1.0f);
    f32         radius   = 0.14f;
    Vec3        color    = Vec3(0.25f, 0.90f, 1.0f);
};

// Combined Rigged Character Asset (.schar.json): Mesh reference + Material + Skeleton + GVB Skin Weights + Control Rig.
struct RiggedCharacterAsset {
    std::string                    name;
    std::string                    meshSourcePath;
    i32                            meshIndex = 0;
    Vec3                           position  = Vec3::Zero();
    Vec3                           rotation  = Vec3::Zero();
    Vec3                           scale     = Vec3(1.0f, 1.0f, 1.0f);
    Vec3                           albedo    = Vec3(0.85f, 0.85f, 0.85f);
    f32                            metallic  = 0.0f;
    f32                            roughness = 0.5f;
    std::string                    albedoMapPath;
    std::string                    normalMapPath;
    std::string                    metallicRoughnessMapPath;
    SkeletonAsset                  skeleton;
    std::vector<SkinVertexWeights> vertexWeights;

    bool SaveToFile(const std::string& path) const {
        nlohmann::json j;
        j["format"]    = "strata_rigged_character_v1";
        j["name"]      = name;
        j["mesh"]      = {
            {"sourcePath", meshSourcePath},
            {"meshIndex",  meshIndex},
            {"position",   { position.x, position.y, position.z }},
            {"rotation",   { rotation.x, rotation.y, rotation.z }},
            {"scale",      { scale.x,    scale.y,    scale.z    }}
        };
        j["material"]  = {
            {"albedo",                   { albedo.x, albedo.y, albedo.z }},
            {"metallic",                 metallic},
            {"roughness",                roughness},
            {"albedoMapPath",            albedoMapPath},
            {"normalMapPath",            normalMapPath},
            {"metallicRoughnessMapPath", metallicRoughnessMapPath}
        };
        auto& bonesArr = j["skeleton"]["bones"] = nlohmann::json::array();
        j["skeleton"]["name"] = skeleton.name;
        for (const auto& b : skeleton.bones) {
            bonesArr.push_back({
                {"name",        b.name},
                {"parentIndex", b.parentIndex},
                {"role",        static_cast<u32>(b.role)},
                {"chainTag",    b.chainTag},
                {"bindPos",     { b.bindPos.x, b.bindPos.y, b.bindPos.z }}
            });
        }
        auto& wArr = j["weights"] = nlohmann::json::array();
        for (const auto& vw : vertexWeights) {
            wArr.push_back({
                vw.boneIndices[0], vw.boneIndices[1], vw.boneIndices[2], vw.boneIndices[3],
                vw.boneWeights[0], vw.boneWeights[1], vw.boneWeights[2], vw.boneWeights[3]
            });
        }
        std::ofstream f(path);
        if (!f.is_open()) return false;
        f << j.dump(2);
        return true;
    }

    bool LoadFromFile(const std::string& path) {
        std::ifstream f(path);
        if (!f.is_open()) return false;
        try {
            nlohmann::json j;
            f >> j;
            name = j.value("name", "RiggedCharacter");
            if (j.contains("mesh")) {
                const auto& m = j["mesh"];
                meshSourcePath = m.value("sourcePath", "");
                meshIndex      = m.value("meshIndex", 0);
                if (m.contains("position") && m["position"].size() == 3)
                    position = Vec3(m["position"][0], m["position"][1], m["position"][2]);
                if (m.contains("rotation") && m["rotation"].size() == 3)
                    rotation = Vec3(m["rotation"][0], m["rotation"][1], m["rotation"][2]);
                if (m.contains("scale") && m["scale"].size() == 3)
                    scale    = Vec3(m["scale"][0], m["scale"][1], m["scale"][2]);
            }
            if (j.contains("material")) {
                const auto& mat = j["material"];
                if (mat.contains("albedo") && mat["albedo"].size() == 3)
                    albedo = Vec3(mat["albedo"][0], mat["albedo"][1], mat["albedo"][2]);
                metallic                 = mat.value("metallic", 0.0f);
                roughness                = mat.value("roughness", 0.5f);
                albedoMapPath            = mat.value("albedoMapPath", "");
                normalMapPath            = mat.value("normalMapPath", "");
                metallicRoughnessMapPath = mat.value("metallicRoughnessMapPath", "");
            }
            skeleton.bones.clear();
            if (j.contains("skeleton")) {
                skeleton.name = j["skeleton"].value("name", name + "_Skeleton");
                if (j["skeleton"].contains("bones")) {
                    for (const auto& jb : j["skeleton"]["bones"]) {
                        SkeletonBone b{};
                        b.name        = jb.value("name", "Bone");
                        b.parentIndex = jb.value("parentIndex", -1);
                        b.role        = static_cast<HumanoidRole>(jb.value("role", 0u));
                        b.chainTag    = jb.value("chainTag", "");
                        if (jb.contains("bindPos") && jb["bindPos"].size() == 3)
                            b.bindPos = Vec3(jb["bindPos"][0], jb["bindPos"][1], jb["bindPos"][2]);
                        skeleton.bones.push_back(std::move(b));
                    }
                }
            }
            vertexWeights.clear();
            if (j.contains("weights") && j["weights"].is_array()) {
                vertexWeights.reserve(j["weights"].size());
                for (const auto& jw : j["weights"]) {
                    if (!jw.is_array() || jw.size() != 8) continue;
                    SkinVertexWeights vw{};
                    for (int k = 0; k < 4; ++k) {
                        vw.boneIndices[k] = static_cast<u16>(jw[k].get<u32>());
                        vw.boneWeights[k] = jw[k + 4].get<f32>();
                    }
                    vertexWeights.push_back(vw);
                }
            }
            return !skeleton.bones.empty();
        } catch (...) {
            return false;
        }
    }
};

struct RigUndoEntry {
    enum class Kind : u8 { BoneTransform = 0, WeightStroke = 1 };
    Kind                           kind     = Kind::BoneTransform;
    u32                            entityId = 0xFFFFFFFFu;
    Vec3                           pos      = Vec3::Zero();
    Vec3                           rot      = Vec3::Zero();
    Vec3                           scl      = Vec3(1.0f, 1.0f, 1.0f);
    std::vector<SkinVertexWeights> weights;
};

// Shared live preview state read by ViewportPanel (3D Skeleton + Weight Heatmap + Control Rings + Weight Paint) & written by AnimIKPanel.
struct AutoRigLivePreviewState {
    static AutoRigLivePreviewState& Get() noexcept {
        static AutoRigLivePreviewState inst;
        return inst;
    }

    bool                           active           = false;
    bool                           showSkeleton     = true;
    bool                           showHeatmap      = true;
    bool                           showControlRings = true;
    bool                           useDualQuatSkinning = true; // Paper #1: Dual Quaternion Skinning (Kavan et al., I3D 2007)
    ProceduralRigSettings          procRigSettings;            // Sprint 3: Real-Time Foot-Locking IK + Spring-Damper Inertia
    ProceduralRigRuntimeState      procRigState;
    int                            inspectBoneIndex = 0;
    StrataAutoRigger::TestPose     testPose         = StrataAutoRigger::TestPose::BindPose;
    f32                            poseTimeSec      = 0.0f;

    // Interactive Weight Painting Brush State
    bool                           weightPaintMode  = false;
    int                            paintBrushMode   = 0;     // 0=Add, 1=Subtract, 2=Smooth, 3=Set
    f32                            paintRadiusPx    = 42.0f;
    f32                            paintStrength    = 0.35f;
    f32                            paintTargetVal   = 1.0f;
    bool                           paintMirrorX     = true;

    SkeletonAsset                  skeleton;
    std::vector<Vec3>              bindVerticesWS;
    std::vector<Vec2>              bindUVs;
    std::vector<u32>               bindIndices;
    std::vector<Vec3>              deformedVerticesWS;
    std::vector<SkinVertexWeights> vertexWeights;
    std::vector<Vec3>              posedBonePositionsWS;
    std::vector<RigControlRing>    controlRings;

    // Granular Rig Undo / Redo (per-control transform drag & per-brush stroke — never wipes the rig!)
    std::vector<RigUndoEntry>      rigUndoStack;
    std::vector<RigUndoEntry>      rigRedoStack;

    void ClearRigHistory() noexcept {
        rigUndoStack.clear();
        rigRedoStack.clear();
    }

    void PushBoneTransformUndo(u32 entityId, const Vec3& pos, const Vec3& rot, const Vec3& scl) noexcept {
        RigUndoEntry e{};
        e.kind     = RigUndoEntry::Kind::BoneTransform;
        e.entityId = entityId;
        e.pos      = pos;
        e.rot      = rot;
        e.scl      = scl;
        rigUndoStack.push_back(std::move(e));
        if (rigUndoStack.size() > 64) rigUndoStack.erase(rigUndoStack.begin());
        rigRedoStack.clear();
    }

    void PushWeightStrokeUndo() noexcept {
        if (vertexWeights.empty()) return;
        RigUndoEntry e{};
        e.kind    = RigUndoEntry::Kind::WeightStroke;
        e.weights = vertexWeights;
        rigUndoStack.push_back(std::move(e));
        if (rigUndoStack.size() > 48) rigUndoStack.erase(rigUndoStack.begin());
        rigRedoStack.clear();
    }

    bool CanRigUndo() const noexcept { return active && !rigUndoStack.empty(); }
    bool CanRigRedo() const noexcept { return active && !rigRedoStack.empty(); }

    // Helper to set/blend a single vertex's weight for targetBone and keep all 4 weights normalized to 1.0
    static void SetVertexBoneWeight(SkinVertexWeights& vw, u16 targetBone, f32 newWeight) noexcept {
        newWeight = std::clamp(newWeight, 0.0f, 1.0f);
        int slot = -1;
        for (int k = 0; k < 4; ++k) {
            if (vw.boneIndices[k] == targetBone) { slot = k; break; }
        }
        if (slot < 0) {
            if (newWeight <= 1e-4f) return;
            int minSlot = 0;
            for (int k = 1; k < 4; ++k) {
                if (vw.boneWeights[k] < vw.boneWeights[minSlot]) minSlot = k;
            }
            slot = minSlot;
            vw.boneIndices[slot] = targetBone;
        }
        vw.boneWeights[slot] = newWeight;

        f32 otherSum = 0.0f;
        for (int k = 0; k < 4; ++k) {
            if (k != slot) otherSum += std::max(0.0f, vw.boneWeights[k]);
        }
        const f32 remain = std::max(0.0f, 1.0f - newWeight);
        if (otherSum > 1e-5f) {
            const f32 scale = remain / otherSum;
            for (int k = 0; k < 4; ++k) {
                if (k != slot) vw.boneWeights[k] *= scale;
            }
        } else if (remain > 1e-4f) {
            // Assign remaining weight to parent/hips bone 0 so vertex never collapses to origin
            int fallbackSlot = (slot == 0) ? 1 : 0;
            vw.boneIndices[fallbackSlot] = 0;
            vw.boneWeights[fallbackSlot] = remain;
        }
    }

    static f32 GetVertexBoneWeight(const SkinVertexWeights& vw, u16 targetBone) noexcept {
        f32 sum = 0.0f;
        for (int k = 0; k < 4; ++k) {
            if (vw.boneIndices[k] == targetBone) sum += vw.boneWeights[k];
        }
        return std::clamp(sum, 0.0f, 1.0f);
    }

    int FindMirrorBoneIndex(int boneIdx) const noexcept {
        if (boneIdx < 0 || static_cast<size_t>(boneIdx) >= skeleton.bones.size()) return -1;
        const std::string& n = skeleton.bones[static_cast<size_t>(boneIdx)].name;
        std::string mirrorName;
        if (n.rfind("Left", 0) == 0)       mirrorName = "Right" + n.substr(4);
        else if (n.rfind("Right", 0) == 0) mirrorName = "Left" + n.substr(5);
        else return boneIdx;
        for (size_t i = 0; i < skeleton.bones.size(); ++i) {
            if (skeleton.bones[i].name == mirrorName) return static_cast<int>(i);
        }
        return -1;
    }
};

} // namespace StrataEngine::Animation
