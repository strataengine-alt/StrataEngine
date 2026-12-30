#pragma once

#include "Animation/StrataAnimClip.hpp"
#include "Animation/StrataSkeleton.hpp"
#include "Core/Types.hpp"
#include <nlohmann/json.hpp>

#ifdef STRATA_HAS_UFBX
#include <ufbx.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Assets {

struct RetargetReport {
    bool        success     = false;
    u32         mappedBones = 0;
    u32         frameCount  = 0;
    f32         durationSec = 0.0f;
    std::string message;
};

// One-Euro Filter (Casiez, Roussel, Vogel — ACM CHI 2012):
// Adaptive low-pass filter that eliminates video mocap jitter when still, with near-zero lag during fast motion!
struct OneEuroFilter1D {
    f32 minCutoff = 1.2f;
    f32 beta      = 0.08f;
    f32 dCutoff   = 1.0f;
    bool hasPrev  = false;
    f32 prevX     = 0.0f;
    f32 prevDx    = 0.0f;

    static f32 Alpha(f32 cutoff, f32 dt) noexcept {
        const f32 tau = 1.0f / (6.2831853f * std::max(0.001f, cutoff));
        return 1.0f / (1.0f + tau / std::max(1e-5f, dt));
    }

    f32 Filter(f32 x, f32 dt) noexcept {
        if (!hasPrev) {
            hasPrev = true;
            prevX   = x;
            prevDx  = 0.0f;
            return x;
        }
        const f32 safeDt = std::max(1e-4f, dt);
        const f32 dx  = (x - prevX) / safeDt;
        const f32 aD  = Alpha(dCutoff, safeDt);
        const f32 edx = aD * dx + (1.0f - aD) * prevDx;
        const f32 cutoff = minCutoff + beta * std::abs(edx);
        const f32 aX  = Alpha(cutoff, safeDt);
        const f32 filtered = aX * x + (1.0f - aX) * prevX;
        prevX  = filtered;
        prevDx = edx;
        return filtered;
    }
};

// Procedural locomotion & style parameters extracted automatically from a video/mocap animation clip
struct ProceduralGaitMetrics {
    f32 strideFrequencyHz = 1.6f;
    f32 hipBobAmplitude   = 0.04f;
    f32 armSwingAmplitude = 0.45f;
    f32 legSwingAmplitude = 0.50f;
    f32 spineLeanAvgRad   = 0.05f;
    bool valid            = false;
};

class StrataRetargeter {
public:
    struct Quat {
        f32 x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;

        Quat Normalized() const noexcept {
            const f32 l = std::sqrt(x * x + y * y + z * z + w * w);
            if (l < 1e-6f) return { 0.0f, 0.0f, 0.0f, 1.0f };
            const f32 inv = 1.0f / l;
            return { x * inv, y * inv, z * inv, w * inv };
        }
        Quat Conjugated() const noexcept { return { -x, -y, -z, w }; }
        Quat operator*(const Quat& o) const noexcept {
            return {
                w * o.x + x * o.w + y * o.z - z * o.y,
                w * o.y - x * o.z + y * o.w + z * o.x,
                w * o.z + x * o.y - y * o.x + z * o.w,
                w * o.w - x * o.x - y * o.y - z * o.z
            };
        }
        static Quat Slerp(Quat a, Quat b, f32 t) noexcept {
            a = a.Normalized();
            b = b.Normalized();
            f32 dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
            if (dot < 0.0f) {
                dot = -dot;
                b = { -b.x, -b.y, -b.z, -b.w };
            }
            if (dot > 0.9995f) {
                return Quat{
                    a.x + (b.x - a.x) * t,
                    a.y + (b.y - a.y) * t,
                    a.z + (b.z - a.z) * t,
                    a.w + (b.w - a.w) * t
                }.Normalized();
            }
            const f32 theta0 = std::acos(std::clamp(dot, -1.0f, 1.0f));
            const f32 sin0   = std::sin(theta0);
            const f32 s0     = std::sin((1.0f - t) * theta0) / sin0;
            const f32 s1     = std::sin(t * theta0) / sin0;
            return Quat{
                a.x * s0 + b.x * s1,
                a.y * s0 + b.y * s1,
                a.z * s0 + b.z * s1,
                a.w * s0 + b.w * s1
            }.Normalized();
        }
    };

    static Quat QuatFromAxisAngle(const Vec3& axis, f32 rad) noexcept {
        const f32 h = rad * 0.5f;
        const f32 s = std::sin(h);
        const Vec3 a = axis.Normalized();
        return Quat{ a.x * s, a.y * s, a.z * s, std::cos(h) }.Normalized();
    }

    // Shortest-arc unit quaternion rotating unit vector 'fromDir' onto 'toDir'
    static Quat QuatFromTo(Vec3 fromDir, Vec3 toDir) noexcept {
        if (fromDir.Length() < 1e-5f || toDir.Length() < 1e-5f) return Quat{};
        fromDir = fromDir.Normalized();
        toDir   = toDir.Normalized();
        const f32 d = std::clamp(fromDir.Dot(toDir), -1.0f, 1.0f);
        if (d > 0.9999f) return Quat{};
        if (d < -0.9999f) {
            Vec3 ortho = std::abs(fromDir.x) < 0.8f ? Vec3(1.0f, 0.0f, 0.0f) : Vec3(0.0f, 1.0f, 0.0f);
            return QuatFromAxisAngle(fromDir.Cross(ortho).Normalized(), 3.14159265f);
        }
        const Vec3 c = fromDir.Cross(toDir);
        const f32  w = 1.0f + d;
        return Quat{ c.x, c.y, c.z, w }.Normalized();
    }

    // Convert Euler XYZ (radians) matching Mat4::RotationEuler = Rz(z)*Ry(y)*Rx(x) -> unit quaternion
    static Quat QuatFromEulerZYX(const Vec3& e) noexcept {
        const Quat qx = QuatFromAxisAngle(Vec3(1.0f, 0.0f, 0.0f), e.x);
        const Quat qy = QuatFromAxisAngle(Vec3(0.0f, 1.0f, 0.0f), e.y);
        const Quat qz = QuatFromAxisAngle(Vec3(0.0f, 0.0f, 1.0f), e.z);
        return (qz * qy * qx).Normalized();
    }

