#pragma once

#include "Core/Types.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <string>
#include <vector>

namespace StrataEngine::Animation {

enum class HumanoidRole : u8 {
    None = 0,
    Hips,
    Spine,
    Chest,
    UpperChest,
    Neck,
    Head,
    LeftShoulder,
    LeftUpperArm,
    LeftLowerArm,
    LeftHand,
    RightShoulder,
    RightUpperArm,
    RightLowerArm,
    RightHand,
    LeftUpperLeg,
    LeftLowerLeg,
    LeftFoot,
    LeftToes,
    RightUpperLeg,
    RightLowerLeg,
    RightFoot,
    RightToes,
    Count
};

inline const char* HumanoidRoleName(HumanoidRole r) noexcept {
    static constexpr const char* kNames[] = {
        "None", "Hips", "Spine", "Chest", "UpperChest", "Neck", "Head",
        "LeftShoulder", "LeftUpperArm", "LeftLowerArm", "LeftHand",
        "RightShoulder", "RightUpperArm", "RightLowerArm", "RightHand",
        "LeftUpperLeg", "LeftLowerLeg", "LeftFoot", "LeftToes",
        "RightUpperLeg", "RightLowerLeg", "RightFoot", "RightToes"
    };
    const auto idx = static_cast<size_t>(r);
    return idx < static_cast<size_t>(HumanoidRole::Count) ? kNames[idx] : "None";
}

struct SkeletonBone {
    std::string  name;
    i32          parentIndex = -1;
    Vec3         bindPos     = Vec3::Zero();
    Vec3         bindRot     = Vec3::Zero(); // Euler radians
    Vec3         bindScale   = Vec3::One();
    HumanoidRole role        = HumanoidRole::None;
    std::string  chainTag;   // Optional custom tag for non-humanoid chains (e.g. "Leg_FL", "Tail", "Turret")
    f32          minAngleDeg = -180.0f;
    f32          maxAngleDeg = 180.0f;
};

struct SkeletonAsset {
    std::string name = "StrataHumanoid";
    std::string sourcePath;
    std::vector<SkeletonBone> bones;

    i32 FindBoneByName(const std::string& boneName) const noexcept {
        for (size_t i = 0; i < bones.size(); ++i) {
            if (bones[i].name == boneName) return static_cast<i32>(i);
        }
        return -1;
    }

    i32 FindBoneByRole(HumanoidRole role) const noexcept {
        if (role == HumanoidRole::None) return -1;
        for (size_t i = 0; i < bones.size(); ++i) {
            if (bones[i].role == role) return static_cast<i32>(i);
        }
        return -1;
    }

    std::vector<i32> FindBonesByTag(const std::string& tag) const {
        std::vector<i32> out;
        if (tag.empty()) return out;
        for (size_t i = 0; i < bones.size(); ++i) {
            if (bones[i].chainTag == tag) out.push_back(static_cast<i32>(i));
        }
        return out;
    }

