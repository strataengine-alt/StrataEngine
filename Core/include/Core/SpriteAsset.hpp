#pragma once

#include "Core/ECS.hpp"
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

namespace StrataEngine::Sprites {

struct SpriteFrame {
    Vec2 uvMin    = Vec2(0.0f, 0.0f);
    Vec2 uvMax    = Vec2(1.0f, 1.0f);
    f32  duration = 0.1f; // seconds (0 = use clip FPS)
};

struct FlipbookClip {
    std::string              name = "Idle";
    f32                      fps  = 10.0f;
    bool                     loop = true;
    // Optional per-clip Sprite Sheet (each state can have its own image + grid).
    // Empty texturePath / 0 grid = inherit the FlipbookAsset default (backward compatible).
    std::string              texturePath;
    u32                      gridCols       = 0u;
    u32                      gridRows       = 0u;
    Vec2                     worldSize      = Vec2(0.0f, 0.0f); // <=0 = inherit asset worldSize or auto-calc from pixels
    bool                     autoPixelScale = true;             // Keep Character Scale (Auto) from frame pixel size / PPU
    std::vector<SpriteFrame> frames;
};

struct FlipbookAsset {
    std::string               name          = "NewFlipbook";
    std::string               texturePath;
    u32                       gridCols      = 4u;
    u32                       gridRows      = 1u;
    f32                       pixelsPerUnit = 16.0f;            // Pixel Scale Lock: pixels per 1.0 meter
    Vec2                      pivot         = Vec2(0.5f, 0.0f);
    Vec2                      worldSize     = Vec2(1.6f, 1.6f);
    std::vector<FlipbookClip> clips;

    const FlipbookClip* FindClip(const std::string& clipName) const noexcept {
        for (const auto& c : clips) {
            if (c.name == clipName) return &c;
        }
        return clips.empty() ? nullptr : &clips.front();
    }

    const std::string& TextureForClip(const FlipbookClip* c) const noexcept {
        return (c && !c->texturePath.empty()) ? c->texturePath : texturePath;
    }
    u32 ColsForClip(const FlipbookClip* c) const noexcept {
        return (c && c->gridCols > 0u) ? c->gridCols : std::max(1u, gridCols);
    }
    u32 RowsForClip(const FlipbookClip* c) const noexcept {
        return (c && c->gridRows > 0u) ? c->gridRows : std::max(1u, gridRows);
    }
    Vec2 WorldSizeForClip(const FlipbookClip* c, u32 texW = 0u, u32 texH = 0u) const noexcept {
        if (c && c->autoPixelScale && texW > 0u && texH > 0u) {
            const f32 ppu    = std::max(1.0f, pixelsPerUnit);
            const f32 frameW = static_cast<f32>(texW) / static_cast<f32>(ColsForClip(c));
            const f32 frameH = static_cast<f32>(texH) / static_cast<f32>(RowsForClip(c));
            return Vec2(std::max(0.05f, frameW / ppu), std::max(0.05f, frameH / ppu));
        }
        if (c && c->worldSize.x > 0.01f && c->worldSize.y > 0.01f) {
            return c->worldSize;
        }
        return worldSize;
    }
};

inline std::vector<SpriteFrame> SliceGridFrames(u32 cols, u32 rows, u32 startCell, u32 frameCount, f32 fps = 10.0f) {
    cols = std::max(1u, cols);
    rows = std::max(1u, rows);
    const u32 total = cols * rows;
    if (frameCount == 0u) frameCount = total;
    const f32 du = 1.0f / static_cast<f32>(cols);
    const f32 dv = 1.0f / static_cast<f32>(rows);
    const f32 dur = 1.0f / std::max(fps, 0.1f);

    std::vector<SpriteFrame> out;
    out.reserve(frameCount);
    for (u32 i = 0; i < frameCount; ++i) {
        const u32 cell = (startCell + i) % total;
        const u32 col  = cell % cols;
        const u32 row  = cell / cols;
        SpriteFrame f{};
        f.uvMin    = Vec2(static_cast<f32>(col) * du, static_cast<f32>(row) * dv);
        f.uvMax    = Vec2(static_cast<f32>(col + 1u) * du, static_cast<f32>(row + 1u) * dv);
        f.duration = dur;
        out.push_back(f);
    }
    return out;
}

inline bool SaveFlipbookToFile(const FlipbookAsset& asset, const std::string& path) {
    if (path.empty()) return false;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);

