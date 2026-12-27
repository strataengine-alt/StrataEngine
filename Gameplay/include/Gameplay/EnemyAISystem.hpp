#pragma once

#include "Core/ECS.hpp"
#include "Procedural/ProceduralTerrainAndPCG.hpp"
#include "Core/Types.hpp"
#include "Gameplay/GameplayFramework.hpp"
#include "Gameplay/NavMeshSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <string>

namespace StrataEngine::Gameplay {

class EnemyAISystem {
public:
    using SignalCallback = std::function<void(const std::string&)>;

    static const char* StateName(u32 state) noexcept {
        switch (state) {
            case 0u: return "IDLE";
            case 1u: return "PATROL";
            case 2u: return "INVESTIGATE";
            case 3u: return "CHASE";
            case 4u: return "ATTACK";
            case 5u: return "FLEE";
            default: return "AI";
        }
    }

    static void Step(entt::registry* reg, f32 dt, const SignalCallback& emitSignal = {}) noexcept {
        if (!reg || dt <= 0.0f) return;
        dt = std::min(dt, 0.05f);

        auto& nav = NavMeshManager::Get().grid;

        for (auto [entity, tr, ai] : reg->view<TransformComponent, AIAgentComponent>().each()) {
            if (!ai.enabled) continue;
            if (const auto* hp = reg->try_get<HealthComponent>(entity); hp && hp->isDead) continue;

            if (!ai.hasHome) {
                ai.homePos = tr.position;
                ai.hasHome = true;
            }
            if (ai.attackTimer > 0.0f) ai.attackTimer = std::max(0.0f, ai.attackTimer - dt);
            if (ai.repathTimer > 0.0f) ai.repathTimer = std::max(0.0f, ai.repathTimer - dt);

            // 1. Sensory Perception (Sight Cone + LOS + Hearing Radius)
            entt::entity bestTarget = entt::null;
            Vec3 bestTargetPos      = Vec3::Zero();
            f32  bestDist           = 1e30f;
            bool sensedNow          = false;

            const Vec3 forward(std::sin(tr.rotation.y), 0.0f, std::cos(tr.rotation.y));
            const f32  cosHalfFov = std::cos(DegToRad(std::clamp(ai.sightFovDeg, 15.0f, 360.0f) * 0.5f));

            for (auto [candE, candTr] : reg->view<TransformComponent>().each()) {
                if (candE == entity) continue;
                bool match = false;
                if (const auto* cc = reg->try_get<CharacterControllerComponent>(candE); cc && cc->isPlayer) match = true;
                if (!match && !ai.targetTag.empty()) {
                    if (const auto* tag = reg->try_get<TagComponent>(candE)) {
                        match = (tag->tag == ai.targetTag || tag->name == ai.targetTag);
                    }
                }
                if (!match) continue;
                if (const auto* hp = reg->try_get<HealthComponent>(candE); hp && hp->isDead) continue;

                const Vec3 toTarget = candTr.position - tr.position;
                const f32  dist     = Vec3(toTarget.x, 0.0f, toTarget.z).Length();
                if (dist >= bestDist) continue;

                bool heard = (dist <= ai.hearingRange);
                bool seen  = false;
                if (dist <= ai.sightRange) {
                    const Vec3 dirH = (dist > 1e-4f) ? Vec3(toTarget.x / dist, 0.0f, toTarget.z / dist) : forward;
                    if (forward.Dot(dirH) >= cosHalfFov) {
                        seen = NavMeshGrid::HasWorldLineOfSight(
                            reg, tr.position + Vec3(0.0f, 1.2f, 0.0f), candTr.position + Vec3(0.0f, 1.0f, 0.0f), entity, candE);
                    }
                }
                if (seen || heard) {
                    sensedNow     = true;
                    bestDist      = dist;
                    bestTarget    = candE;
                    bestTargetPos = candTr.position;
                }
            }

            if (sensedNow) {
                const bool wasUnaware = (ai.alertLevel < 0.25f);
                ai.alertLevel         = std::min(1.0f, ai.alertLevel + dt * 2.5f);
                ai.lastKnownTargetPos = bestTargetPos;
                ai.loseTimer          = ai.loseTargetSec;
                if (wasUnaware && emitSignal && !ai.onAlertSignal.empty()) emitSignal(ai.onAlertSignal);
            } else if (ai.loseTimer > 0.0f) {
                ai.loseTimer  = std::max(0.0f, ai.loseTimer - dt);
                ai.alertLevel = std::max(0.0f, ai.alertLevel - dt * 0.35f);
            } else {
                ai.alertLevel = std::max(0.0f, ai.alertLevel - dt * 0.5f);
            }

            // 2. Behavior Tree Evaluation (Attack -> Chase/Flee -> Investigate -> Patrol/Guard)
            auto moveAlongPath = [&](const Vec3& dest, f32 speed) {
                if (ai.repathTimer <= 0.0f || ai.currentPath.empty()) {
                    ai.currentPath = nav.FindPath(tr.position, dest);
                    ai.pathIndex   = 0u;
                    ai.repathTimer = 0.35f;
                }
                while (ai.pathIndex < ai.currentPath.size()) {
                    Vec3 wp = ai.currentPath[ai.pathIndex];
                    Vec3 delta(wp.x - tr.position.x, 0.0f, wp.z - tr.position.z);
                    f32 d = delta.Length();
                    if (d < 0.35f) {
                        ai.pathIndex++;
                        continue;
                    }
                    Vec3 dir = delta / d;
                    const f32 step = std::min(d, speed * dt);
                    tr.position.x += dir.x * step;
                    tr.position.z += dir.z * step;
                    GameplayFramework::ResolveHorizontalCollisions(reg, entity, tr.position, 0.45f, 1.8f);
                    tr.rotation.y  = std::atan2(dir.x, dir.z);
                    tr.shadowCacheDirty = true;
                    if (auto* sp = reg->try_get<Sprite2DComponent>(entity)) {
                        if (std::abs(dir.x) > 0.05f) sp->flipX = (dir.x < 0.0f);
                    }
                    break;
                }
            };

            if (sensedNow && bestTarget != entt::null) {
                if (ai.behaviorPreset == 2u) {
                    // Flee Behavior
                    ai.state = 5u;
                    Vec3 away = tr.position - bestTargetPos;
                    away.y = 0.0f;
                    away = (away.Length() > 1e-4f) ? away.Normalized() : Vec3(1.0f, 0.0f, 0.0f);
                    moveAlongPath(tr.position + away * 6.0f, ai.chaseSpeed);
                } else if (bestDist <= ai.attackRange) {
                    // Attack Task
                    ai.state = 4u;
                    ai.currentPath.clear();
                    Vec3 face(bestTargetPos.x - tr.position.x, 0.0f, bestTargetPos.z - tr.position.z);
                    if (face.Length() > 1e-4f) tr.rotation.y = std::atan2(face.x, face.z);
                    if (ai.attackTimer <= 0.0f) {
                        ai.attackTimer = ai.attackCooldown;
                        GameplayFramework::ApplyDamage(reg, bestTarget, ai.attackDamage, emitSignal);
                        if (emitSignal && !ai.onAttackSignal.empty()) emitSignal(ai.onAttackSignal);
                    }
                } else {
                    // Chase Task
                    ai.state = 3u;
                    if (bestDist > ai.stoppingDistance) {
                        moveAlongPath(bestTargetPos, ai.chaseSpeed);
                    }
                }
            } else if (ai.loseTimer > 0.0f) {
                // Investigate last known position
                ai.state = 2u;
                Vec3 d(ai.lastKnownTargetPos.x - tr.position.x, 0.0f, ai.lastKnownTargetPos.z - tr.position.z);
                if (d.Length() > 0.8f) {
                    moveAlongPath(ai.lastKnownTargetPos, ai.moveSpeed);
                }
            } else if (ai.behaviorPreset == 1u) {
                // Guard home post
                Vec3 dHome(ai.homePos.x - tr.position.x, 0.0f, ai.homePos.z - tr.position.z);
                if (dHome.Length() > 0.75f) {
                    ai.state = 1u;
                    moveAlongPath(ai.homePos, ai.moveSpeed);
                } else {
                    ai.state = 0u;
                    ai.currentPath.clear();
                }
            } else {
                // Patrol around homePos
                ai.state = 1u;
                if (!ai.hasPatrolTarget) {
                    const f32 ang = (static_cast<f32>(std::rand()) / static_cast<f32>(RAND_MAX)) * 6.2831853f;
                    const f32 rad = (0.35f + 0.65f * (static_cast<f32>(std::rand()) / static_cast<f32>(RAND_MAX))) * ai.patrolRadius;
                    ai.patrolTargetPos = Vec3(ai.homePos.x + std::cos(ang) * rad, tr.position.y, ai.homePos.z + std::sin(ang) * rad);
                    ai.hasPatrolTarget = true;
                    ai.currentPath.clear();
                }
                Vec3 dp(ai.patrolTargetPos.x - tr.position.x, 0.0f, ai.patrolTargetPos.z - tr.position.z);
                if (dp.Length() <= 0.75f) {
                    ai.waitTimer += dt;
                    ai.state = 0u;
                    if (ai.waitTimer >= ai.patrolWaitSec) {
                        ai.waitTimer       = 0.0f;
                        ai.hasPatrolTarget = false;
                    }
                } else {
                    moveAlongPath(ai.patrolTargetPos, ai.moveSpeed);
                }
            }

            // Crowd separation steering so multiple enemies spread out instead of stacking
            {
                Vec3 sep = Vec3::Zero();
                for (auto [otherE, otherTr, otherAi] : reg->view<TransformComponent, AIAgentComponent>().each()) {
                    if (otherE == entity || !otherAi.enabled) continue;
                    Vec3 diff(tr.position.x - otherTr.position.x, 0.0f, tr.position.z - otherTr.position.z);
                    const f32 d = diff.Length();
                    if (d > 1e-4f && d < 1.35f) {
                        sep = sep + diff * ((1.35f - d) / d);
                    }
                }
                if (sep.Length() > 1e-4f) {
                    tr.position.x += sep.x * 2.2f * dt;
                    tr.position.z += sep.z * 2.2f * dt;
                }
            }

            // Ground enemies dynamically onto procedural terrain hills & valleys
            tr.position.y = Procedural::SampleSceneGroundHeight(*reg, tr.position.x, tr.position.z, 0.0f);

            // Sync HD-2D Sprite animation clip if attached
            if (auto* sp = reg->try_get<Sprite2DComponent>(entity); sp && !sp->flipbookPath.empty()) {
                const std::string desired = (ai.state == 4u) ? "Attack"
                                          : (ai.state == 3u || ai.state == 5u) ? "Run"
                                          : (ai.state == 1u || ai.state == 2u) ? "Walk" : "Idle";
                if (sp->activeClip != desired) {
                    sp->activeClip   = desired;
                    sp->currentFrame = 0u;
                    sp->animTimer    = 0.0f;
                }
            }
        }
    }
};

} // namespace StrataEngine::Gameplay
