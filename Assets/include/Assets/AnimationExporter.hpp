#pragma once

#include "Animation/StrataAnimClip.hpp"
#include "Animation/StrataAutoRigger.hpp"
#include "Animation/StrataSkeleton.hpp"
#include "Core/Types.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace StrataEngine::Assets {

class AnimationExporter {
public:
    // Convert Euler XYZ (radians, matching Mat4::RotationEuler) to unit Quaternion (x, y, z, w) for glTF 2.0
    static std::array<f32, 4> EulerToQuat(const Vec3& eulerRad) noexcept {
        const f32 cx = std::cos(eulerRad.x * 0.5f), sx = std::sin(eulerRad.x * 0.5f);
        const f32 cy = std::cos(eulerRad.y * 0.5f), sy = std::sin(eulerRad.y * 0.5f);
        const f32 cz = std::cos(eulerRad.z * 0.5f), sz = std::sin(eulerRad.z * 0.5f);
        // Matches Mat4::RotationEuler (Ry * Rx * Rz or ZYX)
        const f32 qw = cy * cx * cz + sy * sx * sz;
        const f32 qx = cy * sx * cz + sy * cx * sz;
        const f32 qy = sy * cx * cz - cy * sx * sz;
        const f32 qz = cy * cx * sz - sy * sx * cz;
        const f32 len = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
        if (len < 1e-6f) return { 0.0f, 0.0f, 0.0f, 1.0f };
        const f32 inv = 1.0f / len;
        return { qx * inv, qy * inv, qz * inv, qw * inv };
    }

