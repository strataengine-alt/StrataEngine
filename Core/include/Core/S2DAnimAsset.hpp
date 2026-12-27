#pragma once

#include "Core/PathResolver.hpp"
#include "Core/Types.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::S2DAnim {

enum class NotifyKind : u32 {
    Signal       = 0,
    Audio        = 1,
    VFX          = 2,
    DamageHitbox = 3
};

enum class NotifyStateKind : u32 {
    HitboxWindow       = 0,
    InvulnerableFrames = 1,
    SignalRange        = 2,
    VFXTrail           = 3
};

struct AnimNotify {
    std::string name  = "Footstep_Cue";
    u32         frame = 0u;
    NotifyKind  kind  = NotifyKind::Signal;
    std::string param;
    f32         value = 1.0f;
};

struct AnimNotifyState {
    std::string     name       = "AttackHitbox";
    u32             startFrame = 1u;
    u32             endFrame   = 2u;
    NotifyStateKind kind       = NotifyStateKind::HitboxWindow;
    std::string     param;
};

struct SpriteSocket2D {
    std::string name   = "WeaponSocket";
    Vec2        offset = Vec2(0.4f, 0.9f);
};

struct DirectionalEntry {
    std::string assetPath; // .sflip.json OR .png sprite sheet
    bool        flipX    = false;
    u32         gridCols = 4u;
    u32         gridRows = 1u;
};

struct AnimSequence {
    std::string                   name                   = "Idle";
    f32                           fps                    = 8.0f;
    bool                          loop                   = true;
    u32                           frameCount             = 4u;
    bool                          multiDirectional       = true;
    u32                           directionCount         = 4u;   // 4 (diamond) or 8 (octagon)
    f32                           directionAngleOffsetDeg = 0.0f;
    std::vector<DirectionalEntry> directions;
    std::vector<AnimNotify>       notifies;
    std::vector<AnimNotifyState>  notifyStates;
    std::vector<SpriteSocket2D>   sockets;

    void EnsureDirections() {
        const u32 target = multiDirectional ? ((directionCount == 8u) ? 8u : 4u) : 1u;
        if (directions.size() < target) directions.resize(target);
        if (directions.size() > target) directions.resize(target);
    }

    // Exact S2DAnim directional compass sector resolution (0 = Up/North, clockwise)
    u32 ResolveSector(const Vec2& dir) const noexcept {
        if (!multiDirectional || directionCount <= 1u) return 0u;
        const u32 n = (directionCount == 8u) ? 8u : 4u;
        if (std::abs(dir.x) < 1e-4f && std::abs(dir.y) < 1e-4f) return 0u;
        f32 deg = RadToDeg(std::atan2(dir.x, dir.y)) - directionAngleOffsetDeg;
        while (deg < 0.0f) deg += 360.0f;
        while (deg >= 360.0f) deg -= 360.0f;
        const f32 sectorSpan = 360.0f / static_cast<f32>(n);
        const u32 idx = static_cast<u32>(std::floor((deg + sectorSpan * 0.5f) / sectorSpan)) % n;
        return idx;
    }
};

struct AnimSourceAsset {
    std::string               name = "Hero_AnimSource";
    std::vector<AnimSequence> sequences;

    const AnimSequence* FindSequence(const std::string& seqName) const noexcept {
        for (const auto& s : sequences) if (s.name == seqName) return &s;
        return sequences.empty() ? nullptr : &sequences.front();
    }