    nlohmann::json j;
    j["version"]     = 1;
    j["name"]        = asset.name.empty() ? p.stem().string() : asset.name;
    j["texturePath"] = asset.texturePath;
    j["gridCols"]      = std::max(1u, asset.gridCols);
    j["gridRows"]      = std::max(1u, asset.gridRows);
    j["pixelsPerUnit"] = std::max(1.0f, asset.pixelsPerUnit);
    j["pivot"]         = { asset.pivot.x, asset.pivot.y };
    j["worldSize"]   = { asset.worldSize.x, asset.worldSize.y };

    nlohmann::json clipsArr = nlohmann::json::array();
    for (const auto& c : asset.clips) {
        nlohmann::json framesArr = nlohmann::json::array();
        for (const auto& f : c.frames) {
            framesArr.push_back({
                {"uvMin",    { f.uvMin.x, f.uvMin.y }},
                {"uvMax",    { f.uvMax.x, f.uvMax.y }},
                {"duration", f.duration}
            });
        }
        nlohmann::json cj = {
            {"name",   c.name},
            {"fps",    c.fps},
            {"loop",   c.loop},
            {"frames", std::move(framesArr)}
        };
        if (!c.texturePath.empty()) cj["texturePath"] = c.texturePath;
        if (c.gridCols > 0u)        cj["gridCols"]    = c.gridCols;
        if (c.gridRows > 0u)        cj["gridRows"]    = c.gridRows;
        cj["autoPixelScale"] = c.autoPixelScale;
        if (c.worldSize.x > 0.01f && c.worldSize.y > 0.01f) {
            cj["worldSize"] = { c.worldSize.x, c.worldSize.y };
        }
        clipsArr.push_back(std::move(cj));
    }
    j["clips"] = std::move(clipsArr);

    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << j.dump(2);
    return true;
}

inline bool LoadFlipbookFromFile(const std::string& path, FlipbookAsset& outAsset) {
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
        FlipbookAsset a{};
        a.name        = j.value("name", std::filesystem::path(path).stem().string());
        a.texturePath = j.value("texturePath", "");
        a.gridCols      = std::max(1u, j.value("gridCols", 1u));
        a.gridRows      = std::max(1u, j.value("gridRows", 1u));
        a.pixelsPerUnit = std::max(1.0f, j.value("pixelsPerUnit", 16.0f));
        if (j.contains("pivot") && j["pivot"].is_array() && j["pivot"].size() == 2) {
            a.pivot = Vec2(j["pivot"][0], j["pivot"][1]);
        }
        if (j.contains("worldSize") && j["worldSize"].is_array() && j["worldSize"].size() == 2) {
            a.worldSize = Vec2(j["worldSize"][0], j["worldSize"][1]);
        }
        if (j.contains("clips") && j["clips"].is_array()) {
            for (const auto& cj : j["clips"]) {
                FlipbookClip c{};
                c.name = cj.value("name", "Idle");
                c.fps  = std::max(0.1f, cj.value("fps", 10.0f));
                c.loop = cj.value("loop", true);
                c.texturePath    = cj.value("texturePath", "");
                c.gridCols       = cj.value("gridCols", 0u);
                c.gridRows       = cj.value("gridRows", 0u);
                c.autoPixelScale = cj.value("autoPixelScale", true);
                if (cj.contains("worldSize") && cj["worldSize"].is_array() && cj["worldSize"].size() == 2) {
                    c.worldSize = Vec2(cj["worldSize"][0], cj["worldSize"][1]);
                }
                if (cj.contains("frames") && cj["frames"].is_array()) {
                    for (const auto& fj : cj["frames"]) {
                        SpriteFrame f{};
                        if (fj.contains("uvMin") && fj["uvMin"].is_array() && fj["uvMin"].size() == 2)
                            f.uvMin = Vec2(fj["uvMin"][0], fj["uvMin"][1]);
                        if (fj.contains("uvMax") && fj["uvMax"].is_array() && fj["uvMax"].size() == 2)
                            f.uvMax = Vec2(fj["uvMax"][0], fj["uvMax"][1]);
                        f.duration = fj.value("duration", 1.0f / c.fps);
                        c.frames.push_back(f);
                    }
                }
                if (!c.frames.empty()) a.clips.push_back(std::move(c));
            }
        }
        outAsset = std::move(a);
        return true;
    } catch (...) {
        return false;
    }
}

class FlipbookCache {
public:
    static FlipbookCache& Get() noexcept {
        static FlipbookCache inst;
        return inst;
    }