    // Export skeletal animation (+ optional rigged mesh with skin weights!) to binary glTF 2.0 (.glb).
    // Opens natively in Blender, Unreal Engine 5, Unity, Godot, and WebGPU!
    static bool ExportGlb(
        const std::string& outPath,
        const Animation::StrataAnimClip& clip,
        const Animation::SkeletonAsset& skeleton,
        const std::vector<Vec3>* bindVertsWS = nullptr,
        const std::vector<Vec2>* uvs = nullptr,
        const std::vector<u32>* indices = nullptr,
        const std::vector<Animation::SkinVertexWeights>* weights = nullptr,
        bool includeMesh = true)
    {
        if (skeleton.bones.empty()) return false;

        std::vector<u8> bin;
        auto alignBin = [&]() {
            while ((bin.size() & 3u) != 0u) bin.push_back(0u);
        };
        auto appendBytes = [&](const void* data, size_t byteLen) -> u32 {
            alignBin();
            const u32 offset = static_cast<u32>(bin.size());
            const auto* p = static_cast<const u8*>(data);
            bin.insert(bin.end(), p, p + byteLen);
            return offset;
        };

        nlohmann::json gltf;
        gltf["asset"] = { {"version", "2.0"}, {"generator", "StrataEngine AnimationExporter"} };
        gltf["scene"] = 0;

        auto& jNodes       = gltf["nodes"]       = nlohmann::json::array();
        auto& jBufferViews = gltf["bufferViews"] = nlohmann::json::array();
        auto& jAccessors   = gltf["accessors"]   = nlohmann::json::array();

        auto addBufferView = [&](u32 byteOffset, u32 byteLength, int target = 0) -> int {
            nlohmann::json bv = {
                {"buffer", 0},
                {"byteOffset", byteOffset},
                {"byteLength", byteLength}
            };
            if (target != 0) bv["target"] = target;
            jBufferViews.push_back(std::move(bv));
            return static_cast<int>(jBufferViews.size()) - 1;
        };

        auto addAccessor = [&](int bvIdx, int compType, u32 count, const char* typeStr,
                               const nlohmann::json* minArr = nullptr,
                               const nlohmann::json* maxArr = nullptr) -> int {
            nlohmann::json acc = {
                {"bufferView", bvIdx},
                {"componentType", compType},
                {"count", count},
                {"type", typeStr}
            };
            if (minArr) acc["min"] = *minArr;
            if (maxArr) acc["max"] = *maxArr;
            jAccessors.push_back(std::move(acc));
            return static_cast<int>(jAccessors.size()) - 1;
        };

        const size_t boneCount = skeleton.bones.size();
        const auto bindWorldPos = skeleton.ComputeWorldPositions(Vec3::Zero());

        // 1. Create skeleton joint nodes (0 .. boneCount-1)
        std::vector<std::vector<int>> children(boneCount);
        int rootBoneNode = 0;
        for (size_t i = 0; i < boneCount; ++i) {
            const i32 p = skeleton.bones[i].parentIndex;
            if (p >= 0 && static_cast<size_t>(p) < boneCount) {
                children[static_cast<size_t>(p)].push_back(static_cast<int>(i));
            } else {
                rootBoneNode = static_cast<int>(i);
            }
        }
        for (size_t i = 0; i < boneCount; ++i) {
            const auto& b = skeleton.bones[i];
            nlohmann::json jn;
            jn["name"]        = b.name;
            jn["translation"] = { b.bindPos.x, b.bindPos.y, b.bindPos.z };
            jn["rotation"]    = { 0.0f, 0.0f, 0.0f, 1.0f };
            jn["scale"]       = { 1.0f, 1.0f, 1.0f };
            if (!children[i].empty()) jn["children"] = children[i];
            jNodes.push_back(std::move(jn));
        }

        std::vector<int> sceneRootNodes = { rootBoneNode };

        // 2. Optional rigged mesh + skin (JOINTS_0, WEIGHTS_0, inverseBindMatrices)
        const bool hasMesh = includeMesh && bindVertsWS && indices && weights &&
                             !bindVertsWS->empty() && indices->size() >= 3u &&
                             weights->size() == bindVertsWS->size();
        if (hasMesh) {
            const size_t vCount = bindVertsWS->size();
            Vec3 pMin = (*bindVertsWS)[0], pMax = (*bindVertsWS)[0];
            std::vector<f32> posBuf(vCount * 3u);
            std::vector<f32> normBuf(vCount * 3u, 0.0f);
            std::vector<f32> uvBuf(vCount * 2u, 0.0f);
            std::vector<u16> jointBuf(vCount * 4u, 0u);
            std::vector<f32> weightBuf(vCount * 4u, 0.0f);

            for (size_t i = 0; i < vCount; ++i) {
                const Vec3& p = (*bindVertsWS)[i];
                pMin.x = std::min(pMin.x, p.x); pMin.y = std::min(pMin.y, p.y); pMin.z = std::min(pMin.z, p.z);
                pMax.x = std::max(pMax.x, p.x); pMax.y = std::max(pMax.y, p.y); pMax.z = std::max(pMax.z, p.z);
                posBuf[i * 3u + 0u] = p.x; posBuf[i * 3u + 1u] = p.y; posBuf[i * 3u + 2u] = p.z;
                if (uvs && i < uvs->size()) {
                    uvBuf[i * 2u + 0u] = (*uvs)[i].x;
                    uvBuf[i * 2u + 1u] = (*uvs)[i].y;
                }
                const auto& vw = (*weights)[i];
                for (int k = 0; k < 4; ++k) {
                    jointBuf[i * 4u + k]  = std::min<u16>(vw.boneIndices[k], static_cast<u16>(boneCount - 1u));
                    weightBuf[i * 4u + k] = vw.boneWeights[k];
                }
            }
            // Compute smooth vertex normals
            const size_t triCount = indices->size() / 3u;
            for (size_t t = 0; t < triCount; ++t) {
                const u32 i0 = (*indices)[t * 3u + 0u];
                const u32 i1 = (*indices)[t * 3u + 1u];
                const u32 i2 = (*indices)[t * 3u + 2u];
                if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
                const Vec3 fn = ((*bindVertsWS)[i1] - (*bindVertsWS)[i0]).Cross((*bindVertsWS)[i2] - (*bindVertsWS)[i0]);
                for (u32 vi : { i0, i1, i2 }) {
                    normBuf[vi * 3u + 0u] += fn.x;
                    normBuf[vi * 3u + 1u] += fn.y;
                    normBuf[vi * 3u + 2u] += fn.z;
                }
            }
            for (size_t i = 0; i < vCount; ++i) {
                Vec3 n(normBuf[i * 3u + 0u], normBuf[i * 3u + 1u], normBuf[i * 3u + 2u]);
                const f32 len = n.Length();
                if (len > 1e-5f) n = n * (1.0f / len); else n = Vec3::Up();
                normBuf[i * 3u + 0u] = n.x; normBuf[i * 3u + 1u] = n.y; normBuf[i * 3u + 2u] = n.z;
            }

            const u32 posOff = appendBytes(posBuf.data(), posBuf.size() * sizeof(f32));
            const u32 nrmOff = appendBytes(normBuf.data(), normBuf.size() * sizeof(f32));
            const u32 uvOff  = appendBytes(uvBuf.data(), uvBuf.size() * sizeof(f32));
            const u32 jntOff = appendBytes(jointBuf.data(), jointBuf.size() * sizeof(u16));
            const u32 wgtOff = appendBytes(weightBuf.data(), weightBuf.size() * sizeof(f32));
            const u32 idxOff = appendBytes(indices->data(), indices->size() * sizeof(u32));

            const nlohmann::json jMin = { pMin.x, pMin.y, pMin.z };
            const nlohmann::json jMax = { pMax.x, pMax.y, pMax.z };
            const int accPos = addAccessor(addBufferView(posOff, static_cast<u32>(posBuf.size() * sizeof(f32)), 34962), 5126, static_cast<u32>(vCount), "VEC3", &jMin, &jMax);
            const int accNrm = addAccessor(addBufferView(nrmOff, static_cast<u32>(normBuf.size() * sizeof(f32)), 34962), 5126, static_cast<u32>(vCount), "VEC3");
            const int accUv  = addAccessor(addBufferView(uvOff,  static_cast<u32>(uvBuf.size() * sizeof(f32)), 34962), 5126, static_cast<u32>(vCount), "VEC2");
            const int accJnt = addAccessor(addBufferView(jntOff, static_cast<u32>(jointBuf.size() * sizeof(u16)), 34962), 5123, static_cast<u32>(vCount), "VEC4");
            const int accWgt = addAccessor(addBufferView(wgtOff, static_cast<u32>(weightBuf.size() * sizeof(f32)), 34962), 5126, static_cast<u32>(vCount), "VEC4");
            const int accIdx = addAccessor(addBufferView(idxOff, static_cast<u32>(indices->size() * sizeof(u32)), 34963), 5125, static_cast<u32>(indices->size()), "SCALAR");

            // Inverse Bind Matrices (column-major 4x4: Translation(-bindWorldPos[b]))
            std::vector<f32> ibmBuf(boneCount * 16u, 0.0f);
            std::vector<int> jointIndices(boneCount);
            for (size_t i = 0; i < boneCount; ++i) {
                jointIndices[i] = static_cast<int>(i);
                const Mat4 ibm = Mat4::Translation(bindWorldPos[i] * -1.0f);
                std::memcpy(&ibmBuf[i * 16u], ibm.m, 16u * sizeof(f32));
            }
            const u32 ibmOff = appendBytes(ibmBuf.data(), ibmBuf.size() * sizeof(f32));
            const int accIbm = addAccessor(addBufferView(ibmOff, static_cast<u32>(ibmBuf.size() * sizeof(f32))), 5126, static_cast<u32>(boneCount), "MAT4");

            gltf["meshes"] = nlohmann::json::array({
                {
                    {"name", skeleton.name + "_Mesh"},
                    {"primitives", nlohmann::json::array({
                        {
                            {"attributes", {
                                {"POSITION",   accPos},
                                {"NORMAL",     accNrm},
                                {"TEXCOORD_0", accUv},
                                {"JOINTS_0",   accJnt},
                                {"WEIGHTS_0",  accWgt}
                            }},
                            {"indices", accIdx}
                        }
                    })}
                }
            });
            gltf["skins"] = nlohmann::json::array({
                {
                    {"name", skeleton.name + "_Skin"},
                    {"inverseBindMatrices", accIbm},
                    {"skeleton", rootBoneNode},
                    {"joints", jointIndices}
                }
            });

            const int meshNodeIdx = static_cast<int>(jNodes.size());
            jNodes.push_back({
                {"name", skeleton.name + "_RiggedMesh"},
                {"mesh", 0},
                {"skin", 0}
            });
            sceneRootNodes.push_back(meshNodeIdx);
        }

        gltf["scenes"] = nlohmann::json::array({ {{"name", "StrataScene"}, {"nodes", sceneRootNodes}} });

        // 3. Bake F-Curve animation cleanly at clip.fps into glTF 2.0 samplers & channels
        const f32 safeFps = std::clamp(clip.fps, 10.0f, 120.0f);
        const f32 safeDur = std::max(0.05f, clip.duration);
        const u32 sampleCount = std::max<u32>(2u, static_cast<u32>(std::ceil(safeDur * safeFps)) + 1u);

        std::vector<f32> times(sampleCount);
        for (u32 s = 0; s < sampleCount; ++s) {
            times[s] = std::min(safeDur, (static_cast<f32>(s) / static_cast<f32>(sampleCount - 1u)) * safeDur);
        }
        const u32 timeOff = appendBytes(times.data(), times.size() * sizeof(f32));
        const nlohmann::json jTMin = { times.front() };
        const nlohmann::json jTMax = { times.back() };
        const int accTimes = addAccessor(addBufferView(timeOff, static_cast<u32>(times.size() * sizeof(f32))), 5126, sampleCount, "SCALAR", &jTMin, &jTMax);

        nlohmann::json jSamplers = nlohmann::json::array();
        nlohmann::json jChannels = nlohmann::json::array();

        for (size_t b = 0; b < boneCount; ++b) {
            const auto& bone = skeleton.bones[b];
            const auto* track = clip.FindTrackByBone(bone.name);
            if (!track) continue;

            std::vector<f32> transData(sampleCount * 3u);
            std::vector<f32> rotData(sampleCount * 4u);
            std::vector<f32> scaleData(sampleCount * 3u);

            for (u32 s = 0; s < sampleCount; ++s) {
                Vec3 pos = bone.bindPos;
                Vec3 rot = Vec3::Zero();
                Vec3 scl = Vec3(1.0f, 1.0f, 1.0f);
                track->EvaluateTransform(times[s], pos, rot, scl);
                const auto q = EulerToQuat(rot);

                transData[s * 3u + 0u] = pos.x; transData[s * 3u + 1u] = pos.y; transData[s * 3u + 2u] = pos.z;
                rotData[s * 4u + 0u]   = q[0];  rotData[s * 4u + 1u]   = q[1];  rotData[s * 4u + 2u] = q[2]; rotData[s * 4u + 3u] = q[3];
                scaleData[s * 3u + 0u] = scl.x; scaleData[s * 3u + 1u] = scl.y; scaleData[s * 3u + 2u] = scl.z;
            }

            const u32 tOff = appendBytes(transData.data(), transData.size() * sizeof(f32));
            const u32 rOff = appendBytes(rotData.data(),   rotData.size() * sizeof(f32));
            const u32 sOff = appendBytes(scaleData.data(), scaleData.size() * sizeof(f32));

            const int accT = addAccessor(addBufferView(tOff, static_cast<u32>(transData.size() * sizeof(f32))), 5126, sampleCount, "VEC3");
            const int accR = addAccessor(addBufferView(rOff, static_cast<u32>(rotData.size() * sizeof(f32))),   5126, sampleCount, "VEC4");
            const int accS = addAccessor(addBufferView(sOff, static_cast<u32>(scaleData.size() * sizeof(f32))), 5126, sampleCount, "VEC3");

            auto pushChan = [&](int outAcc, const char* pathStr) {
                const int smpIdx = static_cast<int>(jSamplers.size());
                jSamplers.push_back({ {"input", accTimes}, {"interpolation", "LINEAR"}, {"output", outAcc} });
                jChannels.push_back({ {"sampler", smpIdx}, {"target", { {"node", static_cast<int>(b)}, {"path", pathStr} }} });
            };
            pushChan(accT, "translation");
            pushChan(accR, "rotation");
            pushChan(accS, "scale");
        }

        if (!jChannels.empty()) {
            gltf["animations"] = nlohmann::json::array({
                {
                    {"name", clip.name.empty() ? "StrataAnim" : clip.name},
                    {"samplers", std::move(jSamplers)},
                    {"channels", std::move(jChannels)}
                }
            });
        }

        alignBin();
        gltf["buffers"] = nlohmann::json::array({ {{"byteLength", static_cast<u32>(bin.size())}} });

        std::string jsonStr = gltf.dump();
        while ((jsonStr.size() & 3u) != 0u) jsonStr.push_back(' ');

        const u32 jsonLen  = static_cast<u32>(jsonStr.size());
        const u32 binLen   = static_cast<u32>(bin.size());
        const u32 totalLen = 12u + 8u + jsonLen + 8u + binLen;

        std::ofstream out(outPath, std::ios::binary);
        if (!out.is_open()) return false;

        const u32 header[3]     = { 0x46546C67u, 2u, totalLen }; // "glTF", v2
        const u32 jsonChunk[2]  = { jsonLen, 0x4E4F534Au };      // "JSON"
        const u32 binChunk[2]   = { binLen,  0x004E4942u };      // "BIN\0"
        out.write(reinterpret_cast<const char*>(header), sizeof(header));
        out.write(reinterpret_cast<const char*>(jsonChunk), sizeof(jsonChunk));
        out.write(jsonStr.data(), jsonStr.size());
        out.write(reinterpret_cast<const char*>(binChunk), sizeof(binChunk));
        if (binLen > 0) out.write(reinterpret_cast<const char*>(bin.data()), bin.size());
        return out.good();
    }