    static AnimSourceAsset BuildDefaultPreset(const std::string& texPath = "") {
        AnimSourceAsset src{};
        src.name = "Hero_AnimSource";

        auto addSeq = [&](const char* nm, f32 fps, bool loop, bool multiDir, u32 nDirs) {
            AnimSequence s{};
            s.name             = nm;
            s.fps              = fps;
            s.loop             = loop;
            s.frameCount       = 4u;
            s.multiDirectional = multiDir;
            s.directionCount   = nDirs;
            s.EnsureDirections();
            for (u32 i = 0; i < s.directions.size(); ++i) {
                s.directions[i].assetPath = texPath;
                s.directions[i].gridCols  = 4u;
                s.directions[i].gridRows  = 1u;
                if (nDirs == 4u && i == 3u) s.directions[i].flipX = true; // Left mirrors Right by default
            }
            src.sequences.push_back(std::move(s));
        };

        addSeq("Idle",     4.0f,  true,  true, 4u);
        addSeq("Run",      10.0f, true,  true, 4u);
        addSeq("JumpRise", 8.0f,  false, true, 4u);
        addSeq("Fall",     8.0f,  true,  true, 4u);
        addSeq("Attack",   12.0f, false, true, 4u);
        addSeq("Death",    6.0f,  false, false, 1u);

        // Add S2DAnim example notifies on Run (footsteps) & Attack (hitbox window)
        src.sequences[1].notifies.push_back({ "S_Footstep_1_Cue", 1u, NotifyKind::Signal, "Footstep", 1.0f });
        src.sequences[1].notifies.push_back({ "S_Footstep_2_Cue", 3u, NotifyKind::Signal, "Footstep", 1.0f });
        src.sequences[4].notifyStates.push_back({ "MeleeHitbox", 1u, 2u, NotifyStateKind::HitboxWindow, "Sword" });
        src.sequences[4].sockets.push_back({ "WeaponSocket", Vec2(0.45f, 0.95f) });
        return src;
    }

    bool SaveToFile(const std::string& path) const {
        if (path.empty()) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path p(path);
        if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);

        nlohmann::json j;
        j["version"] = 1;
        j["name"]    = name;
        nlohmann::json seqArr = nlohmann::json::array();
        for (const auto& s : sequences) {
            nlohmann::json dirArr = nlohmann::json::array();
            for (const auto& d : s.directions) {
                dirArr.push_back({ {"assetPath", d.assetPath}, {"flipX", d.flipX}, {"gridCols", d.gridCols}, {"gridRows", d.gridRows} });
            }
            nlohmann::json notArr = nlohmann::json::array();
            for (const auto& n : s.notifies) {
                notArr.push_back({ {"name", n.name}, {"frame", n.frame}, {"kind", static_cast<u32>(n.kind)}, {"param", n.param}, {"value", n.value} });
            }
            nlohmann::json nsArr = nlohmann::json::array();
            for (const auto& ns : s.notifyStates) {
                nsArr.push_back({ {"name", ns.name}, {"startFrame", ns.startFrame}, {"endFrame", ns.endFrame}, {"kind", static_cast<u32>(ns.kind)}, {"param", ns.param} });
            }
            nlohmann::json skArr = nlohmann::json::array();
            for (const auto& sk : s.sockets) {
                skArr.push_back({ {"name", sk.name}, {"offset", { sk.offset.x, sk.offset.y }} });
            }
            seqArr.push_back({
                {"name", s.name}, {"fps", s.fps}, {"loop", s.loop}, {"frameCount", s.frameCount},
                {"multiDirectional", s.multiDirectional}, {"directionCount", s.directionCount},
                {"directionAngleOffsetDeg", s.directionAngleOffsetDeg},
                {"directions", dirArr}, {"notifies", notArr}, {"notifyStates", nsArr}, {"sockets", skArr}
            });
        }
        j["sequences"] = std::move(seqArr);
        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << j.dump(2);
        return true;
    }

    bool LoadFromFile(const std::string& path) {
        if (path.empty()) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path resolved(path);
        if (!fs::exists(resolved, ec)) {
            fs::path pExe    = Core::PathResolver::GetExecutableDir() / resolved;
            fs::path pRoot   = Core::PathResolver::GetProjectRoot() / resolved;
            fs::path pEngine = Core::PathResolver::GetEngineRoot() / resolved;
            if (fs::exists(pExe, ec)) resolved = pExe;
            else if (fs::exists(pRoot, ec)) resolved = pRoot;
            else if (fs::exists(pEngine, ec)) resolved = pEngine;
        }
        std::ifstream in(resolved);
        if (!in.is_open()) return false;
        try {
            nlohmann::json j;
            in >> j;
            AnimSourceAsset a{};
            a.name = j.value("name", "AnimSource");
            if (j.contains("sequences") && j["sequences"].is_array()) {
                for (const auto& sj : j["sequences"]) {
                    AnimSequence s{};
                    s.name                    = sj.value("name", "Seq");
                    s.fps                     = sj.value("fps", 8.0f);
                    s.loop                    = sj.value("loop", true);
                    s.frameCount              = std::max(1u, sj.value("frameCount", 4u));
                    s.multiDirectional        = sj.value("multiDirectional", true);
                    s.directionCount          = sj.value("directionCount", 4u);
                    s.directionAngleOffsetDeg = sj.value("directionAngleOffsetDeg", 0.0f);
                    if (sj.contains("directions") && sj["directions"].is_array()) {
                        for (const auto& dj : sj["directions"]) {
                            DirectionalEntry d{};
                            d.assetPath = dj.value("assetPath", "");
                            d.flipX     = dj.value("flipX", false);
                            d.gridCols  = std::max(1u, dj.value("gridCols", 4u));
                            d.gridRows  = std::max(1u, dj.value("gridRows", 1u));
                            s.directions.push_back(std::move(d));
                        }
                    }
                    s.EnsureDirections();
                    if (sj.contains("notifies") && sj["notifies"].is_array()) {
                        for (const auto& nj : sj["notifies"]) {
                            s.notifies.push_back({
                                nj.value("name", "Notify"), nj.value("frame", 0u),
                                static_cast<NotifyKind>(nj.value("kind", 0u)),
                                nj.value("param", ""), nj.value("value", 1.0f)
                            });
                        }
                    }
                    if (sj.contains("notifyStates") && sj["notifyStates"].is_array()) {
                        for (const auto& nsj : sj["notifyStates"]) {
                            s.notifyStates.push_back({
                                nsj.value("name", "NotifyState"), nsj.value("startFrame", 0u), nsj.value("endFrame", 1u),
                                static_cast<NotifyStateKind>(nsj.value("kind", 0u)), nsj.value("param", "")
                            });
                        }
                    }
                    if (sj.contains("sockets") && sj["sockets"].is_array()) {
                        for (const auto& skj : sj["sockets"]) {
                            SpriteSocket2D sk{};
                            sk.name = skj.value("name", "Socket");
                            if (skj.contains("offset") && skj["offset"].size() == 2)
                                sk.offset = Vec2(skj["offset"][0], skj["offset"][1]);
                            s.sockets.push_back(std::move(sk));
                        }
                    }
                    a.sequences.push_back(std::move(s));
                }
            }
            *this = std::move(a);
            return true;
        } catch (...) {
            return false;
        }
    }
};