    // Auto-maps Mixamo (mixamorig:*), VRM/glTF Humanoid, Rigify (DEF-*), and KayKit/Quaternius names.
    u32 AutoMapHumanoidRoles() noexcept {
        auto normalize = [](std::string s) {
            std::string out;
            out.reserve(s.size());
            for (unsigned char c : s) {
                if (std::isalnum(c)) out.push_back(static_cast<char>(std::tolower(c)));
            }
            // Strip common prefixes
            const char* prefixes[] = { "mixamorig", "def", "bip01", "bip001", "valvebiped", "ccbase" };
            for (const char* p : prefixes) {
                const size_t len = std::char_traits<char>::length(p);
                if (out.rfind(p, 0) == 0 && out.size() > len) {
                    out.erase(0, len);
                }
            }
            return out;
        };

        auto has = [](const std::string& s, const char* sub) {
            return s.find(sub) != std::string::npos;
        };

        u32 mapped = 0;
        for (auto& b : bones) {
            if (b.role != HumanoidRole::None) continue;
            const std::string n = normalize(b.name);
            const bool isLeft  = has(n, "left")  || n.rfind("l", 0) == 0 && (has(n, "arm") || has(n, "leg") || has(n, "foot") || has(n, "hand") || has(n, "shoulder") || has(n, "thigh") || has(n, "shin") || has(n, "calf") || has(n, "toe")) || (n.size() >= 2 && n.substr(n.size() - 1) == "l" && (has(n, "arm") || has(n, "leg") || has(n, "foot") || has(n, "hand") || has(n, "thigh") || has(n, "shin")));
            const bool isRight = has(n, "right") || n.rfind("r", 0) == 0 && (has(n, "arm") || has(n, "leg") || has(n, "foot") || has(n, "hand") || has(n, "shoulder") || has(n, "thigh") || has(n, "shin") || has(n, "calf") || has(n, "toe")) || (n.size() >= 2 && n.substr(n.size() - 1) == "r" && (has(n, "arm") || has(n, "leg") || has(n, "foot") || has(n, "hand") || has(n, "thigh") || has(n, "shin")));

            if (n == "hips" || n == "pelvis" || n == "root" || has(n, "hips") || has(n, "pelvis")) {
                b.role = HumanoidRole::Hips;
            } else if (n == "spine" || n == "spine0" || n == "spine01") {
                b.role = HumanoidRole::Spine;
            } else if (n == "spine1" || n == "chest" || n == "spine02") {
                b.role = HumanoidRole::Chest;
            } else if (n == "spine2" || n == "upperchest" || n == "spine03") {
                b.role = HumanoidRole::UpperChest;
            } else if (has(n, "neck")) {
                b.role = HumanoidRole::Neck;
            } else if (has(n, "head") && !has(n, "top") && !has(n, "end")) {
                b.role = HumanoidRole::Head;
            } else if (has(n, "shoulder") || has(n, "clavicle")) {
                b.role = isLeft ? HumanoidRole::LeftShoulder : (isRight ? HumanoidRole::RightShoulder : HumanoidRole::None);
            } else if (has(n, "upperarm") || (has(n, "arm") && !has(n, "fore") && !has(n, "lower"))) {
                b.role = isLeft ? HumanoidRole::LeftUpperArm : (isRight ? HumanoidRole::RightUpperArm : HumanoidRole::None);
            } else if (has(n, "forearm") || has(n, "lowerarm")) {
                b.role = isLeft ? HumanoidRole::LeftLowerArm : (isRight ? HumanoidRole::RightLowerArm : HumanoidRole::None);
            } else if (has(n, "hand") || has(n, "wrist")) {
                b.role = isLeft ? HumanoidRole::LeftHand : (isRight ? HumanoidRole::RightHand : HumanoidRole::None);
            } else if (has(n, "upleg") || has(n, "upperleg") || has(n, "thigh")) {
                b.role = isLeft ? HumanoidRole::LeftUpperLeg : (isRight ? HumanoidRole::RightUpperLeg : HumanoidRole::None);
            } else if (has(n, "leg") || has(n, "lowerleg") || has(n, "shin") || has(n, "calf")) {
                b.role = isLeft ? HumanoidRole::LeftLowerLeg : (isRight ? HumanoidRole::RightLowerLeg : HumanoidRole::None);
            } else if (has(n, "foot") || has(n, "ankle")) {
                b.role = isLeft ? HumanoidRole::LeftFoot : (isRight ? HumanoidRole::RightFoot : HumanoidRole::None);
            } else if (has(n, "toe")) {
                b.role = isLeft ? HumanoidRole::LeftToes : (isRight ? HumanoidRole::RightToes : HumanoidRole::None);
            }

            if (b.role != HumanoidRole::None) ++mapped;
        }
        return mapped;
    }