    // Export skeletal animation to FBX 7.4 ASCII (.fbx) — opens natively in Unreal Engine 5, Maya, and Unity!
    static bool ExportFbxAscii(
        const std::string& outPath,
        const Animation::StrataAnimClip& clip,
        const Animation::SkeletonAsset& skeleton)
    {
        if (skeleton.bones.empty()) return false;
        std::ofstream f(outPath);
        if (!f.is_open()) return false;

        constexpr int64_t kFbxTickPerSec = 46186158000LL;
        const f32 safeFps = std::clamp(clip.fps, 10.0f, 120.0f);
        const f32 safeDur = std::max(0.05f, clip.duration);
        const u32 sampleCount = std::max<u32>(2u, static_cast<u32>(std::ceil(safeDur * safeFps)) + 1u);
        const int64_t stopTick = static_cast<int64_t>(safeDur * static_cast<double>(kFbxTickPerSec));

        f << "; FBX 7.4.0 project file\n";
        f << "; Exported by StrataEngine AnimationExporter\n\n";
        f << "FBXHeaderExtension:  {\n"
          << "    FBXHeaderVersion: 1003\n"
          << "    FBXVersion: 7400\n"
          << "    Creator: \"StrataEngine\"\n"
          << "}\n\n";
        f << "GlobalSettings:  {\n"
          << "    Version: 1000\n"
          << "    Properties70:  {\n"
          << "        P: \"UpAxis\", \"int\", \"Integer\", \"\",1\n"
          << "        P: \"UpAxisSign\", \"int\", \"Integer\", \"\",1\n"
          << "        P: \"FrontAxis\", \"int\", \"Integer\", \"\",2\n"
          << "        P: \"FrontAxisSign\", \"int\", \"Integer\", \"\",1\n"
          << "        P: \"CoordAxis\", \"int\", \"Integer\", \"\",0\n"
          << "        P: \"CoordAxisSign\", \"int\", \"Integer\", \"\",1\n"
          << "        P: \"UnitScaleFactor\", \"double\", \"Number\", \"\",100\n"
          << "        P: \"CustomFrameRate\", \"double\", \"Number\", \"\"," << safeFps << "\n"
          << "    }\n"
          << "}\n\n";

        const int64_t kStackId   = 1000001;
        const int64_t kLayerId   = 1000002;
        const int64_t kBoneBase  = 2000000;
        const int64_t kAttrBase  = 3000000;
        const int64_t kCurveBase = 4000000;

        f << "Objects:  {\n";
        for (size_t i = 0; i < skeleton.bones.size(); ++i) {
            const auto& b = skeleton.bones[i];
            f << "    NodeAttribute: " << (kAttrBase + i) << ", \"NodeAttribute::" << b.name << "\", \"LimbNode\" {\n"
              << "        TypeFlags: \"Skeleton\"\n"
              << "    }\n";
            f << "    Model: " << (kBoneBase + i) << ", \"Model::" << b.name << "\", \"LimbNode\" {\n"
              << "        Version: 232\n"
              << "        Properties70:  {\n"
              << "            P: \"Lcl Translation\", \"Lcl Translation\", \"\", \"A\"," << b.bindPos.x << "," << b.bindPos.y << "," << b.bindPos.z << "\n"
              << "            P: \"Lcl Rotation\", \"Lcl Rotation\", \"\", \"A\",0,0,0\n"
              << "            P: \"Lcl Scaling\", \"Lcl Scaling\", \"\", \"A\",1,1,1\n"
              << "        }\n"
              << "    }\n";
        }

        f << "    AnimationStack: " << kStackId << ", \"AnimStack::" << (clip.name.empty() ? "StrataAnim" : clip.name) << "\", \"\" {\n"
          << "        Properties70:  {\n"
          << "            P: \"LocalStop\", \"KTime\", \"Time\", \"\"," << stopTick << "\n"
          << "            P: \"ReferenceStop\", \"KTime\", \"Time\", \"\"," << stopTick << "\n"
          << "        }\n"
          << "    }\n";
        f << "    AnimationLayer: " << kLayerId << ", \"AnimLayer::BaseLayer\", \"\" {\n"
          << "    }\n";

        struct FbxConn { int64_t src; int64_t dst; std::string prop; };
        std::vector<FbxConn> conns;
        conns.push_back({ kLayerId, kStackId, "" });

        int64_t nextCid = kCurveBase;
        for (size_t i = 0; i < skeleton.bones.size(); ++i) {
            const auto& b = skeleton.bones[i];
            const int64_t boneId = kBoneBase + static_cast<int64_t>(i);
            conns.push_back({ kAttrBase + static_cast<int64_t>(i), boneId, "" });
            if (b.parentIndex >= 0 && static_cast<size_t>(b.parentIndex) < skeleton.bones.size()) {
                conns.push_back({ boneId, kBoneBase + b.parentIndex, "" });
            } else {
                conns.push_back({ boneId, 0, "" });
            }

            const auto* track = clip.FindTrackByBone(b.name);
            if (!track) continue;

            std::vector<int64_t> ticks(sampleCount);
            std::array<std::vector<f32>, 9> vals;
            for (auto& v : vals) v.resize(sampleCount);

            for (u32 s = 0; s < sampleCount; ++s) {
                const f32 t = std::min(safeDur, (static_cast<f32>(s) / static_cast<f32>(sampleCount - 1u)) * safeDur);
                ticks[s] = static_cast<int64_t>(t * static_cast<double>(kFbxTickPerSec));
                Vec3 pos = b.bindPos, rot = Vec3::Zero(), scl = Vec3(1.0f, 1.0f, 1.0f);
                track->EvaluateTransform(t, pos, rot, scl);
                vals[0][s] = pos.x; vals[1][s] = pos.y; vals[2][s] = pos.z;
                vals[3][s] = RadToDeg(rot.x); vals[4][s] = RadToDeg(rot.y); vals[5][s] = RadToDeg(rot.z);
                vals[6][s] = scl.x; vals[7][s] = scl.y; vals[8][s] = scl.z;
            }

            auto writeTriple = [&](const char* nodeLabel, const char* propName, int baseCh) {
                const int64_t cnId = nextCid++;
                f << "    AnimationCurveNode: " << cnId << ", \"AnimCurveNode::" << nodeLabel << "\", \"\" {\n"
                  << "        Properties70:  {\n"
                  << "            P: \"d|X\", \"Number\", \"\", \"A\"," << vals[baseCh + 0][0] << "\n"
                  << "            P: \"d|Y\", \"Number\", \"\", \"A\"," << vals[baseCh + 1][0] << "\n"
                  << "            P: \"d|Z\", \"Number\", \"\", \"A\"," << vals[baseCh + 2][0] << "\n"
                  << "        }\n"
                  << "    }\n";
                conns.push_back({ cnId, kLayerId, "" });
                conns.push_back({ cnId, boneId, propName });

                const char* axes[3] = { "d|X", "d|Y", "d|Z" };
                for (int a = 0; a < 3; ++a) {
                    const int64_t cId = nextCid++;
                    f << "    AnimationCurve: " << cId << ", \"AnimCurve::\", \"\" {\n"
                      << "        Default: " << vals[baseCh + a][0] << "\n"
                      << "        KeyVer: 4008\n"
                      << "        KeyTime: *" << sampleCount << " {\n            a: ";
                    for (u32 s = 0; s < sampleCount; ++s) { if (s) f << ","; f << ticks[s]; }
                    f << "\n        }\n"
                      << "        KeyValueFloat: *" << sampleCount << " {\n            a: ";
                    for (u32 s = 0; s < sampleCount; ++s) { if (s) f << ","; f << vals[baseCh + a][s]; }
                    f << "\n        }\n"
                      << "    }\n";
                    conns.push_back({ cId, cnId, axes[a] });
                }
            };

            writeTriple("T", "Lcl Translation", 0);
            writeTriple("R", "Lcl Rotation", 3);
            writeTriple("S", "Lcl Scaling", 6);
        }
        f << "}\n\n";

        f << "Connections:  {\n";
        for (const auto& c : conns) {
            if (c.prop.empty()) {
                f << "    C: \"OO\"," << c.src << "," << c.dst << "\n";
            } else {
                f << "    C: \"OP\"," << c.src << "," << c.dst << ", \"" << c.prop << "\"\n";
            }
        }
        f << "}\n";
        return f.good();
    }
};

} // namespace StrataEngine::Assets