enum class StateNodeKind : u32 {
    State      = 0,
    Conduit    = 1,
    JumpTarget = 2
};

enum class TransitionCondKind : u32 {
    SpeedGreater      = 0,
    SpeedLessEqual    = 1,
    VelocityYGreater  = 2,
    VelocityYLess     = 3,
    IsGrounded        = 4,
    NotGrounded       = 5,
    AnimFinished      = 6,
    ActionPressed     = 7,
    Always            = 8
};

struct StateNode {
    u32           id           = 1u;
    std::string   name         = "Idle";
    std::string   sequenceName = "Idle";
    StateNodeKind kind         = StateNodeKind::State;
    Vec2          pos          = Vec2(120.0f, 180.0f);
    f32           playRate     = 1.0f;
    bool          loop         = true;
};

struct TransitionRule {
    u32                id                   = 1u;
    u32                fromStateId          = 0u;
    u32                toStateId            = 0u;
    TransitionCondKind condKind             = TransitionCondKind::SpeedGreater;
    f32                threshold            = 0.25f;
    std::string        param;
    std::string        transitionalSequence; // Optional bridge animation (S2DAnim Transitional State)
};

struct StateMachineData {
    std::string                 name         = "Locomotion";
    u32                         entryStateId = 1u;
    u32                         nextId       = 10u;
    std::vector<StateNode>      states;
    std::vector<TransitionRule> transitions;

    const StateNode* FindState(u32 id) const noexcept {
        for (const auto& s : states) if (s.id == id) return &s;
        return nullptr;
    }
    const StateNode* FindStateByName(const std::string& nm) const noexcept {
        for (const auto& s : states) if (s.name == nm) return &s;
        return nullptr;
    }
};

struct AnimLogicGraphAsset {
    std::string      name                    = "ABP_Hero2D";
    std::string      animSourcePath;
    StateMachineData stateMachine;
    std::string      overrideSlotName        = "DefaultSlot";
    bool             useDirectionality       = true;
    bool             ignoreTimeDilation      = false;
    bool             allowTransitionalStates = true;
    f32              playbackRate            = 1.0f;

