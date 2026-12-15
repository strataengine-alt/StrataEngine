#pragma once

#include "Core/ECS.hpp"
#include "Core/InputMap.hpp"
#include "Core/S2DAnimAsset.hpp"
#include "Core/SpriteAsset.hpp"

#include <entt/entt.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>

namespace StrataEngine::Gameplay {

class S2DAnimRuntime {
public:
    using NotifyCallback = std::function<void(entt::entity, const std::string& notifyName,
                                              const std::string& param, f32 value)>;

    // S2DAnim Override Slot API: plays a one-shot animation (Attack, Hurt, Cast) over Locomotion
    static void PlayAnimationOverride(entt::registry* reg, entt::entity e,
                                      const std::string& sequenceName) noexcept {
        if (!reg || !reg->valid(e) || sequenceName.empty()) return;
        auto* zd = reg->try_get<S2DAnimAnimComponent>(e);
        if (!zd || !zd->enabled) return;
        zd->overrideActive       = true;
        zd->overrideSequenceName = sequenceName;
        zd->overrideTime         = 0.0f;
        zd->currentFrame         = 0u;
        zd->lastNotifiedFrame    = -1;
    }

    static void StopAllAnimationOverrides(entt::registry* reg, entt::entity e) noexcept {
        if (!reg || !reg->valid(e)) return;
        auto* zd = reg->try_get<S2DAnimAnimComponent>(e);
        if (!zd) return;
        zd->overrideActive = false;
        zd->overrideSequenceName.clear();
        zd->overrideTime = 0.0f;
    }

    // S2DAnim Jump Node API: instantly jumps the State Machine to any named state (e.g. "Death")
    static void JumpToNode(entt::registry* reg, entt::entity e,
                           const std::string& stateName) noexcept {
        if (!reg || !reg->valid(e) || stateName.empty()) return;
        auto* zd = reg->try_get<S2DAnimAnimComponent>(e);
        if (!zd || !zd->enabled) return;
        zd->pendingJumpStateName = stateName;
    }

    static void SetFacingDirection(entt::registry* reg, entt::entity e, const Vec2& dir) noexcept {
        if (!reg || !reg->valid(e)) return;
        auto* zd = reg->try_get<S2DAnimAnimComponent>(e);
        if (!zd) return;
        const f32 lenSq = dir.x * dir.x + dir.y * dir.y;
        if (lenSq > 1e-4f) {
            const f32 inv = 1.0f / std::sqrt(lenSq);
            zd->facingDir = Vec2(dir.x * inv, dir.y * inv);
        }
    }

    static bool ApplyCharacterPreset(entt::registry* reg, entt::entity e,
                                     const S2DAnim::Character2DPresetAsset& preset) noexcept {
        if (!reg || !reg->valid(e)) return false;
        auto& sp = reg->get_or_emplace<Sprite2DComponent>(e);
        sp.texturePath   = preset.texturePath;
        sp.flipbookPath  = preset.flipbookPath;
        sp.size          = preset.size;
        sp.pivot         = preset.pivot;
        sp.groundOffsetY = preset.groundOffsetY;
        sp.alphaCutoff   = preset.alphaCutoff;
        sp.gridCols      = preset.gridCols;
        sp.gridRows      = preset.gridRows;
        sp.fps           = preset.fps;
        sp.billboardMode = preset.billboardMode;
        sp.pixelPerfect  = preset.pixelPerfect;
        sp.litPbr        = preset.litPbr;
        sp.castShadow    = preset.castShadow;
        sp.tint          = preset.tint;
        sp.visible       = true;
        sp.currentFrame  = 0u;
        sp.animTimer     = 0.0f;

        if (!preset.animSourcePath.empty() || !preset.animLogicGraphPath.empty()) {
            auto& zd = reg->get_or_emplace<S2DAnimAnimComponent>(e);
            zd.enabled           = true;
            zd.animSourcePath    = preset.animSourcePath;
            zd.animLogicGraphPath = preset.animLogicGraphPath;
            zd.playbackRate      = preset.playbackRate;
            zd.currentStateId    = 0u;
            zd.animTime          = 0.0f;
            zd.currentFrame      = 0u;
            zd.lastNotifiedFrame = -1;
            zd.overrideActive    = false;
            zd.inTransitional    = false;
        }
        return true;
    }