    const FlipbookAsset* GetOrLoad(const std::string& path) {
        if (path.empty()) return nullptr;
        auto it = cache_.find(path);
        if (it != cache_.end()) return &it->second;
        FlipbookAsset loaded{};
        if (!LoadFlipbookFromFile(path, loaded)) return nullptr;
        auto [ins, ok] = cache_.emplace(path, std::move(loaded));
        return &ins->second;
    }

    void Invalidate(const std::string& path) { cache_.erase(path); }
    void Clear() { cache_.clear(); }

private:
    std::unordered_map<std::string, FlipbookAsset> cache_;
};

// Shared animation ticker used by both Editor (Edit/Play) and StrataRuntime.exe
inline void UpdateSprite2DAnimations(entt::registry* reg, f32 dt) noexcept {
    if (!reg || dt <= 0.0f) return;
    dt = std::min(dt, 0.1f);

    for (auto [entity, sp] : reg->view<Sprite2DComponent>().each()) {
        if (!sp.visible) continue;
        if (const auto* zd = reg->try_get<S2DAnimAnimComponent>(entity); zd && zd->enabled) {
            continue; // Driven by S2DAnimRuntime
        }

        if (!sp.flipbookPath.empty()) {
            if (const auto* fb = FlipbookCache::Get().GetOrLoad(sp.flipbookPath)) {
                if (const auto* clip = fb->FindClip(sp.activeClip); clip && !clip->frames.empty()) {
                    // The active clip's own sheet (or the flipbook default) always drives the sprite texture
                    const std::string& clipTex = fb->TextureForClip(clip);
                    if (!clipTex.empty() && sp.texturePath != clipTex) {
                        sp.texturePath = clipTex;
                    }
                    if (!clip->autoPixelScale && clip->worldSize.x > 0.01f && clip->worldSize.y > 0.01f) {
                        sp.size = clip->worldSize;
                    }
                    const u32 count = static_cast<u32>(clip->frames.size());
                    if (sp.currentFrame >= count) sp.currentFrame = 0u;

                    if (sp.playing && count > 1u) {
                        const f32 frameDur = (clip->frames[sp.currentFrame].duration > 1e-4f)
                            ? clip->frames[sp.currentFrame].duration
                            : (1.0f / std::max(clip->fps, 0.1f));
                        sp.animTimer += dt;
                        if (sp.animTimer >= frameDur) {
                            sp.animTimer -= frameDur;
                            if (sp.currentFrame + 1u < count) {
                                sp.currentFrame++;
                            } else if (clip->loop && sp.loop) {
                                sp.currentFrame = 0u;
                            } else {
                                sp.playing = false;
                            }
                        }
                    }

                    const auto& fr = clip->frames[sp.currentFrame];
                    sp.uvMin = fr.uvMin;
                    sp.uvMax = fr.uvMax;
                    continue;
                }
            }
        }

        // Direct grid-sliced Sprite Sheet playback (no .sflip.json required!)
        const u32 cols  = std::max(1u, sp.gridCols);
        const u32 rows  = std::max(1u, sp.gridRows);
        const u32 total = cols * rows;
        if (sp.currentFrame >= total) sp.currentFrame = 0u;

        if (sp.playing && total > 1u) {
            const f32 frameDur = 1.0f / std::max(sp.fps, 0.1f);
            sp.animTimer += dt;
            if (sp.animTimer >= frameDur) {
                sp.animTimer = std::fmod(sp.animTimer, frameDur);
                if (sp.currentFrame + 1u < total) {
                    sp.currentFrame++;
                } else if (sp.loop) {
                    sp.currentFrame = 0u;
                } else {
                    sp.playing = false;
                }
            }
        }

        const u32 c = sp.currentFrame % cols;
        const u32 r = sp.currentFrame / cols;
        const f32 du = 1.0f / static_cast<f32>(cols);
        const f32 dv = 1.0f / static_cast<f32>(rows);
        sp.uvMin = Vec2(static_cast<f32>(c) * du, static_cast<f32>(r) * dv);
        sp.uvMax = Vec2(static_cast<f32>(c + 1u) * du, static_cast<f32>(r + 1u) * dv);
    }
}

struct SpriteEditorRequest {
    std::string pendingFlipbookPath;
    std::string pendingTexturePath;
    bool        focusRequested = false;

    static SpriteEditorRequest& Get() noexcept {
        static SpriteEditorRequest inst;
        return inst;
    }

    void OpenFlipbook(const std::string& path) {
        pendingFlipbookPath = path;
        pendingTexturePath.clear();
        focusRequested = true;
    }

    void OpenTexture(const std::string& path) {
        pendingTexturePath = path;
        pendingFlipbookPath.clear();
        focusRequested = true;
    }
};

} // namespace StrataEngine::Sprites