    static AnimLogicGraphAsset BuildDefaultLocomotion(const std::string& srcPath = "") {
        AnimLogicGraphAsset bp{};
        bp.name           = "ABP_Hero2D";
        bp.animSourcePath = srcPath;
        auto& sm          = bp.stateMachine;
        sm.name           = "Locomotion";
        sm.entryStateId   = 1u;
        sm.nextId         = 20u;

        sm.states = {
            { 1u, "Idle",     "Idle",     StateNodeKind::State,      Vec2(140.0f, 210.0f), 1.0f, true  },
            { 2u, "Run",      "Run",      StateNodeKind::State,      Vec2(390.0f, 210.0f), 1.0f, true  },
            { 3u, "JumpRise", "JumpRise", StateNodeKind::State,      Vec2(140.0f,  55.0f), 1.0f, false },
            { 4u, "Fall",     "Fall",     StateNodeKind::State,      Vec2(390.0f,  55.0f), 1.0f, true  },
            { 5u, "Death",    "Death",    StateNodeKind::JumpTarget, Vec2(620.0f, 130.0f), 1.0f, false }
        };
        sm.transitions = {
            { 10u, 1u, 2u, TransitionCondKind::SpeedGreater,     0.25f, "", "" },
            { 11u, 2u, 1u, TransitionCondKind::SpeedLessEqual,   0.25f, "", "" },
            { 12u, 1u, 3u, TransitionCondKind::VelocityYGreater, 0.50f, "", "" },
            { 13u, 2u, 3u, TransitionCondKind::VelocityYGreater, 0.50f, "", "" },
            { 14u, 3u, 4u, TransitionCondKind::VelocityYLess,   -0.25f, "", "" },
            { 15u, 4u, 1u, TransitionCondKind::IsGrounded,       0.0f,  "", "" }
        };
        return bp;
    }

    bool SaveToFile(const std::string& path) const {
        if (path.empty()) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path p(path);
        if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);

        nlohmann::json j;
        j["version"]                 = 1;
        j["name"]                    = name;
        j["animSourcePath"]          = animSourcePath;
        j["overrideSlotName"]        = overrideSlotName;
        j["useDirectionality"]       = useDirectionality;
        j["ignoreTimeDilation"]      = ignoreTimeDilation;
        j["allowTransitionalStates"] = allowTransitionalStates;
        j["playbackRate"]            = playbackRate;