    static S2DAnim::Character2DPresetAsset CaptureCharacterPreset(entt::registry* reg, entt::entity e) noexcept {
        S2DAnim::Character2DPresetAsset p{};
        if (!reg || !reg->valid(e)) return p;
        if (const auto* tag = reg->try_get<TagComponent>(e)) p.name = tag->name;
        if (const auto* sp = reg->try_get<Sprite2DComponent>(e)) {
            p.texturePath   = sp->texturePath;
            p.flipbookPath  = sp->flipbookPath;
            p.size          = sp->size;
            p.pivot         = sp->pivot;
            p.groundOffsetY = sp->groundOffsetY;
            p.alphaCutoff   = sp->alphaCutoff;
            p.gridCols      = sp->gridCols;
            p.gridRows      = sp->gridRows;
            p.fps           = sp->fps;
            p.billboardMode = sp->billboardMode;
            p.pixelPerfect  = sp->pixelPerfect;
            p.litPbr        = sp->litPbr;
            p.castShadow    = sp->castShadow;
            p.tint          = sp->tint;
        }
        if (const auto* zd = reg->try_get<S2DAnimAnimComponent>(e)) {
            p.animSourcePath    = zd->animSourcePath;
            p.animLogicGraphPath = zd->animLogicGraphPath;
            p.playbackRate      = zd->playbackRate;
        }
        return p;
    }