    // Compute per-bone rest-pose alignment quaternions Q_align[b] = QuatFromTo(tgtRestDir, srcRestDir)
    // so T-Pose source animations map cleanly onto A-Pose targets (and vice-versa) without crossed arms!
    static std::vector<Quat> ComputeLimbRestAlignments(
        const Animation::SkeletonAsset& targetSkeleton,
        const std::vector<Vec3>& tgtBindWorld,
        const std::vector<i32>& boneToSrcNode,
        const std::vector<Vec3>& srcRestWPos,
        const Quat& srcYawCorrection = Quat{}) noexcept
    {
        const size_t tBoneCount = targetSkeleton.bones.size();
        std::vector<Quat> alignQ(tBoneCount, Quat{});

        auto rotateV = [](const Quat& q, const Vec3& v) -> Vec3 {
            const Vec3 u(q.x, q.y, q.z);
            const Vec3 t = u.Cross(v) * 2.0f;
            return v + t * q.w + u.Cross(t);
        };

        auto findChildRole = [](Animation::HumanoidRole r) -> Animation::HumanoidRole {
            using R = Animation::HumanoidRole;
            switch (r) {
                case R::LeftUpperArm:  return R::LeftLowerArm;
                case R::LeftLowerArm:  return R::LeftHand;
                case R::RightUpperArm: return R::RightLowerArm;
                case R::RightLowerArm: return R::RightHand;
                case R::LeftUpperLeg:  return R::LeftLowerLeg;
                case R::LeftLowerLeg:  return R::LeftFoot;
                case R::RightUpperLeg: return R::RightLowerLeg;
                case R::RightLowerLeg: return R::RightFoot;
                default:               return R::None;
            }
        };

        std::unordered_map<int, size_t> roleToTgtIdx;
        for (size_t b = 0; b < tBoneCount; ++b) {
            roleToTgtIdx[static_cast<int>(targetSkeleton.bones[b].role)] = b;
        }

        for (size_t b = 0; b < tBoneCount; ++b) {
            const auto childRole = findChildRole(targetSkeleton.bones[b].role);
            if (childRole == Animation::HumanoidRole::None) continue;
            auto itC = roleToTgtIdx.find(static_cast<int>(childRole));
            if (itC == roleToTgtIdx.end()) continue;
            const size_t c = itC->second;
            const i32 sB = boneToSrcNode[b];
            const i32 sC = boneToSrcNode[c];
            if (sB < 0 || sC < 0) continue;
            if (static_cast<size_t>(sB) >= srcRestWPos.size() || static_cast<size_t>(sC) >= srcRestWPos.size()) continue;
            if (b >= tgtBindWorld.size() || c >= tgtBindWorld.size()) continue;

            const Vec3 tgtVec = tgtBindWorld[c] - tgtBindWorld[b];
            const Vec3 srcVec = rotateV(srcYawCorrection, srcRestWPos[static_cast<size_t>(sC)] - srcRestWPos[static_cast<size_t>(sB)]);
            if (tgtVec.Length() < 1e-4f || srcVec.Length() < 1e-4f) continue;

            const Vec3 tgtDir = tgtVec.Normalized();
            const Vec3 srcDir = srcVec.Normalized();
            // Guard against extreme/broken source rigs (>110 deg) while cleanly handling T-Pose <-> A-Pose (30-60 deg)
            if (tgtDir.Dot(srcDir) > -0.35f) {
                alignQ[b] = QuatFromTo(tgtDir, srcDir);
            }
        }

        // Propagate forearm alignment to hands so wrists stay straight relative to forearm
        auto copyAlign = [&](Animation::HumanoidRole fromR, Animation::HumanoidRole toR) {
            auto itF = roleToTgtIdx.find(static_cast<int>(fromR));
            auto itT = roleToTgtIdx.find(static_cast<int>(toR));
            if (itF != roleToTgtIdx.end() && itT != roleToTgtIdx.end()) {
                alignQ[itT->second] = alignQ[itF->second];
            }
        };
        copyAlign(Animation::HumanoidRole::LeftLowerArm,  Animation::HumanoidRole::LeftHand);
        copyAlign(Animation::HumanoidRole::RightLowerArm, Animation::HumanoidRole::RightHand);
        return alignQ;
    }

    // Apply an additive local Euler offset (degrees) to a specific track across all keyframes of a clip
    static void ApplyAdditiveRotationOffsetToTrack(Animation::AnimTrack& track, const Vec3& offsetDeg) noexcept {
        const Vec3 offsetRad(DegToRad(offsetDeg.x), DegToRad(offsetDeg.y), DegToRad(offsetDeg.z));
        if (offsetRad.Length() < 1e-5f) return;
        const Quat qOff = QuatFromEulerZYX(offsetRad);

        auto times = track.GatherUniqueKeyTimes();
        if (times.empty()) return;

        std::vector<Vec3> newRots;
        newRots.reserve(times.size());
        for (f32 t : times) {
            Vec3 pos = Vec3::Zero(), rot = Vec3::Zero(), scl(1.0f, 1.0f, 1.0f);
            track.EvaluateTransform(t, pos, rot, scl);
            const Quat qCur = QuatFromEulerZYX(rot);
            const Quat qNew = (qCur * qOff).Normalized();
            newRots.push_back(QuatToEulerZYX(qNew));
        }

        for (int c = 3; c <= 5; ++c) track.channels[c].keys.clear();
        for (size_t i = 0; i < times.size(); ++i) {
            track.channels[3].SetKey(times[i], newRots[i].x, Animation::KeyInterpMode::Linear);
            track.channels[4].SetKey(times[i], newRots[i].y, Animation::KeyInterpMode::Linear);
            track.channels[5].SetKey(times[i], newRots[i].z, Animation::KeyInterpMode::Linear);
        }
        for (int c = 3; c <= 5; ++c) track.channels[c].RecomputeAutoTangents();
    }

    // Extract unit quaternion from orthonormalized 3x3 column vectors (c0, c1, c2)
    static Quat QuatFromBasis(Vec3 c0, Vec3 c1, Vec3 c2) noexcept {
        if (c0.Length() > 1e-6f) c0 = c0.Normalized(); else c0 = Vec3(1, 0, 0);
        if (c1.Length() > 1e-6f) c1 = c1.Normalized(); else c1 = Vec3(0, 1, 0);
        if (c2.Length() > 1e-6f) c2 = c2.Normalized(); else c2 = Vec3(0, 0, 1);

        const f32 m00 = c0.x, m01 = c1.x, m02 = c2.x;
        const f32 m10 = c0.y, m11 = c1.y, m12 = c2.y;
        const f32 m20 = c0.z, m21 = c1.z, m22 = c2.z;
        const f32 tr = m00 + m11 + m22;
        Quat q{};
        if (tr > 0.0f) {
            const f32 s = std::sqrt(tr + 1.0f) * 2.0f;
            q.w = 0.25f * s;
            q.x = (m21 - m12) / s;
            q.y = (m02 - m20) / s;
            q.z = (m10 - m01) / s;
        } else if (m00 > m11 && m00 > m22) {
            const f32 s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
            q.w = (m21 - m12) / s;
            q.x = 0.25f * s;
            q.y = (m01 + m10) / s;
            q.z = (m02 + m20) / s;
        } else if (m11 > m22) {
            const f32 s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
            q.w = (m02 - m20) / s;
            q.x = (m01 + m10) / s;
            q.y = 0.25f * s;
            q.z = (m12 + m21) / s;
        } else {
            const f32 s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
            q.w = (m10 - m01) / s;
            q.x = (m02 + m20) / s;
            q.y = (m12 + m21) / s;
            q.z = 0.25f * s;
        }
        return q.Normalized();
    }

    // Convert unit quaternion -> Euler XYZ (radians) matching Mat4::RotationEuler = Rz(z)*Ry(y)*Rx(x)
    static Vec3 QuatToEulerZYX(const Quat& q) noexcept {
        const f32 xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        const f32 xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        const f32 wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;

        const f32 r00 = 1.0f - 2.0f * (yy + zz);
        const f32 r10 = 2.0f * (xy + wz);
        const f32 r20 = 2.0f * (xz - wy);
        const f32 r21 = 2.0f * (yz + wx);
        const f32 r22 = 1.0f - 2.0f * (xx + yy);

        const f32 sy = std::clamp(-r20, -1.0f, 1.0f);
        const f32 y  = std::asin(sy);
        f32 x = 0.0f, z = 0.0f;
        if (std::abs(sy) < 0.9995f) {
            x = std::atan2(r21, r22);
            z = std::atan2(r10, r00);
        } else {
            const f32 r01 = 2.0f * (xy - wz);
            const f32 r11 = 1.0f - 2.0f * (xx + zz);
            x = 0.0f;
            z = std::atan2(-r01, r11);
        }
        return Vec3(x, y, z);
    }