    // Standard 22-bone StrataHumanoid (1.75m tall, Y-up, Z-forward, T-Pose)
    static SkeletonAsset CreateDefaultStrataHumanoid() {
        SkeletonAsset skel;
        skel.name = "StrataHumanoid_Standard";
        auto add = [&](const char* name, i32 parent, Vec3 pos, HumanoidRole role, const char* tag = "") -> i32 {
            SkeletonBone b;
            b.name = name;
            b.parentIndex = parent;
            b.bindPos = pos;
            b.role = role;
            b.chainTag = tag;
            skel.bones.push_back(std::move(b));
            return static_cast<i32>(skel.bones.size() - 1);
        };

        const i32 hips   = add("Hips",          -1,     Vec3( 0.00f, 0.95f, 0.00f), HumanoidRole::Hips,          "Core");
        const i32 spine  = add("Spine",         hips,   Vec3( 0.00f, 0.14f, 0.00f), HumanoidRole::Spine,         "Spine");
        const i32 chest  = add("Chest",         spine,  Vec3( 0.00f, 0.18f, 0.00f), HumanoidRole::Chest,         "Spine");
        const i32 neck   = add("Neck",          chest,  Vec3( 0.00f, 0.20f, 0.00f), HumanoidRole::Neck,          "Head");
        /*head*/           add("Head",          neck,   Vec3( 0.00f, 0.14f, 0.00f), HumanoidRole::Head,          "Head");

        const i32 lShldr = add("LeftShoulder",  chest,  Vec3( 0.09f, 0.14f, 0.00f), HumanoidRole::LeftShoulder,  "Arm_L");
        const i32 lUArm  = add("LeftUpperArm",  lShldr, Vec3( 0.12f, 0.00f, 0.00f), HumanoidRole::LeftUpperArm,  "Arm_L");
        const i32 lLArm  = add("LeftLowerArm",  lUArm,  Vec3( 0.28f, 0.00f, 0.00f), HumanoidRole::LeftLowerArm,  "Arm_L");
        /*lHand*/          add("LeftHand",      lLArm,  Vec3( 0.26f, 0.00f, 0.00f), HumanoidRole::LeftHand,      "Arm_L");

        const i32 rShldr = add("RightShoulder", chest,  Vec3(-0.09f, 0.14f, 0.00f), HumanoidRole::RightShoulder, "Arm_R");
        const i32 rUArm  = add("RightUpperArm", rShldr, Vec3(-0.12f, 0.00f, 0.00f), HumanoidRole::RightUpperArm, "Arm_R");
        const i32 rLArm  = add("RightLowerArm", rUArm,  Vec3(-0.28f, 0.00f, 0.00f), HumanoidRole::RightLowerArm, "Arm_R");
        /*rHand*/          add("RightHand",     rLArm,  Vec3(-0.26f, 0.00f, 0.00f), HumanoidRole::RightHand,     "Arm_R");

        const i32 lULeg  = add("LeftUpperLeg",  hips,   Vec3( 0.11f,-0.04f, 0.00f), HumanoidRole::LeftUpperLeg,  "Leg_L");
        const i32 lLLeg  = add("LeftLowerLeg",  lULeg,  Vec3( 0.00f,-0.44f, 0.00f), HumanoidRole::LeftLowerLeg,  "Leg_L");
        const i32 lFoot  = add("LeftFoot",      lLLeg,  Vec3( 0.00f,-0.43f, 0.00f), HumanoidRole::LeftFoot,      "Leg_L");
        /*lToe*/           add("LeftToes",      lFoot,  Vec3( 0.00f,-0.04f, 0.14f), HumanoidRole::LeftToes,      "Leg_L");

        const i32 rULeg  = add("RightUpperLeg", hips,   Vec3(-0.11f,-0.04f, 0.00f), HumanoidRole::RightUpperLeg, "Leg_R");
        const i32 rLLeg  = add("RightLowerLeg", rULeg,  Vec3( 0.00f,-0.44f, 0.00f), HumanoidRole::RightLowerLeg, "Leg_R");
        const i32 rFoot  = add("RightFoot",     rLLeg,  Vec3( 0.00f,-0.43f, 0.00f), HumanoidRole::RightFoot,     "Leg_R");
        /*rToe*/           add("RightToes",     rFoot,  Vec3( 0.00f,-0.04f, 0.14f), HumanoidRole::RightToes,     "Leg_R");

        return skel;
    }

    std::vector<Vec3> ComputeWorldPositions(const Vec3& rootOrigin) const {
        std::vector<Vec3> out(bones.size(), rootOrigin);
        for (size_t i = 0; i < bones.size(); ++i) {
            if (bones[i].parentIndex >= 0 && static_cast<size_t>(bones[i].parentIndex) < i) {
                out[i] = out[static_cast<size_t>(bones[i].parentIndex)] + bones[i].bindPos;
            } else {
                out[i] = rootOrigin + bones[i].bindPos;
            }
        }
        return out;
    }

    bool SaveToFile(const std::string& path) const {
        nlohmann::json j;
        j["name"] = name;
        j["sourcePath"] = sourcePath;
        auto& arr = j["bones"] = nlohmann::json::array();
        for (const auto& b : bones) {
            arr.push_back({
                { "name", b.name },
                { "parent", b.parentIndex },
                { "bindPos", { b.bindPos.x, b.bindPos.y, b.bindPos.z } },
                { "bindRot", { b.bindRot.x, b.bindRot.y, b.bindRot.z } },
                { "role", static_cast<int>(b.role) },
                { "chainTag", b.chainTag },
                { "minAngleDeg", b.minAngleDeg },
                { "maxAngleDeg", b.maxAngleDeg }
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
            name = j.value("name", "StrataHumanoid");
            sourcePath = j.value("sourcePath", "");
            bones.clear();
            if (j.contains("bones") && j["bones"].is_array()) {
                for (const auto& jb : j["bones"]) {
                    SkeletonBone b;
                    b.name = jb.value("name", "Bone");
                    b.parentIndex = jb.value("parent", -1);
                    if (jb.contains("bindPos") && jb["bindPos"].size() == 3) {
                        b.bindPos = Vec3(jb["bindPos"][0], jb["bindPos"][1], jb["bindPos"][2]);
                    }
                    if (jb.contains("bindRot") && jb["bindRot"].size() == 3) {
                        b.bindRot = Vec3(jb["bindRot"][0], jb["bindRot"][1], jb["bindRot"][2]);
                    }
                    b.role = static_cast<HumanoidRole>(jb.value("role", 0));
                    b.chainTag = jb.value("chainTag", "");
                    b.minAngleDeg = jb.value("minAngleDeg", -180.0f);
                    b.maxAngleDeg = jb.value("maxAngleDeg", 180.0f);
                    bones.push_back(std::move(b));
                }
            }
            return !bones.empty();
        } catch (...) {
            return false;
        }
    }
};

} // namespace StrataEngine::Animation