    // Universal applier for Enemy Random S2D Variant Pool & Asset Explorer drop:
    // accepts .schar2d.json, .sanimbp.json, .sanimsrc.json, .sflip.json, or .png/.jpg
    static bool ApplyVariantPathToEntity(entt::registry* reg, entt::entity e, const std::string& path) noexcept {
        if (!reg || !reg->valid(e) || path.empty()) return false;
        std::string low = path;
        for (auto& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        auto ends = [&](const char* suf) {
            const size_t n = std::strlen(suf);
            return low.size() >= n && low.compare(low.size() - n, n, suf) == 0;
        };

        if (ends(".schar2d.json")) {
            S2DAnim::Character2DPresetAsset preset{};
            if (preset.LoadFromFile(path)) return ApplyCharacterPreset(reg, e, preset);
            return false;
        }
        if (ends(".sanimbp.json")) {
            reg->get_or_emplace<Sprite2DComponent>(e).visible = true;
            auto& zd = reg->get_or_emplace<S2DAnimAnimComponent>(e);
            zd.enabled           = true;
            zd.animLogicGraphPath = path;
            if (const auto* bp = S2DAnim::S2DAnimAssetCache::Get().GetLogicGraph(path)) {
                if (!bp->animSourcePath.empty()) zd.animSourcePath = bp->animSourcePath;
            }
            zd.currentStateId = 0u;
            zd.animTime       = 0.0f;
            zd.currentFrame   = 0u;
            return true;
        }
        if (ends(".sanimsrc.json")) {
            reg->get_or_emplace<Sprite2DComponent>(e).visible = true;
            auto& zd = reg->get_or_emplace<S2DAnimAnimComponent>(e);
            zd.enabled        = true;
            zd.animSourcePath = path;
            zd.currentStateId = 0u;
            zd.animTime       = 0.0f;
            zd.currentFrame   = 0u;
            return true;
        }
        if (ends(".sflip.json")) {
            if (auto* zd = reg->try_get<S2DAnimAnimComponent>(e)) zd->enabled = false;
            auto& sp = reg->get_or_emplace<Sprite2DComponent>(e);
            sp.flipbookPath = path;
            sp.texturePath.clear();
            sp.visible      = true;
            sp.playing      = true;
            sp.currentFrame = 0u;
            sp.animTimer    = 0.0f;
            return true;
        }
        // Direct sprite sheet (.png/.jpg)
        if (auto* zd = reg->try_get<S2DAnimAnimComponent>(e)) zd->enabled = false;
        auto& sp = reg->get_or_emplace<Sprite2DComponent>(e);
        sp.flipbookPath.clear();
        sp.texturePath  = path;
        sp.visible      = true;
        sp.playing      = true;
        sp.currentFrame = 0u;
        sp.animTimer    = 0.0f;
        return true;
    }

    static void Step(entt::registry* reg, f32 dt, const NotifyCallback& onNotify = nullptr) {
        if (!reg || dt <= 0.0f) return;
        dt = std::min(dt, 0.1f);

        static const S2DAnim::AnimLogicGraphAsset kFallbackBP =
            S2DAnim::AnimLogicGraphAsset::BuildDefaultLocomotion();

        auto& cache = S2DAnim::S2DAnimAssetCache::Get();

        for (auto [entity, zd, sp] : reg->view<S2DAnimAnimComponent, Sprite2DComponent>().each()) {
            if (!zd.enabled || !sp.visible) continue;

            const S2DAnim::AnimLogicGraphAsset* bp = nullptr;
            if (!zd.animLogicGraphPath.empty()) {
                bp = cache.GetLogicGraph(zd.animLogicGraphPath);
            }
            if (!bp) bp = &kFallbackBP;

            const std::string& srcPath =
                !zd.animSourcePath.empty() ? zd.animSourcePath : bp->animSourcePath;
            const S2DAnim::AnimSourceAsset* src =
                srcPath.empty() ? nullptr : cache.GetSource(srcPath);
            if (!src || src->sequences.empty()) continue;

            // 1. Gather character kinematics (Player CharacterController or Enemy AIAgent)
            f32  horizSpeed = 0.0f;
            f32  velY       = 0.0f;
            bool isGrounded = true;

            if (const auto* cc = reg->try_get<CharacterControllerComponent>(entity)) {
                horizSpeed = std::sqrt(cc->velocity.x * cc->velocity.x +
                                       cc->velocity.z * cc->velocity.z);
                velY       = cc->velocity.y;
                isGrounded = cc->isGrounded;
                if (zd.autoUpdateFromVel && horizSpeed > 0.15f) {
                    // Top-down / HD-2D: -Z = Up/North (0,+1), +X = Right/East (+1,0)
                    zd.facingDir = Vec2(cc->velocity.x / horizSpeed, -cc->velocity.z / horizSpeed);
                }
            } else if (const auto* ai = reg->try_get<AIAgentComponent>(entity)) {
                const u32 st = static_cast<u32>(ai->state);
                if (st == 1u || st == 2u) { // Patrol or Chase
                    horizSpeed = ai->moveSpeed;
                }
            }

            // 2. Ensure valid current state & process Jump Node requests
            const auto& sm = bp->stateMachine;
            if (!zd.pendingJumpStateName.empty()) {
                if (const auto* jumpTarget = sm.FindStateByName(zd.pendingJumpStateName)) {
                    zd.currentStateId    = jumpTarget->id;
                    zd.activeStateName   = jumpTarget->name;
                    zd.animTime          = 0.0f;
                    zd.currentFrame      = 0u;
                    zd.lastNotifiedFrame = -1;
                    zd.inTransitional    = false;
                    zd.overrideActive    = false;
                }
                zd.pendingJumpStateName.clear();
            }

            const S2DAnim::StateNode* curState = sm.FindState(zd.currentStateId);
            if (!curState) {
                curState = sm.FindState(sm.entryStateId);
                if (!curState && !sm.states.empty()) curState = &sm.states.front();
                if (curState) {
                    zd.currentStateId    = curState->id;
                    zd.activeStateName   = curState->name;
                    zd.animTime          = 0.0f;
                    zd.currentFrame      = 0u;
                    zd.lastNotifiedFrame = -1;
                }
            }
            if (!curState) continue;

            // Helper: evaluate a single TransitionRule condition
            auto evalRule = [&](const S2DAnim::TransitionRule& r, bool animFinished) -> bool {
                switch (r.condKind) {
                    case S2DAnim::TransitionCondKind::SpeedGreater:     return horizSpeed > r.threshold;
                    case S2DAnim::TransitionCondKind::SpeedLessEqual:   return horizSpeed <= r.threshold;
                    case S2DAnim::TransitionCondKind::VelocityYGreater: return velY > r.threshold;
                    case S2DAnim::TransitionCondKind::VelocityYLess:    return velY < r.threshold;
                    case S2DAnim::TransitionCondKind::IsGrounded:       return isGrounded;
                    case S2DAnim::TransitionCondKind::NotGrounded:      return !isGrounded;
                    case S2DAnim::TransitionCondKind::AnimFinished:     return animFinished;
                    case S2DAnim::TransitionCondKind::ActionPressed:
                        return !r.param.empty() && InputMap::Get().IsActionPressed(r.param);
                    case S2DAnim::TransitionCondKind::Always:           return true;
                }
                return false;
            };

            // Determine whether current state animation has finished (for AnimFinished transitions)
            bool curAnimFinished = false;
            if (const auto* curSeq = src->FindSequence(curState->sequenceName)) {
                const f32 dur = static_cast<f32>(std::max(1u, curSeq->frameCount)) /
                                std::max(0.1f, curSeq->fps);
                if (!curSeq->loop || !curState->loop) {
                    curAnimFinished = (zd.animTime >= dur - 1e-4f);
                }
            }

            // 3. Evaluate State Machine transitions (including Conduits & Transitional States)
            if (!zd.overrideActive && !zd.inTransitional) {
                for (const auto& rule : sm.transitions) {
                    if (rule.fromStateId != curState->id) continue;
                    if (!evalRule(rule, curAnimFinished)) continue;

                    const S2DAnim::StateNode* target = sm.FindState(rule.toStateId);
                    // Resolve Conduit pass-through chain (up to 4 hops)
                    u32 hops = 0u;
                    while (target && target->kind == S2DAnim::StateNodeKind::Conduit && hops < 4u) {
                        const S2DAnim::StateNode* nextTarget = nullptr;
                        for (const auto& cr : sm.transitions) {
                            if (cr.fromStateId == target->id && evalRule(cr, curAnimFinished)) {
                                nextTarget = sm.FindState(cr.toStateId);
                                break;
                            }
                        }
                        target = nextTarget;
                        ++hops;
                    }
                    if (!target || target->id == curState->id) continue;

                    if (bp->allowTransitionalStates && !rule.transitionalSequence.empty()) {
                        zd.inTransitional           = true;
                        zd.transitionalSequenceName = rule.transitionalSequence;
                        zd.pendingTargetStateId     = target->id;
                        zd.animTime                 = 0.0f;
                        zd.currentFrame             = 0u;
                        zd.lastNotifiedFrame        = -1;
                    } else {
                        curState             = target;
                        zd.currentStateId    = curState->id;
                        zd.activeStateName   = curState->name;
                        zd.animTime          = 0.0f;
                        zd.currentFrame      = 0u;
                        zd.lastNotifiedFrame = -1;
                    }
                    break;
                }
            }

            // 4. Resolve which AnimSequence is currently driving the sprite
            std::string seqName = curState->sequenceName;
            bool        seqLoop = curState->loop;
            f32         rateMul = curState->playRate;

            if (zd.overrideActive && !zd.overrideSequenceName.empty()) {
                seqName = zd.overrideSequenceName;
                seqLoop = false;
                rateMul = 1.0f;
            } else if (zd.inTransitional && !zd.transitionalSequenceName.empty()) {
                seqName = zd.transitionalSequenceName;
                seqLoop = false;
                rateMul = 1.0f;
            }

            const S2DAnim::AnimSequence* seq = src->FindSequence(seqName);
            if (!seq) continue;

            zd.activeSequenceName = seq->name;
            const bool loopFinal  = seqLoop && seq->loop && !zd.overrideActive && !zd.inTransitional;
            const f32  fps        = std::max(0.1f, seq->fps);
            const f32  effRate    = std::max(0.05f, zd.playbackRate * bp->playbackRate * rateMul);
            const f32  stepDt     = dt * effRate;

            // 5. Resolve Directional Sector (Compass N=4 or N=8)
            u32 sector = 0u;
            if (bp->useDirectionality && seq->multiDirectional && !seq->directions.empty()) {
                sector = seq->ResolveSector(zd.facingDir);
                if (sector >= seq->directions.size()) sector = 0u;
            }
            zd.activeSector = sector;

            const S2DAnim::DirectionalEntry* entry =
                seq->directions.empty() ? nullptr : &seq->directions[sector];

            // Determine frame count & UV lookup source (.sflip.json or sprite sheet grid)
            u32 frameCount = std::max(1u, seq->frameCount);
            const Sprites::FlipbookAsset* fb = nullptr;
            const Sprites::FlipbookClip*  fbClip = nullptr;
            if (entry && !entry->assetPath.empty()) {
                const bool isFlipbook =
                    entry->assetPath.size() >= 11 &&
                    entry->assetPath.rfind(".sflip.json") == entry->assetPath.size() - 11;
                if (isFlipbook) {
                    fb = Sprites::FlipbookCache::Get().GetOrLoad(entry->assetPath);
                    if (fb) {
                        fbClip = fb->FindClip(seq->name);
                        if (!fbClip && !fb->clips.empty()) fbClip = &fb->clips.front();
                        if (fbClip && !fbClip->frames.empty()) {
                            frameCount = static_cast<u32>(fbClip->frames.size());
                        }
                    }
                }
            }

            // 6. Advance time & frame
            f32& timer = zd.overrideActive ? zd.overrideTime : zd.animTime;
            timer += stepDt;
            const f32 totalDur = static_cast<f32>(frameCount) / fps;
            bool finishedNow = false;
            if (loopFinal) {
                if (totalDur > 1e-4f) timer = std::fmod(timer, totalDur);
            } else if (timer >= totalDur) {
                timer = totalDur;
                finishedNow = true;
            }

            u32 frame = static_cast<u32>(std::floor(timer * fps));
            if (frame >= frameCount) frame = frameCount - 1u;
            zd.currentFrame = frame;

            // 7. Fire Single-Frame Anim Notifies
            if (static_cast<i32>(frame) != zd.lastNotifiedFrame) {
                zd.lastNotifiedFrame = static_cast<i32>(frame);
                for (const auto& n : seq->notifies) {
                    if (n.frame == frame && onNotify) {
                        onNotify(entity, n.name, n.param, n.value);
                    }
                }
            }

            // 8. Evaluate Frame-Range Anim Notify States (HitboxWindow / InvulnerableFrames)
            zd.hitboxWindowActive       = false;
            zd.invulnerableWindowActive = false;
            for (const auto& ns : seq->notifyStates) {
                if (frame >= ns.startFrame && frame <= ns.endFrame) {
                    if (ns.kind == S2DAnim::NotifyStateKind::HitboxWindow) {
                        zd.hitboxWindowActive = true;
                    } else if (ns.kind == S2DAnim::NotifyStateKind::InvulnerableFrames) {
                        zd.invulnerableWindowActive = true;
                    }
                }
            }
            if (auto* hp = reg->try_get<HealthComponent>(entity)) {
                hp->invulnerable = zd.invulnerableWindowActive;
            }

            // 9. Apply resolved texture, flipX, and UVs to Sprite2DComponent
            if (entry) {
                sp.flipX = entry->flipX;
                if (fb && fbClip && !fbClip->frames.empty()) {
                    const std::string& clipTex = fb->TextureForClip(fbClip);
                    if (!clipTex.empty()) sp.texturePath = clipTex;
                    const u32 idx = std::min(frame, static_cast<u32>(fbClip->frames.size()) - 1u);
                    sp.uvMin = fbClip->frames[idx].uvMin;
                    sp.uvMax = fbClip->frames[idx].uvMax;
                } else if (!entry->assetPath.empty()) {
                    sp.texturePath = entry->assetPath;
                    const u32 cols = std::max(1u, entry->gridCols);
                    const u32 rows = std::max(1u, entry->gridRows);
                    sp.gridCols    = cols;
                    sp.gridRows    = rows;
                    const u32 idx  = frame % (cols * rows);
                    const u32 c    = idx % cols;
                    const u32 r    = idx / cols;
                    const f32 du   = 1.0f / static_cast<f32>(cols);
                    const f32 dv   = 1.0f / static_cast<f32>(rows);
                    sp.uvMin = Vec2(static_cast<f32>(c) * du, static_cast<f32>(r) * dv);
                    sp.uvMax = Vec2(static_cast<f32>(c + 1u) * du, static_cast<f32>(r + 1u) * dv);
                }
            }

            // 10. Handle completion of Override Slot or Transitional State
            if (finishedNow) {
                if (zd.overrideActive) {
                    zd.overrideActive = false;
                    zd.overrideSequenceName.clear();
                    zd.overrideTime      = 0.0f;
                    zd.lastNotifiedFrame = -1;
                } else if (zd.inTransitional) {
                    zd.inTransitional = false;
                    zd.transitionalSequenceName.clear();
                    if (const auto* dst = sm.FindState(zd.pendingTargetStateId)) {
                        zd.currentStateId    = dst->id;
                        zd.activeStateName   = dst->name;
                        zd.animTime          = 0.0f;
                        zd.currentFrame      = 0u;
                        zd.lastNotifiedFrame = -1;
                    }
                    zd.pendingTargetStateId = 0u;
                }
            }
        }
    }
};

} // namespace StrataEngine::Gameplay