    // Auto-map Mixamo, UE4/UE5 Mannequin, VRM, Blender/Rigify, Spanish, and BVH bone names to canonical HumanoidRole
    static Animation::HumanoidRole GuessHumanoidRole(const std::string& rawName) noexcept {
        std::string s;
        s.reserve(rawName.size());
        for (char c : rawName) {
            if (c == ':' || c == '.' || c == '-' || c == ' ') s.push_back('_');
            else s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        auto has = [&](const char* sub) { return s.find(sub) != std::string::npos; };
        const bool isLeft  = has("left")  || has("_l_") || (s.size() >= 2 && s.substr(s.size() - 2) == "_l") || has(".l") || has("l_") || has("izq");
        const bool isRight = has("right") || has("_r_") || (s.size() >= 2 && s.substr(s.size() - 2) == "_r") || has(".r") || has("r_") || has("der");

        // Skip finger bones so they never steal hand/arm roles
        if (has("pulgar") || has("indice") || has("medio") || has("anular") || has("menique") ||
            has("thumb") || has("index") || has("middle") || has("ring") || has("pinky") || has("finger")) {
            return Animation::HumanoidRole::None;
        }

        if (has("hips") || has("pelvis") || has("cadera") || (has("root") && !has("motion"))) return Animation::HumanoidRole::Hips;
        if (has("head") || has("cabeza")) return Animation::HumanoidRole::Head;
        if (has("neck") || has("cuello")) return Animation::HumanoidRole::Neck;
        if (has("spine2") || has("upperchest") || has("spine_03") || has("chest2") || has("pecho") || has("torax")) return Animation::HumanoidRole::UpperChest;
        if (has("spine1") || has("chest") || has("spine_02") || has("columna2") || has("columna_2")) return Animation::HumanoidRole::Chest;
        if (has("spine") || has("columna") || has("espina") || has("espalda")) return Animation::HumanoidRole::Spine;

        if (isLeft) {
            if (has("shoulder") || has("clavicle") || has("clavicula") || has("hombro")) return Animation::HumanoidRole::LeftShoulder;
            if (has("forearm") || has("lowerarm") || has("elbow") || has("lower_arm") || has("antebrazo") || has("codo")) return Animation::HumanoidRole::LeftLowerArm;
            if (has("hand") || has("wrist") || has("mano") || has("muneca")) return Animation::HumanoidRole::LeftHand;
            if (has("arm") || has("upperarm") || has("upper_arm") || has("brazo")) return Animation::HumanoidRole::LeftUpperArm;
            if (has("upleg") || has("thigh") || has("upperleg") || has("upper_leg") || has("muslo")) return Animation::HumanoidRole::LeftUpperLeg;
            if (has("calf") || has("shin") || has("lowerleg") || has("knee") || has("leg") || has("pierna") || has("rodilla") || has("pantorrilla")) return Animation::HumanoidRole::LeftLowerLeg;
            if (has("toe") || has("ball") || has("dedos_pie") || has("dedo_pie") || has("punta_pie")) return Animation::HumanoidRole::LeftToes;
            if (has("foot") || has("ankle") || has("pie") || has("tobillo")) return Animation::HumanoidRole::LeftFoot;
        }
        if (isRight) {
            if (has("shoulder") || has("clavicle") || has("clavicula") || has("hombro")) return Animation::HumanoidRole::RightShoulder;
            if (has("forearm") || has("lowerarm") || has("elbow") || has("lower_arm") || has("antebrazo") || has("codo")) return Animation::HumanoidRole::RightLowerArm;
            if (has("hand") || has("wrist") || has("mano") || has("muneca")) return Animation::HumanoidRole::RightHand;
            if (has("arm") || has("upperarm") || has("upper_arm") || has("brazo")) return Animation::HumanoidRole::RightUpperArm;
            if (has("upleg") || has("thigh") || has("upperleg") || has("upper_leg") || has("muslo")) return Animation::HumanoidRole::RightUpperLeg;
            if (has("calf") || has("shin") || has("lowerleg") || has("knee") || has("leg") || has("pierna") || has("rodilla") || has("pantorrilla")) return Animation::HumanoidRole::RightLowerLeg;
            if (has("toe") || has("ball") || has("dedos_pie") || has("dedo_pie") || has("punta_pie")) return Animation::HumanoidRole::RightToes;
            if (has("foot") || has("ankle") || has("pie") || has("tobillo")) return Animation::HumanoidRole::RightFoot;
        }
        return Animation::HumanoidRole::None;
    }

    static RetargetReport RetargetFile(
        const std::string& path,
        const Animation::SkeletonAsset& targetSkeleton,
        Animation::StrataAnimClip& outClip,
        f32 sampleFps = 30.0f)
    {
        std::string ext = std::filesystem::path(path).extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext == ".bvh") return RetargetFromBvh(path, targetSkeleton, outClip, sampleFps);
        if (ext == ".glb" || ext == ".gltf") return RetargetFromGlb(path, targetSkeleton, outClip, sampleFps);
        return RetargetFromFbx(path, targetSkeleton, outClip, sampleFps);
    }

