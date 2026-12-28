#pragma once

#include "Animation/ProceduralIKSolver.hpp"
#include "Animation/StrataSkeleton.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <string>
#include <vector>

namespace StrataEngine::Animation {

enum class RigNodeType : u8 {
    TwoBoneIK = 0,
    FABRIKChain,
    AimLookAt,
    FootPlacement,
    SpringBone,
    ProceduralOscillator,
    FootLock,
    ProceduralLean,
    Count
};

inline const char* RigNodeTypeName(RigNodeType t) noexcept {
    static constexpr const char* kNames[] = {
        "Two-Bone IK", "FABRIK Chain", "Aim / Look-At",
        "Foot Placement", "Spring Bone", "Procedural Oscillator",
        "Foot Lock (CEDEC)", "Procedural Lean (CEDEC)"
    };
    const auto idx = static_cast<size_t>(t);
    return idx < static_cast<size_t>(RigNodeType::Count) ? kNames[idx] : "Unknown";
}

struct RigNode {
    u32         id       = 0;
    RigNodeType type     = RigNodeType::TwoBoneIK;
    std::string name     = "RigNode";
    bool        enabled  = true;
    f32         weight   = 1.0f;

    // Visual position in the Rig Graph canvas
    f32         posX     = 80.0f;
    f32         posY     = 80.0f;

    // Universal targeting: works via HumanoidRole OR Bone Name / Chain Tag
    HumanoidRole rootRole = HumanoidRole::None;
    HumanoidRole midRole  = HumanoidRole::None;
    HumanoidRole tipRole  = HumanoidRole::None;
    std::string  boneName;
    std::string  chainTag;

    // Parameters
    Vec3 targetOffset = Vec3(0.0f, 0.0f, 0.4f);
    Vec3 poleVector   = Vec3(0.0f, 0.0f, 1.0f);
    Vec3 axis         = Vec3(0.0f, 1.0f, 0.0f);
    f32  groundY      = 0.0f;
    f32  stiffness    = 18.0f;
    f32  damping      = 0.85f;
    f32  frequency    = 2.0f;
    f32  amplitude    = 0.06f;
    i32  iterations   = 8;
    f32  maxConeDeg   = 45.0f;

    // CEDEC FootLock & ProceduralLean parameters
    f32  lockSpeedThreshold = 0.25f; // m/s below which foot locks to ground
    f32  maxLockDistance    = 0.35f; // m before soft-releasing locked foot
    f32  leanGain           = 0.35f; // acceleration-to-lean multiplier

    // Runtime state for SpringBone / FootLock / ProceduralLean
    Vec3 springPos    = Vec3::Zero();
    Vec3 springVel    = Vec3::Zero();
    bool springInit   = false;
    Vec3 prevTipPos       = Vec3::Zero();
    Vec3 lockedFootPos    = Vec3::Zero();
    f32  lockAlpha        = 0.0f;
    bool footLockInit     = false;
    Vec3 prevRootPos      = Vec3::Zero();
    Vec3 prevRootVel      = Vec3::Zero();
    Vec3 smoothLeanOffset = Vec3::Zero();
    bool leanInit         = false;
};

struct RigGraphAsset {
    std::string name = "DefaultProceduralRig";
    std::vector<RigNode> nodes;
    u32 nextNodeId = 1;

    RigNode& AddNode(RigNodeType type, const std::string& label, f32 x, f32 y) {
        RigNode n;
        n.id = nextNodeId++;
        n.type = type;
        n.name = label;
        n.posX = x;
        n.posY = y;
        nodes.push_back(std::move(n));
        return nodes.back();
    }