        nlohmann::json stArr = nlohmann::json::array();
        for (const auto& s : stateMachine.states) {
            stArr.push_back({
                {"id", s.id}, {"name", s.name}, {"sequenceName", s.sequenceName},
                {"kind", static_cast<u32>(s.kind)}, {"pos", { s.pos.x, s.pos.y }},
                {"playRate", s.playRate}, {"loop", s.loop}
            });
        }
        nlohmann::json trArr = nlohmann::json::array();
        for (const auto& t : stateMachine.transitions) {
            trArr.push_back({
                {"id", t.id}, {"fromStateId", t.fromStateId}, {"toStateId", t.toStateId},
                {"condKind", static_cast<u32>(t.condKind)}, {"threshold", t.threshold},
                {"param", t.param}, {"transitionalSequence", t.transitionalSequence}
            });
        }
        j["stateMachine"] = {
            {"name", stateMachine.name}, {"entryStateId", stateMachine.entryStateId},
            {"nextId", stateMachine.nextId}, {"states", stArr}, {"transitions", trArr}
        };

        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << j.dump(2);
        return true;
    }

    bool LoadFromFile(const std::string& path) {
        if (path.empty()) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path resolved(path);
        if (!fs::exists(resolved, ec)) {
            fs::path pExe    = Core::PathResolver::GetExecutableDir() / resolved;
            fs::path pRoot   = Core::PathResolver::GetProjectRoot() / resolved;
            fs::path pEngine = Core::PathResolver::GetEngineRoot() / resolved;
            if (fs::exists(pExe, ec)) resolved = pExe;
            else if (fs::exists(pRoot, ec)) resolved = pRoot;
            else if (fs::exists(pEngine, ec)) resolved = pEngine;
        }
        std::ifstream in(resolved);
        if (!in.is_open()) return false;
        try {
            nlohmann::json j;
            in >> j;
            AnimLogicGraphAsset bp{};
            bp.name                    = j.value("name", "ABP_2D");
            bp.animSourcePath          = j.value("animSourcePath", "");
            bp.overrideSlotName        = j.value("overrideSlotName", "DefaultSlot");
            bp.useDirectionality       = j.value("useDirectionality", true);
            bp.ignoreTimeDilation      = j.value("ignoreTimeDilation", false);
            bp.allowTransitionalStates = j.value("allowTransitionalStates", true);
            bp.playbackRate            = j.value("playbackRate", 1.0f);
            if (j.contains("stateMachine") && j["stateMachine"].is_object()) {
                const auto& smj = j["stateMachine"];
                bp.stateMachine.name         = smj.value("name", "Locomotion");
                bp.stateMachine.entryStateId = smj.value("entryStateId", 1u);
                bp.stateMachine.nextId       = smj.value("nextId", 20u);
                if (smj.contains("states") && smj["states"].is_array()) {
                    for (const auto& sj : smj["states"]) {
                        StateNode s{};
                        s.id           = sj.value("id", 1u);
                        s.name         = sj.value("name", "State");
                        s.sequenceName = sj.value("sequenceName", "Idle");
                        s.kind         = static_cast<StateNodeKind>(sj.value("kind", 0u));
                        if (sj.contains("pos") && sj["pos"].size() == 2) s.pos = Vec2(sj["pos"][0], sj["pos"][1]);
                        s.playRate     = sj.value("playRate", 1.0f);
                        s.loop         = sj.value("loop", true);
                        bp.stateMachine.states.push_back(std::move(s));
                    }
                }
                if (smj.contains("transitions") && smj["transitions"].is_array()) {
                    for (const auto& tj : smj["transitions"]) {
                        bp.stateMachine.transitions.push_back({
                            tj.value("id", 1u), tj.value("fromStateId", 0u), tj.value("toStateId", 0u),
                            static_cast<TransitionCondKind>(tj.value("condKind", 0u)),
                            tj.value("threshold", 0.25f), tj.value("param", ""), tj.value("transitionalSequence", "")
                        });
                    }
                }
            }
            *this = std::move(bp);
            return true;
        } catch (...) {
            return false;
        }
    }
};

class S2DAnimAssetCache {
public:
    static S2DAnimAssetCache& Get() noexcept {
        static S2DAnimAssetCache inst;
        return inst;
    }

    const AnimSourceAsset* GetSource(const std::string& path) {
        if (path.empty()) return nullptr;
        auto it = sources_.find(path);
        if (it != sources_.end()) return &it->second;
        AnimSourceAsset a{};
        if (!a.LoadFromFile(path)) return nullptr;
        return &sources_.emplace(path, std::move(a)).first->second;
    }

    const AnimLogicGraphAsset* GetLogicGraph(const std::string& path) {
        if (path.empty()) return nullptr;
        auto it = LogicGraphs_.find(path);
        if (it != LogicGraphs_.end()) return &it->second;
        AnimLogicGraphAsset bp{};
        if (!bp.LoadFromFile(path)) return nullptr;
        return &LogicGraphs_.emplace(path, std::move(bp)).first->second;
    }

    void InvalidateSource(const std::string& path)    { sources_.erase(path); }
    void InvalidateLogicGraph(const std::string& path) { LogicGraphs_.erase(path); }
    void Clear() { sources_.clear(); LogicGraphs_.clear(); }

private:
    std::unordered_map<std::string, AnimSourceAsset>    sources_;
    std::unordered_map<std::string, AnimLogicGraphAsset> LogicGraphs_;
};

struct S2DAnimEditorRequest {
    std::string pendingSourcePath;
    std::string pendingLogicGraphPath;
    bool        focusRequested = false;

    static S2DAnimEditorRequest& Get() noexcept {
        static S2DAnimEditorRequest inst;
        return inst;
    }

    void Open(const std::string& srcPath, const std::string& bpPath) {
        pendingSourcePath    = srcPath;
        pendingLogicGraphPath = bpPath;
        focusRequested       = true;
    }
    void OpenSource(const std::string& srcPath) {
        pendingSourcePath = srcPath;
        focusRequested    = true;
    }
    void OpenLogicGraph(const std::string& bpPath) {
        pendingLogicGraphPath = bpPath;
        focusRequested       = true;
    }
};