    // Retarget any Mixamo / UE4 / UE5 / Maya .fbx animation onto targetSkeleton using World-Space Quaternion Delta
    // + Hip Height Ratio Scaling (handles T-Pose -> A-Pose & different bone roll axes automatically!).
    static RetargetReport RetargetFromFbx(
        const std::string& fbxPath,
        const Animation::SkeletonAsset& targetSkeleton,
        Animation::StrataAnimClip& outClip,
        f32 sampleFps = 30.0f)
    {
        RetargetReport rep{};
#ifndef STRATA_HAS_UFBX
        rep.message = "ufbx is not enabled in this build.";
        return rep;
#else
        if (targetSkeleton.bones.empty()) {
            rep.message = "Target skeleton is empty.";
            return rep;
        }

        ufbx_load_opts opts{};
        opts.target_axes = ufbx_axes_right_handed_y_up;
        opts.target_unit_meters = 1.0f;
        ufbx_error err{};
        ufbx_scene* scene = ufbx_load_file(fbxPath.c_str(), &opts, &err);
        if (!scene) {
            rep.message = std::string("ufbx failed to load FBX: ") + err.description.data;
            return rep;
        }
        if (scene->anim_stacks.count == 0) {
            ufbx_free_scene(scene);
            rep.message = "FBX file contains no AnimationStack.";
            return rep;
        }

        const ufbx_anim_stack* stack = scene->anim_stacks.data[0];
        const f64 tBegin = stack->time_begin;
        const f64 tEnd   = stack->time_end;
        const f32 dur    = std::max(0.05f, static_cast<f32>(tEnd - tBegin));
        const f32 fps    = std::clamp(sampleFps, 12.0f, 60.0f);
        const u32 frames = std::max<u32>(2u, static_cast<u32>(std::ceil(dur * fps)) + 1u);

        // Map source FBX nodes -> HumanoidRole
        std::unordered_map<int, u32> roleToSrcNode;
        for (size_t i = 0; i < scene->nodes.count; ++i) {
            const ufbx_node* node = scene->nodes.data[i];
            if (!node || !node->name.data) continue;
            const auto role = GuessHumanoidRole(std::string(node->name.data, node->name.length));
            if (role != Animation::HumanoidRole::None && roleToSrcNode.find(static_cast<int>(role)) == roleToSrcNode.end()) {
                roleToSrcNode[static_cast<int>(role)] = static_cast<u32>(i);
            }
        }

        // Compute source rest-pose world rotation, positions & hip height
        std::unordered_map<int, Quat> srcRestWorldQ;
        std::vector<Vec3> srcRestWPos(scene->nodes.count, Vec3::Zero());
        for (size_t i = 0; i < scene->nodes.count; ++i) {
            const ufbx_matrix& m = scene->nodes.data[i]->node_to_world;
            srcRestWPos[i] = Vec3(static_cast<f32>(m.cols[3].x), static_cast<f32>(m.cols[3].y), static_cast<f32>(m.cols[3].z));
        }
        Vec3 srcRestHipPos = Vec3::Zero();
        f32  srcHipHeight  = 1.0f;
        for (const auto& [rInt, nodeIdx] : roleToSrcNode) {
            const ufbx_node* n = scene->nodes.data[nodeIdx];
            const ufbx_matrix& m = n->node_to_world;
            srcRestWorldQ[rInt] = QuatFromBasis(
                Vec3(static_cast<f32>(m.cols[0].x), static_cast<f32>(m.cols[0].y), static_cast<f32>(m.cols[0].z)),
                Vec3(static_cast<f32>(m.cols[1].x), static_cast<f32>(m.cols[1].y), static_cast<f32>(m.cols[1].z)),
                Vec3(static_cast<f32>(m.cols[2].x), static_cast<f32>(m.cols[2].y), static_cast<f32>(m.cols[2].z)));
            if (rInt == static_cast<int>(Animation::HumanoidRole::Hips)) {
                srcRestHipPos = Vec3(static_cast<f32>(m.cols[3].x), static_cast<f32>(m.cols[3].y), static_cast<f32>(m.cols[3].z));
                srcHipHeight  = std::max(0.15f, std::abs(srcRestHipPos.y));
            }
        }

        const auto tgtBindWorld = targetSkeleton.ComputeWorldPositions(Vec3::Zero());
        const f32 tgtHipHeight  = (!tgtBindWorld.empty()) ? std::max(0.15f, std::abs(tgtBindWorld[0].y)) : 1.0f;
        const f32 hipScale      = std::clamp(tgtHipHeight / srcHipHeight, 0.1f, 10.0f);

        const size_t tBoneCount = targetSkeleton.bones.size();
        std::vector<i32> boneToSrcFbx(tBoneCount, -1);
        for (size_t b = 0; b < tBoneCount; ++b) {
            auto it = roleToSrcNode.find(static_cast<int>(targetSkeleton.bones[b].role));
            if (it != roleToSrcNode.end()) boneToSrcFbx[b] = static_cast<i32>(it->second);
        }
        const auto limbAlignQ = ComputeLimbRestAlignments(targetSkeleton, tgtBindWorld, boneToSrcFbx, srcRestWPos);

        outClip = Animation::StrataAnimClip{};
        outClip.name     = std::filesystem::path(fbxPath).stem().string();
        outClip.duration = dur;
        outClip.fps      = fps;
        outClip.loop     = true;

        for (size_t b = 0; b < tBoneCount; ++b) {
            const int rInt = static_cast<int>(targetSkeleton.bones[b].role);
            if (roleToSrcNode.count(rInt)) rep.mappedBones++;
            outClip.GetOrCreateTrack("RigCtrl_" + targetSkeleton.bones[b].name);
        }

        // Sample & retarget each frame
        std::vector<Quat> tgtAnimWorldQ(tBoneCount);
        for (u32 fIdx = 0; fIdx < frames; ++fIdx) {
            const f32 tLocal = std::min(dur, (static_cast<f32>(fIdx) / static_cast<f32>(frames - 1u)) * dur);
            const f64 tEval  = tBegin + static_cast<f64>(tLocal);
            ufbx_scene* evalScene = ufbx_evaluate_scene(scene, stack->anim, tEval, nullptr, nullptr);
            if (!evalScene) continue;

            for (size_t b = 0; b < tBoneCount; ++b) {
                const auto& tb = targetSkeleton.bones[b];
                const int rInt = static_cast<int>(tb.role);
                const i32 pIdx = tb.parentIndex;
                const Quat parentWorldQ = (pIdx >= 0 && static_cast<size_t>(pIdx) < b) ? tgtAnimWorldQ[static_cast<size_t>(pIdx)] : Quat{};

                Quat desiredWorldQ = parentWorldQ;
                Vec3 localPos = tb.bindPos;

                auto it = roleToSrcNode.find(rInt);
                if (it != roleToSrcNode.end() && it->second < evalScene->nodes.count) {
                    const ufbx_node* en = evalScene->nodes.data[it->second];
                    const ufbx_matrix& m = en->node_to_world;
                    const Quat srcAnimQ = QuatFromBasis(
                        Vec3(static_cast<f32>(m.cols[0].x), static_cast<f32>(m.cols[0].y), static_cast<f32>(m.cols[0].z)),
                        Vec3(static_cast<f32>(m.cols[1].x), static_cast<f32>(m.cols[1].y), static_cast<f32>(m.cols[1].z)),
                        Vec3(static_cast<f32>(m.cols[2].x), static_cast<f32>(m.cols[2].y), static_cast<f32>(m.cols[2].z)));
                    // World-space rotation delta + automatic T-Pose <-> A-Pose limb rest alignment!
                    desiredWorldQ = (srcAnimQ * srcRestWorldQ[rInt].Conjugated() * limbAlignQ[b]).Normalized();

                    if (tb.role == Animation::HumanoidRole::Hips) {
                        const Vec3 srcPos(static_cast<f32>(m.cols[3].x), static_cast<f32>(m.cols[3].y), static_cast<f32>(m.cols[3].z));
                        localPos = tb.bindPos + (srcPos - srcRestHipPos) * hipScale;
                    }
                }

                tgtAnimWorldQ[b] = desiredWorldQ;
                const Quat localQ = (parentWorldQ.Conjugated() * desiredWorldQ).Normalized();
                const Vec3 euler  = QuatToEulerZYX(localQ);

                auto& tr = outClip.GetOrCreateTrack("RigCtrl_" + tb.name);
                tr.KeyTransform(tLocal, localPos, euler, Vec3(1.0f, 1.0f, 1.0f), Animation::KeyInterpMode::Linear);
            }
            ufbx_free_scene(evalScene);
        }

        ufbx_free_scene(scene);
        rep.success     = (rep.mappedBones > 0);
        rep.frameCount  = frames;
        rep.durationSec = dur;
        rep.message     = "Retargeted FBX '" + outClip.name + "': " + std::to_string(rep.mappedBones) +
                          " bones mapped, " + std::to_string(frames) + " frames (" + std::to_string(dur).substr(0, 4) + "s).";
        return rep;
#endif
    }