    static RigGraphAsset CreateDefaultHumanoidRigGraph() {
        RigGraphAsset g;
        g.name = "Humanoid_Procedural_Starter";

        auto& breath = g.AddNode(RigNodeType::ProceduralOscillator, "Breathing (Chest)", 40.0f, 40.0f);
        breath.tipRole   = HumanoidRole::Chest;
        breath.axis      = Vec3(0.0f, 1.0f, 0.0f);
        breath.frequency = 1.8f;
        breath.amplitude = 0.025f;

        auto& look = g.AddNode(RigNodeType::AimLookAt, "Head Look-At", 300.0f, 40.0f);
        look.tipRole      = HumanoidRole::Head;
        look.targetOffset = Vec3(0.0f, 1.65f, 2.0f);
        look.weight       = 0.65f;

        auto& armIK = g.AddNode(RigNodeType::TwoBoneIK, "Right Arm IK", 40.0f, 220.0f);
        armIK.rootRole     = HumanoidRole::RightUpperArm;
        armIK.midRole      = HumanoidRole::RightLowerArm;
        armIK.tipRole      = HumanoidRole::RightHand;
        armIK.targetOffset = Vec3(-0.35f, 1.20f, 0.45f);
        armIK.poleVector   = Vec3(-0.5f, -0.5f, -1.0f);

        auto& footL = g.AddNode(RigNodeType::FootPlacement, "Left Foot Ground IK", 300.0f, 220.0f);
        footL.rootRole   = HumanoidRole::LeftUpperLeg;
        footL.midRole    = HumanoidRole::LeftLowerLeg;
        footL.tipRole    = HumanoidRole::LeftFoot;
        footL.poleVector = Vec3(0.0f, 0.0f, 1.0f);
        footL.groundY    = 0.04f;

        auto& spring = g.AddNode(RigNodeType::SpringBone, "Head Secondary Spring", 560.0f, 130.0f);
        spring.tipRole   = HumanoidRole::Head;
        spring.stiffness = 22.0f;
        spring.damping   = 0.82f;
        spring.weight    = 0.35f;

        return g;
    }

    static i32 ResolveBone(const SkeletonAsset& skel, HumanoidRole role, const std::string& name) noexcept {
        if (role != HumanoidRole::None) {
            i32 idx = skel.FindBoneByRole(role);
            if (idx >= 0) return idx;
        }
        if (!name.empty()) {
            return skel.FindBoneByName(name);
        }
        return -1;
    }