// Reusable S2D Character Preset (.schar2d.json): saves Sprite2D + S2D Anim Controller settings
// so ready-made characters can be assigned in 1 click or randomized across enemies!
struct Character2DPresetAsset {
    std::string name              = "Character2D";
    std::string animSourcePath;     // .sanimsrc.json
    std::string animLogicGraphPath;  // .sanimbp.json
    std::string flipbookPath;       // .sflip.json (optional fallback)
    std::string texturePath;        // .png (optional fallback)
    Vec2        size              = Vec2(1.9f, 1.9f);
    Vec2        pivot             = Vec2(0.5f, 0.0f);
    f32         groundOffsetY     = 0.0f;
    f32         alphaCutoff       = 0.35f;
    u32         gridCols          = 4u;
    u32         gridRows          = 1u;
    f32         fps               = 8.0f;
    u32         billboardMode     = 1u;
    bool        pixelPerfect      = false;
    bool        litPbr            = true;
    bool        castShadow        = true;
    f32         playbackRate      = 1.0f;
    Vec4        tint              = Vec4(1.0f, 1.0f, 1.0f, 1.0f);

    bool SaveToFile(const std::string& path) const {
        if (path.empty()) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path p(path);
        if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
        nlohmann::json j = {
            {"version", 1},
            {"name", name},
            {"animSourcePath", animSourcePath},
            {"animLogicGraphPath", animLogicGraphPath},
            {"flipbookPath", flipbookPath},
            {"texturePath", texturePath},
            {"size", { size.x, size.y }},
            {"pivot", { pivot.x, pivot.y }},
            {"groundOffsetY", groundOffsetY},
            {"alphaCutoff", alphaCutoff},
            {"gridCols", gridCols},
            {"gridRows", gridRows},
            {"fps", fps},
            {"billboardMode", billboardMode},
            {"pixelPerfect", pixelPerfect},
            {"litPbr", litPbr},
            {"castShadow", castShadow},
            {"playbackRate", playbackRate},
            {"tint", { tint.x, tint.y, tint.z, tint.w }}
        };
        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << j.dump(2);
        return true;
    }

    bool LoadFromFile(const std::string& path) {
        if (path.empty()) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path resolved(path);
        if (!fs::exists(resolved, ec)) {
            fs::path pExe    = Core::PathResolver::GetExecutableDir() / resolved;
            fs::path pRoot   = Core::PathResolver::GetProjectRoot() / resolved;
            fs::path pEngine = Core::PathResolver::GetEngineRoot() / resolved;
            if (fs::exists(pExe, ec)) resolved = pExe;
            else if (fs::exists(pRoot, ec)) resolved = pRoot;
            else if (fs::exists(pEngine, ec)) resolved = pEngine;
        }
        std::ifstream in(resolved);
        if (!in.is_open()) return false;
        try {
            nlohmann::json j;
            in >> j;
            Character2DPresetAsset a{};
            a.name              = j.value("name", "Character2D");
            a.animSourcePath    = j.value("animSourcePath", "");
            a.animLogicGraphPath = j.value("animLogicGraphPath", "");
            a.flipbookPath      = j.value("flipbookPath", "");
            a.texturePath       = j.value("texturePath", "");
            if (j.contains("size") && j["size"].size() == 2)   a.size  = Vec2(j["size"][0], j["size"][1]);
            if (j.contains("pivot") && j["pivot"].size() == 2) a.pivot = Vec2(j["pivot"][0], j["pivot"][1]);
            if (j.contains("tint") && j["tint"].size() == 4)   a.tint  = Vec4(j["tint"][0], j["tint"][1], j["tint"][2], j["tint"][3]);
            a.groundOffsetY = j.value("groundOffsetY", 0.0f);
            a.alphaCutoff   = j.value("alphaCutoff", 0.35f);
            a.gridCols      = std::max(1u, j.value("gridCols", 4u));
            a.gridRows      = std::max(1u, j.value("gridRows", 1u));
            a.fps           = j.value("fps", 8.0f);
            a.billboardMode = j.value("billboardMode", 1u);
            a.pixelPerfect  = j.value("pixelPerfect", false);
            a.litPbr        = j.value("litPbr", true);
            a.castShadow    = j.value("castShadow", true);
            a.playbackRate  = j.value("playbackRate", 1.0f);
            *this = std::move(a);
            return true;
        } catch (...) {
            return false;
        }
    }
};

} // namespace StrataEngine::S2DAnim