    // Lightweight built-in BVH mocap retargeter (CMU / Mixamo / Rokoko / Plask .bvh)
    static RetargetReport RetargetFromBvh(
        const std::string& bvhPath,
        const Animation::SkeletonAsset& targetSkeleton,
        Animation::StrataAnimClip& outClip,
        f32 /*sampleFps*/ = 30.0f)
    {
        RetargetReport rep{};
        std::ifstream f(bvhPath);
        if (!f.is_open()) {
            rep.message = "Could not open BVH file: " + bvhPath;
            return rep;
        }

        struct BvhJoint {
            std::string name;
            i32 parent = -1;
            Vec3 offset = Vec3::Zero();
            std::vector<std::string> channels;
            size_t chanStart = 0;
        };
        std::vector<BvhJoint> joints;
        std::vector<i32> stack;
        size_t totalChans = 0;
        bool inMotion = false;
        u32 numFrames = 0;
        f32 frameTime = 1.0f / 30.0f;
        std::vector<std::vector<f32>> framesData;

        std::string line;
        while (std::getline(f, line)) {
            std::istringstream iss(line);
            std::string tok;
            if (!(iss >> tok)) continue;

            if (!inMotion) {
                if (tok == "ROOT" || tok == "JOINT") {
                    BvhJoint j{};
                    iss >> j.name;
                    j.parent = stack.empty() ? -1 : stack.back();
                    j.chanStart = totalChans;
                    const i32 idx = static_cast<i32>(joints.size());
                    joints.push_back(std::move(j));
                    stack.push_back(idx);
                } else if (tok == "End") {
                    stack.push_back(-2); // End site sentinel
                } else if (tok == "OFFSET" && !stack.empty() && stack.back() >= 0) {
                    auto& j = joints[static_cast<size_t>(stack.back())];
                    iss >> j.offset.x >> j.offset.y >> j.offset.z;
                } else if (tok == "CHANNELS" && !stack.empty() && stack.back() >= 0) {
                    auto& j = joints[static_cast<size_t>(stack.back())];
                    u32 n = 0; iss >> n;
                    j.channels.resize(n);
                    for (u32 i = 0; i < n; ++i) iss >> j.channels[i];
                    totalChans += n;
                } else if (tok == "}") {
                    if (!stack.empty()) stack.pop_back();
                } else if (tok == "MOTION") {
                    inMotion = true;
                }
            } else {
                if (tok == "Frames:") {
                    iss >> numFrames;
                } else if (tok == "Frame") {
                    std::string t2; iss >> t2 >> frameTime;
                    frameTime = std::max(0.004f, frameTime);
                } else {
                    std::vector<f32> row;
                    row.reserve(totalChans);
                    try {
                        row.push_back(std::stof(tok));
                        f32 v = 0.0f;
                        while (iss >> v) row.push_back(v);
                        if (row.size() >= totalChans) framesData.push_back(std::move(row));
                    } catch (...) {}
                }
            }
        }

        if (joints.empty() || framesData.empty()) {
            rep.message = "BVH file has no valid joints or motion frames.";
            return rep;
        }

        std::unordered_map<int, size_t> roleToBvh;
        for (size_t i = 0; i < joints.size(); ++i) {
            const auto role = GuessHumanoidRole(joints[i].name);
            if (role != Animation::HumanoidRole::None && roleToBvh.find(static_cast<int>(role)) == roleToBvh.end()) {
                roleToBvh[static_cast<int>(role)] = i;
            }
        }

        const f32 dur = std::max(0.05f, static_cast<f32>(framesData.size() - 1u) * frameTime);
        const f32 fps = std::clamp(1.0f / frameTime, 12.0f, 120.0f);

        outClip = Animation::StrataAnimClip{};
        outClip.name     = std::filesystem::path(bvhPath).stem().string();
        outClip.duration = dur;
        outClip.fps      = fps;
        outClip.loop     = true;

        const size_t tBoneCount = targetSkeleton.bones.size();
        for (size_t b = 0; b < tBoneCount; ++b) {
            if (roleToBvh.count(static_cast<int>(targetSkeleton.bones[b].role))) rep.mappedBones++;
            outClip.GetOrCreateTrack("RigCtrl_" + targetSkeleton.bones[b].name);
        }

        // Subsample if BVH is 120Hz so Timeline stays snappy
        const size_t stride = std::max<size_t>(1u, framesData.size() / 180u);
        std::vector<Quat> bvhWorldQ(joints.size());
        std::vector<Quat> tgtWorldQ(tBoneCount);

        for (size_t fi = 0; fi < framesData.size(); fi += stride) {
            const auto& row = framesData[fi];
            const f32 tLocal = static_cast<f32>(fi) * frameTime;

            for (size_t j = 0; j < joints.size(); ++j) {
                Quat lq{};
                for (size_t c = 0; c < joints[j].channels.size(); ++c) {
                    const f32 val = row[joints[j].chanStart + c];
                    const auto& cn = joints[j].channels[c];
                    if (cn == "Xrotation")      lq = lq * QuatFromAxisAngle(Vec3(1, 0, 0), DegToRad(val));
                    else if (cn == "Yrotation") lq = lq * QuatFromAxisAngle(Vec3(0, 1, 0), DegToRad(val));
                    else if (cn == "Zrotation") lq = lq * QuatFromAxisAngle(Vec3(0, 0, 1), DegToRad(val));
                }
                const i32 p = joints[j].parent;
                bvhWorldQ[j] = (p >= 0 && static_cast<size_t>(p) < j) ? (bvhWorldQ[static_cast<size_t>(p)] * lq).Normalized() : lq.Normalized();
            }

            for (size_t b = 0; b < tBoneCount; ++b) {
                const auto& tb = targetSkeleton.bones[b];
                const i32 pIdx = tb.parentIndex;
                const Quat pWorldQ = (pIdx >= 0 && static_cast<size_t>(pIdx) < b) ? tgtWorldQ[static_cast<size_t>(pIdx)] : Quat{};
                Quat desiredQ = pWorldQ;
                auto it = roleToBvh.find(static_cast<int>(tb.role));
                if (it != roleToBvh.end()) desiredQ = bvhWorldQ[it->second];
                tgtWorldQ[b] = desiredQ;
                const Quat localQ = (pWorldQ.Conjugated() * desiredQ).Normalized();
                const Vec3 euler  = QuatToEulerZYX(localQ);
                auto& tr = outClip.GetOrCreateTrack("RigCtrl_" + tb.name);
                tr.KeyTransform(tLocal, tb.bindPos, euler, Vec3(1.0f, 1.0f, 1.0f), Animation::KeyInterpMode::Linear);
            }
        }

        rep.success     = (rep.mappedBones > 0);
        rep.frameCount  = static_cast<u32>((framesData.size() + stride - 1u) / stride);
        rep.durationSec = dur;
        rep.message     = "Retargeted BVH '" + outClip.name + "': " + std::to_string(rep.mappedBones) +
                          " bones mapped, " + std::to_string(rep.frameCount) + " frames.";
        return rep;
    }