    void Evaluate(const SkeletonAsset& skel,
                  const Vec3& rootOrigin,
                  f32 dt,
                  f32 timeSec,
                  std::vector<Vec3>& ioBonePositions,
                  const Vec3* externalTargetWS = nullptr) noexcept
    {
        if (ioBonePositions.size() != skel.bones.size()) {
            ioBonePositions = skel.ComputeWorldPositions(rootOrigin);
        }

        const f32 safeDt = std::clamp(dt, 0.001f, 0.05f);

        for (auto& n : nodes) {
            if (!n.enabled || n.weight <= 0.001f) continue;

            switch (n.type) {
                case RigNodeType::ProceduralOscillator: {
                    const i32 idx = ResolveBone(skel, n.tipRole, n.boneName);
                    if (idx >= 0 && static_cast<size_t>(idx) < ioBonePositions.size()) {
                        const f32 wave = std::sin(timeSec * n.frequency * 6.2831853f) * n.amplitude * n.weight;
                        ioBonePositions[static_cast<size_t>(idx)] =
                            ioBonePositions[static_cast<size_t>(idx)] + n.axis * wave;
                    }
                    break;
                }
                case RigNodeType::TwoBoneIK: {
                    const i32 iRoot = ResolveBone(skel, n.rootRole, "");
                    const i32 iMid  = ResolveBone(skel, n.midRole, "");
                    const i32 iTip  = ResolveBone(skel, n.tipRole, n.boneName);
                    if (iRoot >= 0 && iMid >= 0 && iTip >= 0) {
                        const Vec3 pRoot = ioBonePositions[static_cast<size_t>(iRoot)];
                        const Vec3 pMid  = ioBonePositions[static_cast<size_t>(iMid)];
                        const Vec3 pTip  = ioBonePositions[static_cast<size_t>(iTip)];
                        const Vec3 target = externalTargetWS ? *externalTargetWS : (rootOrigin + n.targetOffset);

                        auto res = SolveTwoBoneIK(pRoot, pMid, pTip, target, n.poleVector);
                        ioBonePositions[static_cast<size_t>(iMid)] =
                            pMid + (res.newMidPos - pMid) * n.weight;
                        ioBonePositions[static_cast<size_t>(iTip)] =
                            pTip + (res.newEndPos - pTip) * n.weight;
                    }
                    break;
                }
                case RigNodeType::FABRIKChain: {
                    std::vector<i32> chain = skel.FindBonesByTag(n.chainTag);
                    if (chain.size() >= 3) {
                        std::vector<FABRIKJoint> joints(chain.size());
                        const f32 cosCone = std::cos(DegToRad(n.maxConeDeg));
                        for (size_t k = 0; k < chain.size(); ++k) {
                            joints[k].position = ioBonePositions[static_cast<size_t>(chain[k])];
                            joints[k].maxConeCosAngle = cosCone;
                        }
                        const Vec3 target = externalTargetWS ? *externalTargetWS : (rootOrigin + n.targetOffset);
                        SolveFABRIK(joints, target, static_cast<u32>(std::max(1, n.iterations)));
                        for (size_t k = 0; k < chain.size(); ++k) {
                            Vec3& dst = ioBonePositions[static_cast<size_t>(chain[k])];
                            dst = dst + (joints[k].position - dst) * n.weight;
                        }
                    }
                    break;
                }
                case RigNodeType::AimLookAt: {
                    const i32 idx = ResolveBone(skel, n.tipRole, n.boneName);
                    if (idx >= 0) {
                        Vec3& pos = ioBonePositions[static_cast<size_t>(idx)];
                        const Vec3 target = externalTargetWS ? *externalTargetWS : (rootOrigin + n.targetOffset);
                        Vec3 dir = target - pos;
                        if (dir.Length() > 1e-4f) {
                            pos = pos + dir.Normalized() * (0.04f * n.weight);
                        }
                    }
                    break;
                }
                case RigNodeType::FootPlacement: {
                    const i32 iRoot = ResolveBone(skel, n.rootRole, "");
                    const i32 iMid  = ResolveBone(skel, n.midRole, "");
                    const i32 iTip  = ResolveBone(skel, n.tipRole, n.boneName);
                    if (iRoot >= 0 && iMid >= 0 && iTip >= 0) {
                        const Vec3 pRoot = ioBonePositions[static_cast<size_t>(iRoot)];
                        const Vec3 pMid  = ioBonePositions[static_cast<size_t>(iMid)];
                        const Vec3 pTip  = ioBonePositions[static_cast<size_t>(iTip)];
                        Vec3 groundedTarget = pTip;
                        groundedTarget.y = std::max(groundedTarget.y, rootOrigin.y + n.groundY);
                        auto res = SolveTwoBoneIK(pRoot, pMid, pTip, groundedTarget, n.poleVector);
                        ioBonePositions[static_cast<size_t>(iMid)] = pMid + (res.newMidPos - pMid) * n.weight;
                        ioBonePositions[static_cast<size_t>(iTip)] = pTip + (res.newEndPos - pTip) * n.weight;
                    }
                    break;
                }
                case RigNodeType::SpringBone: {
                    const i32 idx = ResolveBone(skel, n.tipRole, n.boneName);
                    if (idx >= 0) {
                        Vec3& targetPos = ioBonePositions[static_cast<size_t>(idx)];
                        if (!n.springInit) {
                            n.springPos = targetPos;
                            n.springVel = Vec3::Zero();
                            n.springInit = true;
                        }
                        Vec3 force = (targetPos - n.springPos) * n.stiffness;
                        n.springVel = (n.springVel + force * safeDt) * std::clamp(n.damping, 0.1f, 0.99f);
                        n.springPos = n.springPos + n.springVel * safeDt;
                        targetPos = targetPos + (n.springPos - targetPos) * n.weight;
                    }
                    break;
                }
                case RigNodeType::FootLock: {
                    // CEDEC Foot Locking: eliminates foot sliding by pinning contact feet with Two-Bone IK.
                    const i32 iRoot = ResolveBone(skel, n.rootRole, "");
                    const i32 iMid  = ResolveBone(skel, n.midRole, "");
                    const i32 iTip  = ResolveBone(skel, n.tipRole, n.boneName);
                    if (iRoot >= 0 && iMid >= 0 && iTip >= 0) {
                        const Vec3 pRoot = ioBonePositions[static_cast<size_t>(iRoot)];
                        const Vec3 pMid  = ioBonePositions[static_cast<size_t>(iMid)];
                        const Vec3 pTip  = ioBonePositions[static_cast<size_t>(iTip)];

                        if (!n.footLockInit) {
                            n.prevTipPos    = pTip;
                            n.lockedFootPos = pTip;
                            n.lockAlpha     = 0.0f;
                            n.footLockInit  = true;
                        }

                        const Vec3 tipVel = (pTip - n.prevTipPos) * (1.0f / safeDt);
                        const f32 horizSpeed = std::sqrt(tipVel.x * tipVel.x + tipVel.z * tipVel.z);
                        const f32 targetGroundY = rootOrigin.y + n.groundY;
                        const bool nearGround = (pTip.y <= targetGroundY + 0.12f);
                        const f32 distToLock = (pTip - n.lockedFootPos).Length();

                        if (nearGround && horizSpeed <= n.lockSpeedThreshold && distToLock <= n.maxLockDistance) {
                            if (n.lockAlpha < 0.05f) {
                                n.lockedFootPos = Vec3(pTip.x, targetGroundY, pTip.z);
                            }
                            n.lockAlpha = std::min(1.0f, n.lockAlpha + safeDt * 14.0f);
                        } else {
                            n.lockAlpha = std::max(0.0f, n.lockAlpha - safeDt * 10.0f);
                        }

                        n.prevTipPos = pTip;

                        const f32 effectiveW = n.weight * n.lockAlpha;
                        if (effectiveW > 0.001f) {
                            Vec3 ikTarget = pTip + (n.lockedFootPos - pTip) * effectiveW;
                            ikTarget.y = std::max(ikTarget.y, targetGroundY);
                            auto res = SolveTwoBoneIK(pRoot, pMid, pTip, ikTarget, n.poleVector);
                            ioBonePositions[static_cast<size_t>(iMid)] = pMid + (res.newMidPos - pMid) * effectiveW;
                            ioBonePositions[static_cast<size_t>(iTip)] = pTip + (res.newEndPos - pTip) * effectiveW;
                        }
                    }
                    break;
                }
                case RigNodeType::ProceduralLean: {
                    // CEDEC Procedural Lean / Bank: tilts upper torso into acceleration & turns.
                    const i32 idx = ResolveBone(skel, n.tipRole, n.boneName);
                    if (idx >= 0) {
                        if (!n.leanInit) {
                            n.prevRootPos      = rootOrigin;
                            n.prevRootVel      = Vec3::Zero();
                            n.smoothLeanOffset = Vec3::Zero();
                            n.leanInit         = true;
                        }
                        const Vec3 vel   = (rootOrigin - n.prevRootPos) * (1.0f / safeDt);
                        const Vec3 accel = (vel - n.prevRootVel) * (1.0f / safeDt);
                        n.prevRootPos = rootOrigin;
                        n.prevRootVel = vel;

                        const f32 maxShift = std::sin(DegToRad(std::clamp(n.maxConeDeg, 2.0f, 45.0f))) * 0.45f;
                        Vec3 desiredOffset(
                            std::clamp(accel.x * n.leanGain * 0.05f, -maxShift, maxShift),
                            0.0f,
                            std::clamp(accel.z * n.leanGain * 0.05f, -maxShift, maxShift));

                        const f32 smoothT = std::clamp(safeDt * (1.0f - std::clamp(n.damping, 0.1f, 0.96f)) * 40.0f, 0.02f, 1.0f);
                        n.smoothLeanOffset = n.smoothLeanOffset + (desiredOffset - n.smoothLeanOffset) * smoothT;
                        ioBonePositions[static_cast<size_t>(idx)] =
                            ioBonePositions[static_cast<size_t>(idx)] + n.smoothLeanOffset * n.weight;
                    }
                    break;
                }
                default:
                    break;
            }
        }
    }

    bool SaveToFile(const std::string& path) const {
        nlohmann::json j;
        j["name"] = name;
        auto& arr = j["nodes"] = nlohmann::json::array();
        for (const auto& n : nodes) {
            arr.push_back({
                { "id", n.id },
                { "type", static_cast<int>(n.type) },
                { "name", n.name },
                { "enabled", n.enabled },
                { "weight", n.weight },
                { "pos", { n.posX, n.posY } },
                { "rootRole", static_cast<int>(n.rootRole) },
                { "midRole", static_cast<int>(n.midRole) },
                { "tipRole", static_cast<int>(n.tipRole) },
                { "boneName", n.boneName },
                { "chainTag", n.chainTag },
                { "targetOffset", { n.targetOffset.x, n.targetOffset.y, n.targetOffset.z } },
                { "poleVector", { n.poleVector.x, n.poleVector.y, n.poleVector.z } },
                { "axis", { n.axis.x, n.axis.y, n.axis.z } },
                { "groundY", n.groundY },
                { "stiffness", n.stiffness },
                { "damping", n.damping },
                { "frequency", n.frequency },
                { "amplitude", n.amplitude },
                { "iterations", n.iterations },
                { "maxConeDeg", n.maxConeDeg },
                { "lockSpeedThreshold", n.lockSpeedThreshold },
                { "maxLockDistance", n.maxLockDistance },
                { "leanGain", n.leanGain }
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
            name = j.value("name", "RigGraph");
            nodes.clear();
            nextNodeId = 1;
            if (j.contains("nodes") && j["nodes"].is_array()) {
                for (const auto& jn : j["nodes"]) {
                    RigNode n;
                    n.id = jn.value("id", nextNodeId++);
                    nextNodeId = std::max(nextNodeId, n.id + 1);
                    n.type = static_cast<RigNodeType>(jn.value("type", 0));
                    n.name = jn.value("name", "RigNode");
                    n.enabled = jn.value("enabled", true);
                    n.weight = jn.value("weight", 1.0f);
                    if (jn.contains("pos") && jn["pos"].size() == 2) {
                        n.posX = jn["pos"][0];
                        n.posY = jn["pos"][1];
                    }
                    n.rootRole = static_cast<HumanoidRole>(jn.value("rootRole", 0));
                    n.midRole  = static_cast<HumanoidRole>(jn.value("midRole", 0));
                    n.tipRole  = static_cast<HumanoidRole>(jn.value("tipRole", 0));
                    n.boneName = jn.value("boneName", "");
                    n.chainTag = jn.value("chainTag", "");
                    if (jn.contains("targetOffset") && jn["targetOffset"].size() == 3)
                        n.targetOffset = Vec3(jn["targetOffset"][0], jn["targetOffset"][1], jn["targetOffset"][2]);
                    if (jn.contains("poleVector") && jn["poleVector"].size() == 3)
                        n.poleVector = Vec3(jn["poleVector"][0], jn["poleVector"][1], jn["poleVector"][2]);
                    if (jn.contains("axis") && jn["axis"].size() == 3)
                        n.axis = Vec3(jn["axis"][0], jn["axis"][1], jn["axis"][2]);
                    n.groundY    = jn.value("groundY", 0.0f);
                    n.stiffness  = jn.value("stiffness", 18.0f);
                    n.damping    = jn.value("damping", 0.85f);
                    n.frequency  = jn.value("frequency", 2.0f);
                    n.amplitude  = jn.value("amplitude", 0.06f);
                    n.iterations = jn.value("iterations", 8);
                    n.maxConeDeg = jn.value("maxConeDeg", 45.0f);
                    n.lockSpeedThreshold = jn.value("lockSpeedThreshold", 0.25f);
                    n.maxLockDistance    = jn.value("maxLockDistance", 0.35f);
                    n.leanGain           = jn.value("leanGain", 0.35f);
                    nodes.push_back(std::move(n));
                }
            }
            return true;
        } catch (...) {
            return false;
        }
    }
};

} // namespace StrataEngine::Animation