    // Retarget any glTF 2.0 binary (.glb) or JSON (.gltf) animation onto targetSkeleton
    // Supports Blender, Mixamo->glTF, ReadyPlayerMe, VRM, Meshy/Tripo, and StrataEngine exports.
    static RetargetReport RetargetFromGlb(
        const std::string& glbPath,
        const Animation::SkeletonAsset& targetSkeleton,
        Animation::StrataAnimClip& outClip,
        f32 sampleFps = 30.0f)
    {
        RetargetReport rep{};
        if (targetSkeleton.bones.empty()) {
            rep.message = "Target skeleton is empty.";
            return rep;
        }

        std::ifstream f(glbPath, std::ios::binary);
        if (!f.is_open()) {
            rep.message = "Cannot open GLB/glTF file: " + glbPath;
            return rep;
        }
        std::vector<u8> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        f.close();
        if (raw.size() < 12) {
            rep.message = "GLB/glTF file is too small or empty.";
            return rep;
        }

        nlohmann::json gltf;
        std::vector<std::vector<u8>> buffers;

        auto readU32 = [&](size_t off) -> u32 {
            u32 v = 0;
            std::memcpy(&v, raw.data() + off, sizeof(u32));
            return v;
        };

        const bool isGlb = (readU32(0) == 0x46546C67u); // "glTF"
        if (isGlb) {
            size_t cursor = 12;
            bool gotJson = false;
            std::vector<u8> binChunk;
            while (cursor + 8 <= raw.size()) {
                const u32 chunkLen  = readU32(cursor);
                const u32 chunkType = readU32(cursor + 4);
                cursor += 8;
                if (cursor + chunkLen > raw.size()) break;
                if (chunkType == 0x4E4F534Au) { // JSON
                    try {
                        gltf = nlohmann::json::parse(raw.data() + cursor, raw.data() + cursor + chunkLen);
                        gotJson = true;
                    } catch (...) {
                        rep.message = "Failed to parse JSON chunk inside GLB.";
                        return rep;
                    }
                } else if (chunkType == 0x004E4942u) { // BIN
                    binChunk.assign(raw.begin() + static_cast<std::ptrdiff_t>(cursor),
                                    raw.begin() + static_cast<std::ptrdiff_t>(cursor + chunkLen));
                }
                cursor += chunkLen;
            }
            if (!gotJson) {
                rep.message = "GLB missing JSON chunk.";
                return rep;
            }
            buffers.push_back(std::move(binChunk));
        } else {
            try {
                gltf = nlohmann::json::parse(raw.begin(), raw.end());
            } catch (...) {
                rep.message = "Failed to parse glTF JSON.";
                return rep;
            }
            // Load external .bin buffers for .gltf
            const auto baseDir = std::filesystem::path(glbPath).parent_path();
            if (gltf.contains("buffers") && gltf["buffers"].is_array()) {
                for (const auto& jb : gltf["buffers"]) {
                    std::vector<u8> buf;
                    const std::string uri = jb.value("uri", "");
                    if (!uri.empty() && uri.rfind("data:", 0) != 0) {
                        std::ifstream bf(baseDir / uri, std::ios::binary);
                        if (bf.is_open()) {
                            buf.assign((std::istreambuf_iterator<char>(bf)), std::istreambuf_iterator<char>());
                        }
                    }
                    buffers.push_back(std::move(buf));
                }
            }
        }

        if (!gltf.contains("animations") || !gltf["animations"].is_array() || gltf["animations"].empty()) {
            rep.message = "GLB/glTF file contains no animations.";
            return rep;
        }
        if (!gltf.contains("nodes") || !gltf["nodes"].is_array() || gltf["nodes"].empty()) {
            rep.message = "GLB/glTF file contains no skeleton nodes.";
            return rep;
        }

        auto readAccessorFloats = [&](int accIdx, int& outComps) -> std::vector<f32> {
            std::vector<f32> out;
            outComps = 0;
            if (!gltf.contains("accessors") || !gltf.contains("bufferViews")) return out;
            const auto& accs = gltf["accessors"];
            const auto& bvs  = gltf["bufferViews"];
            if (accIdx < 0 || accIdx >= static_cast<int>(accs.size())) return out;

            const auto& acc = accs[static_cast<size_t>(accIdx)];
            const int bvIdx = acc.value("bufferView", -1);
            if (bvIdx < 0 || bvIdx >= static_cast<int>(bvs.size())) return out;
            const auto& bv  = bvs[static_cast<size_t>(bvIdx)];
            const int bufIdx = bv.value("buffer", 0);
            if (bufIdx < 0 || bufIdx >= static_cast<int>(buffers.size())) return out;
            const auto& bin = buffers[static_cast<size_t>(bufIdx)];

            const std::string typeStr = acc.value("type", "SCALAR");
            if (typeStr == "SCALAR")      outComps = 1;
            else if (typeStr == "VEC2")   outComps = 2;
            else if (typeStr == "VEC3")   outComps = 3;
            else if (typeStr == "VEC4")   outComps = 4;
            else if (typeStr == "MAT4")   outComps = 16;
            else return out;

            const int compType = acc.value("componentType", 5126);
            const size_t count = static_cast<size_t>(acc.value("count", 0));
            const bool norm    = acc.value("normalized", false);

            size_t compSize = 4;
            if (compType == 5120 || compType == 5121) compSize = 1;
            else if (compType == 5122 || compType == 5123) compSize = 2;
            else if (compType == 5126) compSize = 4;
            else return out;

            const size_t baseOff = static_cast<size_t>(bv.value("byteOffset", 0)) + static_cast<size_t>(acc.value("byteOffset", 0));
            const size_t stride  = std::max<size_t>(static_cast<size_t>(bv.value("byteStride", 0)), compSize * static_cast<size_t>(outComps));

            out.resize(count * static_cast<size_t>(outComps), 0.0f);
            for (size_t i = 0; i < count; ++i) {
                const size_t elemOff = baseOff + i * stride;
                if (elemOff + compSize * static_cast<size_t>(outComps) > bin.size()) break;
                for (int c = 0; c < outComps; ++c) {
                    const u8* p = bin.data() + elemOff + static_cast<size_t>(c) * compSize;
                    f32 val = 0.0f;
                    if (compType == 5126) {
                        std::memcpy(&val, p, sizeof(f32));
                    } else if (compType == 5123) {
                        u16 v = 0; std::memcpy(&v, p, sizeof(u16));
                        val = norm ? (static_cast<f32>(v) / 65535.0f) : static_cast<f32>(v);
                    } else if (compType == 5122) {
                        i16 v = 0; std::memcpy(&v, p, sizeof(i16));
                        val = norm ? std::max(-1.0f, static_cast<f32>(v) / 32767.0f) : static_cast<f32>(v);
                    } else if (compType == 5121) {
                        val = norm ? (static_cast<f32>(*p) / 255.0f) : static_cast<f32>(*p);
                    } else if (compType == 5120) {
                        i8 v = static_cast<i8>(*p);
                        val = norm ? std::max(-1.0f, static_cast<f32>(v) / 127.0f) : static_cast<f32>(v);
                    }
                    out[i * static_cast<size_t>(outComps) + static_cast<size_t>(c)] = val;
                }
            }
            return out;
        };

        struct GltfNode {
            std::string name;
            i32  parent = -1;
            Vec3 restPos = Vec3::Zero();
            Quat restRot{};
            Vec3 restScl = Vec3(1.0f, 1.0f, 1.0f);
        };

        const auto& jNodes = gltf["nodes"];
        const size_t nNodes = jNodes.size();
        std::vector<GltfNode> nodes(nNodes);
        for (size_t i = 0; i < nNodes; ++i) {
            const auto& jn = jNodes[i];
            nodes[i].name = jn.value("name", "Node_" + std::to_string(i));
            if (jn.contains("translation") && jn["translation"].is_array() && jn["translation"].size() == 3) {
                nodes[i].restPos = Vec3(jn["translation"][0].get<f32>(), jn["translation"][1].get<f32>(), jn["translation"][2].get<f32>());
            }
            if (jn.contains("rotation") && jn["rotation"].is_array() && jn["rotation"].size() == 4) {
                nodes[i].restRot = Quat{
                    jn["rotation"][0].get<f32>(), jn["rotation"][1].get<f32>(),
                    jn["rotation"][2].get<f32>(), jn["rotation"][3].get<f32>()
                }.Normalized();
            }
            if (jn.contains("scale") && jn["scale"].is_array() && jn["scale"].size() == 3) {
                nodes[i].restScl = Vec3(jn["scale"][0].get<f32>(), jn["scale"][1].get<f32>(), jn["scale"][2].get<f32>());
            }
            if (jn.contains("matrix") && jn["matrix"].is_array() && jn["matrix"].size() == 16) {
                f32 m[16];
                for (int k = 0; k < 16; ++k) m[k] = jn["matrix"][static_cast<size_t>(k)].get<f32>();
                nodes[i].restPos = Vec3(m[12], m[13], m[14]);
                Vec3 c0(m[0], m[1], m[2]), c1(m[4], m[5], m[6]), c2(m[8], m[9], m[10]);
                nodes[i].restScl = Vec3(c0.Length(), c1.Length(), c2.Length());
                nodes[i].restRot = QuatFromBasis(c0, c1, c2);
            }
            if (jn.contains("children") && jn["children"].is_array()) {
                for (const auto& jc : jn["children"]) {
                    const int ci = jc.get<int>();
                    if (ci >= 0 && static_cast<size_t>(ci) < nNodes) {
                        nodes[static_cast<size_t>(ci)].parent = static_cast<i32>(i);
                    }
                }
            }
        }

        // Topological sort of nodes so parent is always evaluated before children
        std::vector<size_t> topoOrder;
        topoOrder.reserve(nNodes);
        std::vector<u8> visited(nNodes, 0);
        auto visitNode = [&](auto&& self, size_t idx) -> void {
            if (visited[idx]) return;
            visited[idx] = 1;
            const i32 p = nodes[idx].parent;
            if (p >= 0 && static_cast<size_t>(p) < nNodes) self(self, static_cast<size_t>(p));
            topoOrder.push_back(idx);
        };
        for (size_t i = 0; i < nNodes; ++i) visitNode(visitNode, i);

        // Parse first animation's channels & samplers
        const auto& anim = gltf["animations"][0];
        struct GltfChan {
            size_t nodeIdx = 0;
            u8     path    = 0; // 0=translation, 1=rotation, 2=scale
            u8     interp  = 0; // 0=LINEAR, 1=STEP, 2=CUBICSPLINE
            std::vector<f32> times;
            std::vector<f32> values;
            int comps = 0;
        };
        std::vector<GltfChan> chans;
        f32 maxTime = 0.0f;

        if (anim.contains("channels") && anim.contains("samplers")) {
            const auto& jChans = anim["channels"];
            const auto& jSamps = anim["samplers"];
            for (const auto& jc : jChans) {
                if (!jc.contains("target")) continue;
                const auto& tgt = jc["target"];
                const int nodeIdx = tgt.value("node", -1);
                const int sampIdx = jc.value("sampler", -1);
                if (nodeIdx < 0 || static_cast<size_t>(nodeIdx) >= nNodes) continue;
                if (sampIdx < 0 || sampIdx >= static_cast<int>(jSamps.size())) continue;

                const std::string pathStr = tgt.value("path", "");
                u8 pathKind = 255;
                if (pathStr == "translation") pathKind = 0;
                else if (pathStr == "rotation") pathKind = 1;
                else if (pathStr == "scale") pathKind = 2;
                else continue;

                const auto& js = jSamps[static_cast<size_t>(sampIdx)];
                int tComps = 0, vComps = 0;
                auto times  = readAccessorFloats(js.value("input", -1), tComps);
                auto values = readAccessorFloats(js.value("output", -1), vComps);
                if (times.empty() || values.empty()) continue;

                GltfChan gc{};
                gc.nodeIdx = static_cast<size_t>(nodeIdx);
                gc.path    = pathKind;
                const std::string interpStr = js.value("interpolation", "LINEAR");
                gc.interp  = (interpStr == "STEP") ? 1u : (interpStr == "CUBICSPLINE" ? 2u : 0u);
                gc.comps   = vComps;
                gc.times   = std::move(times);
                gc.values  = std::move(values);
                maxTime    = std::max(maxTime, gc.times.back());
                chans.push_back(std::move(gc));
            }
        }

        if (chans.empty() || maxTime <= 1e-4f) {
            rep.message = "GLB/glTF animation contains no valid transform keyframes.";
            return rep;
        }

        // Map source nodes to target skeleton bones (exact name match first, then HumanoidRole)
        auto lowerStr = [](std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        };
        std::unordered_map<int, size_t> roleToNode;
        std::unordered_map<std::string, size_t> nameToNode;
        for (size_t i = 0; i < nNodes; ++i) {
            nameToNode[lowerStr(nodes[i].name)] = i;
            const auto role = GuessHumanoidRole(nodes[i].name);
            if (role != Animation::HumanoidRole::None && roleToNode.find(static_cast<int>(role)) == roleToNode.end()) {
                roleToNode[static_cast<int>(role)] = i;
            }
        }

        const size_t tBoneCount = targetSkeleton.bones.size();
        std::vector<i32> boneToNode(tBoneCount, -1);
        for (size_t b = 0; b < tBoneCount; ++b) {
            const auto& tb = targetSkeleton.bones[b];
            auto itN = nameToNode.find(lowerStr(tb.name));
            if (itN != nameToNode.end()) {
                boneToNode[b] = static_cast<i32>(itN->second);
            } else {
                auto itR = roleToNode.find(static_cast<int>(tb.role));
                if (itR != roleToNode.end()) boneToNode[b] = static_cast<i32>(itR->second);
            }
            if (boneToNode[b] >= 0) rep.mappedBones++;
        }

        if (rep.mappedBones == 0) {
            rep.message = "Could not match any GLB/glTF nodes to target skeleton bones.";
            return rep;
        }

        auto rotateVec = [](const Quat& q, const Vec3& v) -> Vec3 {
            const Vec3 u(q.x, q.y, q.z);
            const Vec3 t = u.Cross(v) * 2.0f;
            return v + t * q.w + u.Cross(t);
        };

        auto evalHierarchy = [&](const std::vector<Vec3>& lPos, const std::vector<Quat>& lRot,
                                 std::vector<Vec3>& wPos, std::vector<Quat>& wRot) {
            wPos.resize(nNodes, Vec3::Zero());
            wRot.resize(nNodes, Quat{});
            for (size_t idx : topoOrder) {
                const i32 p = nodes[idx].parent;
                if (p >= 0 && static_cast<size_t>(p) < nNodes) {
                    wRot[idx] = (wRot[static_cast<size_t>(p)] * lRot[idx]).Normalized();
                    wPos[idx] = wPos[static_cast<size_t>(p)] + rotateVec(wRot[static_cast<size_t>(p)], lPos[idx]);
                } else {
                    wRot[idx] = lRot[idx].Normalized();
                    wPos[idx] = lPos[idx];
                }
            }
        };

        // Compute rest world poses
        std::vector<Vec3> restLPos(nNodes), restWPos;
        std::vector<Quat> restLRot(nNodes), restWRot;
        for (size_t i = 0; i < nNodes; ++i) {
            restLPos[i] = nodes[i].restPos;
            restLRot[i] = nodes[i].restRot;
        }
        evalHierarchy(restLPos, restLRot, restWPos, restWRot);

        // Automatic T-Pose <-> A-Pose limb rest-pose alignment (prevents arms crossing chest!)
        const auto tgtBindWorld = targetSkeleton.ComputeWorldPositions(Vec3::Zero());
        const auto limbAlignQ   = ComputeLimbRestAlignments(targetSkeleton, tgtBindWorld, boneToNode, restWPos);

        // Hip height scaling ratio for root motion
        f32 srcHipsY = 0.95f, tgtHipsY = 0.95f;
        i32 srcHipsIdx = -1;
        for (size_t b = 0; b < tBoneCount; ++b) {
            if (targetSkeleton.bones[b].role == Animation::HumanoidRole::Hips) {
                tgtHipsY   = std::max(0.25f, targetSkeleton.bones[b].bindPos.y);
                srcHipsIdx = boneToNode[b];
                if (srcHipsIdx >= 0) srcHipsY = std::max(0.25f, std::abs(restWPos[static_cast<size_t>(srcHipsIdx)].y));
                break;
            }
        }
        const f32 hipScale = std::clamp(tgtHipsY / srcHipsY, 0.005f, 200.0f);

        const f32 fps = std::clamp(sampleFps, 15.0f, 60.0f);
        const u32 numFrames = std::clamp(static_cast<u32>(std::ceil(maxTime * fps)) + 1u, 2u, 600u);

        outClip = Animation::StrataAnimClip{};
        outClip.name     = anim.value("name", std::filesystem::path(glbPath).stem().string());
        if (outClip.name.empty()) outClip.name = std::filesystem::path(glbPath).stem().string();
        outClip.duration = maxTime;
        outClip.fps      = fps;
        outClip.loop     = true;

        for (size_t b = 0; b < tBoneCount; ++b) {
            outClip.GetOrCreateTrack("RigCtrl_" + targetSkeleton.bones[b].name);
        }

        std::vector<Vec3> curLPos(nNodes), curWPos;
        std::vector<Quat> curLRot(nNodes), curWRot;
        std::vector<Quat> tgtWorldQ(tBoneCount);

        auto sampleChanVec = [](const GltfChan& ch, f32 t, f32* outArr, int comps) {
            const size_t nK = ch.times.size();
            const size_t elemStride = (ch.interp == 2u) ? (3u * static_cast<size_t>(comps)) : static_cast<size_t>(comps);
            const size_t valOffset  = (ch.interp == 2u) ? static_cast<size_t>(comps) : 0u;
            auto copyKey = [&](size_t k) {
                const size_t off = k * elemStride + valOffset;
                for (int c = 0; c < comps; ++c) outArr[c] = (off + c < ch.values.size()) ? ch.values[off + c] : 0.0f;
            };
            if (nK == 1 || t <= ch.times.front()) { copyKey(0); return; }
            if (t >= ch.times.back())             { copyKey(nK - 1u); return; }
            auto it = std::upper_bound(ch.times.begin(), ch.times.end(), t);
            const size_t i1 = static_cast<size_t>(it - ch.times.begin());
            const size_t i0 = i1 - 1u;
            if (ch.interp == 1u) { copyKey(i0); return; }
            const f32 span = std::max(1e-5f, ch.times[i1] - ch.times[i0]);
            const f32 u    = std::clamp((t - ch.times[i0]) / span, 0.0f, 1.0f);
            f32 a[4] = {}, b[4] = {};
            const size_t o0 = i0 * elemStride + valOffset;
            const size_t o1 = i1 * elemStride + valOffset;
            for (int c = 0; c < comps; ++c) {
                a[c] = (o0 + c < ch.values.size()) ? ch.values[o0 + c] : 0.0f;
                b[c] = (o1 + c < ch.values.size()) ? ch.values[o1 + c] : 0.0f;
            }
            if (ch.path == 1u && comps == 4) {
                const Quat q = Quat::Slerp(Quat{ a[0], a[1], a[2], a[3] }, Quat{ b[0], b[1], b[2], b[3] }, u);
                outArr[0] = q.x; outArr[1] = q.y; outArr[2] = q.z; outArr[3] = q.w;
            } else {
                for (int c = 0; c < comps; ++c) outArr[c] = a[c] + (b[c] - a[c]) * u;
            }
        };

        for (u32 fi = 0; fi < numFrames; ++fi) {
            const f32 tLocal = std::min(maxTime, static_cast<f32>(fi) / fps);
            curLPos = restLPos;
            curLRot = restLRot;

            for (const auto& ch : chans) {
                if (ch.path == 0u && ch.comps >= 3) {
                    f32 v[4] = {};
                    sampleChanVec(ch, tLocal, v, 3);
                    curLPos[ch.nodeIdx] = Vec3(v[0], v[1], v[2]);
                } else if (ch.path == 1u && ch.comps >= 4) {
                    f32 v[4] = {};
                    sampleChanVec(ch, tLocal, v, 4);
                    curLRot[ch.nodeIdx] = Quat{ v[0], v[1], v[2], v[3] }.Normalized();
                }
            }
            evalHierarchy(curLPos, curLRot, curWPos, curWRot);

            for (size_t b = 0; b < tBoneCount; ++b) {
                const auto& tb = targetSkeleton.bones[b];
                const i32 pIdx = tb.parentIndex;
                const Quat pWorldQ = (pIdx >= 0 && static_cast<size_t>(pIdx) < b) ? tgtWorldQ[static_cast<size_t>(pIdx)] : Quat{};

                Quat desiredWorldQ = pWorldQ;
                Vec3 localPos = tb.bindPos;

                const i32 sIdx = boneToNode[b];
                if (sIdx >= 0) {
                    const size_t si = static_cast<size_t>(sIdx);
                    // World-space delta + automatic T-Pose <-> A-Pose limb rest alignment!
                    desiredWorldQ = (curWRot[si] * restWRot[si].Conjugated() * limbAlignQ[b]).Normalized();
                    if (tb.role == Animation::HumanoidRole::Hips && srcHipsIdx >= 0) {
                        const Vec3 delta = curWPos[si] - restWPos[si];
                        localPos = tb.bindPos + delta * hipScale;
                    }
                }
                tgtWorldQ[b] = desiredWorldQ;

                const Quat localQ = (pWorldQ.Conjugated() * desiredWorldQ).Normalized();
                const Vec3 euler  = QuatToEulerZYX(localQ);

                auto& tr = outClip.GetOrCreateTrack("RigCtrl_" + tb.name);
                tr.KeyTransform(tLocal, localPos, euler, Vec3(1.0f, 1.0f, 1.0f), Animation::KeyInterpMode::Linear);
            }
        }

        rep.success     = true;
        rep.frameCount  = numFrames;
        rep.durationSec = maxTime;
        rep.message     = "Retargeted GLB '" + outClip.name + "': " + std::to_string(rep.mappedBones) +
                          " bones mapped, " + std::to_string(numFrames) + " frames (" +
                          std::to_string(static_cast<int>(maxTime * 100.0f) / 100.0f).substr(0, 4) + "s).";
        return rep;
    }

    // Apply One-Euro Filter across all channels of an Animation Clip to eliminate video mocap jitter with zero lag
    static void ApplyOneEuroFilterToClip(Animation::StrataAnimClip& clip, f32 minCutoff = 1.2f, f32 beta = 0.08f) noexcept {
        for (auto& track : clip.tracks) {
            for (int c = 0; c < 9; ++c) {
                auto& keys = track.channels[c].keys;
                if (keys.size() < 3) continue;
                OneEuroFilter1D flt{};
                flt.minCutoff = minCutoff;
                flt.beta      = beta;
                f32 prevT = keys[0].time;
                for (size_t i = 0; i < keys.size(); ++i) {
                    const f32 dt = (i == 0) ? (1.0f / std::max(10.0f, clip.fps)) : std::max(0.002f, keys[i].time - prevT);
                    keys[i].value = flt.Filter(keys[i].value, dt);
                    prevT = keys[i].time;
                }
                track.channels[c].RecomputeAutoTangents();
            }
        }
    }

    // Analyze a retargeted video/mocap clip and extract reusable procedural parameters
    // (stride frequency, hip bob, arm/leg swing, spine lean) to drive StrataRigGraph!
    static ProceduralGaitMetrics ExtractProceduralGaitMetrics(const Animation::StrataAnimClip& clip) noexcept {
        ProceduralGaitMetrics m{};
        if (clip.tracks.empty() || clip.duration <= 0.05f) return m;

        auto rangeOf = [](const Animation::AnimCurve& curve, f32& outAvg, u32& outZeroCrossings) -> f32 {
            if (curve.keys.size() < 2) { outAvg = 0.0f; outZeroCrossings = 0; return 0.0f; }
            f32 lo = curve.keys[0].value, hi = curve.keys[0].value, sum = 0.0f;
            for (const auto& k : curve.keys) { lo = std::min(lo, k.value); hi = std::max(hi, k.value); sum += k.value; }
            outAvg = sum / static_cast<f32>(curve.keys.size());
            outZeroCrossings = 0;
            for (size_t i = 1; i < curve.keys.size(); ++i) {
                const f32 a = curve.keys[i - 1].value - outAvg;
                const f32 b = curve.keys[i].value     - outAvg;
                if ((a <= 0.0f && b > 0.0f) || (a >= 0.0f && b < 0.0f)) outZeroCrossings++;
            }
            return (hi - lo) * 0.5f;
        };

        f32 avg = 0.0f;
        u32 zc  = 0u;
        if (const auto* hips = clip.FindTrackByBone("Hips")) {
            m.hipBobAmplitude = std::clamp(rangeOf(hips->channels[1], avg, zc), 0.005f, 0.25f);
        }
        if (const auto* spine = clip.FindTrackByBone("Spine")) {
            rangeOf(spine->channels[3], avg, zc);
            m.spineLeanAvgRad = std::clamp(avg, -0.45f, 0.45f);
        }
        if (const auto* lArm = clip.FindTrackByBone("LeftUpperArm")) {
            m.armSwingAmplitude = std::clamp(rangeOf(lArm->channels[3], avg, zc), 0.05f, 1.4f);
        }
        if (const auto* lLeg = clip.FindTrackByBone("LeftUpperLeg")) {
            m.legSwingAmplitude = std::clamp(rangeOf(lLeg->channels[3], avg, zc), 0.05f, 1.4f);
            if (zc >= 2u) {
                m.strideFrequencyHz = std::clamp((static_cast<f32>(zc) * 0.5f) / clip.duration, 0.4f, 4.5f);
            }
        }
        m.valid = true;
        return m;
    }
};

} // namespace StrataEngine::Assets
