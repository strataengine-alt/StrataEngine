#pragma once

#include "Core/ECS.hpp"
#include "Core/GamepadInput.hpp"
#include "Procedural/ProceduralTerrainAndPCG.hpp"
#include "Core/Input.hpp"
#include "Core/InputContextStack.hpp"
#include "Core/InputMap.hpp"
#include "Core/Types.hpp"
#include "Core/UIWidgetAsset.hpp"
#include "Gameplay/S2DAnimRuntime.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace StrataEngine::Gameplay {

class GameplayFramework {
public:
    using SignalCallback = std::function<void(const std::string&)>;

    static void ApplyDamage(
        entt::registry* reg,
        entt::entity target,
        f32 amount,
        const SignalCallback& emitSignal = {}) noexcept
    {
        if (!reg || target == entt::null || !reg->valid(target) || amount <= 0.0f) return;
        auto* hp = reg->try_get<HealthComponent>(target);
        if (!hp || hp->invulnerable || hp->isDead) return;

        hp->currentHealth = std::max(0.0f, hp->currentHealth - amount);
        if (emitSignal && !hp->onDamageSignal.empty()) emitSignal(hp->onDamageSignal);

        if (hp->currentHealth <= 0.0f) {
            hp->isDead = true;
            S2DAnimRuntime::JumpToNode(reg, target, "Death");
            if (emitSignal && !hp->onDeathSignal.empty()) emitSignal(hp->onDeathSignal);
            if (reg->all_of<AIAgentComponent>(target)) {
                UI::RuntimeUIState::Get().totalKills++;
                UI::RuntimeUIState::Get().ShowToast("Enemy Eliminated! (" + std::to_string(UI::RuntimeUIState::Get().totalKills) + ")", 1.5f);
            }
            if (hp->destroyOnDeath) {
                reg->destroy(target);
            }
        }
    }

    static void Heal(entt::registry* reg, entt::entity target, f32 amount) noexcept {
        if (!reg || target == entt::null || !reg->valid(target) || amount <= 0.0f) return;
        auto* hp = reg->try_get<HealthComponent>(target);
        if (!hp || hp->isDead) return;
        hp->currentHealth = std::min(hp->maxHealth, hp->currentHealth + amount);
    }

    static f32 SampleSupportGroundY(entt::registry* reg, entt::entity self, const Vec3& pos, f32 radius, f32 fallbackY) noexcept {
        f32 bestY = fallbackY;
        if (!reg) return bestY;
        for (auto [e, tr, rb] : reg->view<TransformComponent, RigidBodyComponent>().each()) {
            if (e == self || !rb.isStatic) continue;
            const Mat4 w = ComputeEntityWorldMatrix(*reg, e);
            const Vec3 c(w.m[12], w.m[13], w.m[14]);
            Vec3 half(std::abs(tr.scale.x) * 0.5f, std::abs(tr.scale.y) * 0.5f, std::abs(tr.scale.z) * 0.5f);
            if (const auto* col = reg->try_get<ColliderComponent>(e)) {
                half.x *= col->boxSize.x;
                half.y *= col->boxSize.y;
                half.z *= col->boxSize.z;
            }
            if (std::abs(pos.x - c.x) <= half.x + radius && std::abs(pos.z - c.z) <= half.z + radius) {
                const f32 topY = c.y + half.y;
                if (topY <= pos.y + 0.55f && topY > bestY) {
                    bestY = topY;
                }
            }
        }
        // Also sample any procedural://terrain surface under (pos.x, pos.z)
        bestY = Procedural::SampleSceneGroundHeight(*reg, pos.x, pos.z, bestY);
        return bestY;
    }

    // Solid horizontal Circle-vs-AABB slide collision against all non-trigger ColliderComponent / static RigidBody obstacles
    static void ResolveHorizontalCollisions(
        entt::registry* reg,
        entt::entity self,
        Vec3& pos,
        f32 radius,
        f32 height = 1.8f) noexcept
    {
        if (!reg) return;
        radius = std::max(0.15f, radius);

        for (int iter = 0; iter < 2; ++iter) {
            for (auto [e, tr] : reg->view<TransformComponent>().each()) {
                if (e == self) continue;
                if (reg->all_of<CharacterControllerComponent>(e) || reg->all_of<AIAgentComponent>(e)) continue;
                if (const auto* tag = reg->try_get<TagComponent>(e); tag && !tag->visible) continue;

                const auto* col = reg->try_get<ColliderComponent>(e);
                const auto* rb  = reg->try_get<RigidBodyComponent>(e);
                if (!col && !(rb && rb->isStatic)) continue;
                if (col && (col->isTrigger ||
                            col->collisionEnabled == ColliderComponent::CollisionEnabled::NoCollision ||
                            col->collisionEnabled == ColliderComponent::CollisionEnabled::QueryOnly)) continue;

                const Mat4 w = ComputeEntityWorldMatrix(*reg, e);
                Vec3 c(w.m[12], w.m[13], w.m[14]);
                Vec3 half(std::abs(tr.scale.x) * 0.5f, std::abs(tr.scale.y) * 0.5f, std::abs(tr.scale.z) * 0.5f);
                if (col) {
                    c.x += col->center.x * tr.scale.x;
                    c.y += col->center.y * tr.scale.y;
                    c.z += col->center.z * tr.scale.z;
                    if (col->type == ColliderComponent::Type::Box) {
                        half.x *= std::max(0.05f, col->boxSize.x);
                        half.y *= std::max(0.05f, col->boxSize.y);
                        half.z *= std::max(0.05f, col->boxSize.z);
                    } else if (col->type == ColliderComponent::Type::Sphere) {
                        const f32 r = std::max(0.05f, col->sphereRadius) * std::max({ std::abs(tr.scale.x), std::abs(tr.scale.y), std::abs(tr.scale.z) });
                        half = Vec3(r, r, r);
                    } else if (col->type == ColliderComponent::Type::Capsule) {
                        const f32 r = std::max(0.05f, col->capsuleRadius) * std::max(std::abs(tr.scale.x), std::abs(tr.scale.z));
                        half = Vec3(r, std::max(0.1f, col->capsuleHeight * 0.5f) * std::abs(tr.scale.y), r);
                    }
                }

                // Vertical overlap check: ignore floors below feet (+stepHeight) and ceilings above head
                const f32 topY    = c.y + half.y;
                const f32 bottomY = c.y - half.y;
                if (topY <= pos.y + 0.35f) continue;     // Floor or low step
                if (bottomY >= pos.y + height) continue; // Ceiling / floating block above head

                // Closest point on obstacle XZ AABB to character center
                const f32 closestX = std::clamp(pos.x, c.x - half.x, c.x + half.x);
                const f32 closestZ = std::clamp(pos.z, c.z - half.z, c.z + half.z);
                const f32 dx = pos.x - closestX;
                const f32 dz = pos.z - closestZ;
                const f32 distSq = dx * dx + dz * dz;

                if (distSq < radius * radius) {
                    if (distSq > 1e-6f) {
                        const f32 dist = std::sqrt(distSq);
                        const f32 push = radius - dist;
                        pos.x += (dx / dist) * push;
                        pos.z += (dz / dist) * push;
                    } else {
                        // Character center is inside the AABB: push out along shallowest XZ axis
                        const f32 penX = (half.x + radius) - std::abs(pos.x - c.x);
                        const f32 penZ = (half.z + radius) - std::abs(pos.z - c.z);
                        if (penX < penZ) pos.x += (pos.x >= c.x ? penX : -penX);
                        else             pos.z += (pos.z >= c.z ? penZ : -penZ);
                    }
                }
            }
        }
    }

    static void Step(entt::registry* reg, f32 dt, const SignalCallback& emitSignal = {}) noexcept {
        if (!reg || dt <= 0.0f) return;
        dt = std::min(dt, 0.05f);

        const auto& imap = InputMap::Get();
        auto& gamepadSys = Core::GamepadInput::Get();
        gamepadSys.Poll();
        const auto& gp = gamepadSys.GetState();

        // Compute active scene camera's horizontal forward/right vectors for camera-relative movement
        bool hasActiveCamBasis = false;
        Vec3 activeCamFwd(0.0f, 0.0f, -1.0f);
        Vec3 activeCamRight(1.0f, 0.0f, 0.0f);
        for (auto [ce, ctr, ccam] : reg->view<TransformComponent, CameraComponent>().each()) {
            const Mat4 rotM = Mat4::RotationEuler(ctr.rotation);
            Vec3 f(-rotM.m[8], 0.0f, -rotM.m[10]);
            if (f.Length() > 1e-4f) {
                activeCamFwd   = f.Normalized();
                activeCamRight = Vec3(-activeCamFwd.z, 0.0f, activeCamFwd.x);
                hasActiveCamBasis = true;
                break;
            }
        }

        // 1. Character Controllers (Player input + gravity + coyote jump + HD-2D sprite sync + Camera Rig)
        for (auto [entity, tr, cc] : reg->view<TransformComponent, CharacterControllerComponent>().each()) {
            if (!cc.enabled) continue;
            if (const auto* hp = reg->try_get<HealthComponent>(entity); hp && hp->isDead) continue;

            Vec3 moveDir = Vec3::Zero();
            bool jumpPressed = false;
            bool sprintHeld  = false;

            if (cc.isPlayer && Core::InputContextStack::Get().IsContextAllowed("Gameplay")) {
                // Mouse look (while RMB held) + Right Gamepad Stick
                f32 lookX = (imap.GetAxis("LookX") + gp.rightX) * 2.6f * dt;
                f32 lookY = (imap.GetAxis("LookY") + gp.rightY) * 1.9f * dt;
                if (Input::IsMouseButtonHeld(Input::KeyCode::MouseRight)) {
                    const Vec2 md = Input::GetMouseDelta();
                    lookX += Clamp(md.x, -80.0f, 80.0f) * cc.mouseSensitivity;
                    lookY -= Clamp(md.y, -80.0f, 80.0f) * cc.mouseSensitivity;
                }
                cc.yaw   -= lookX;
                cc.pitch  = Clamp(cc.pitch + lookY, -1.25f, 1.15f);

                const f32 fwdIn   = Clamp(imap.GetAxis("MoveForward") + gp.leftY, -1.0f, 1.0f);
                const f32 rightIn = Clamp(imap.GetAxis("MoveRight")   + gp.leftX, -1.0f, 1.0f);
                jumpPressed       = imap.IsActionPressed("Jump") || gp.btnAPressed;
                sprintHeld        = imap.IsActionHeld("Sprint")  || gp.btnB || gp.btnLB;

                // Always move relative to the active camera's horizontal forward/right
                Vec3 fwd(-std::sin(cc.yaw), 0.0f, -std::cos(cc.yaw));
                Vec3 right(std::cos(cc.yaw), 0.0f, -std::sin(cc.yaw));
                if (hasActiveCamBasis) {
                    fwd   = activeCamFwd;
                    right = activeCamRight;
                }
                moveDir = fwd * fwdIn + right * rightIn;
                if (moveDir.Length() > 1.0f) moveDir = moveDir.Normalized();
            }

            const f32 speed = cc.moveSpeed * (sprintHeld ? cc.sprintMultiplier : 1.0f);
            cc.velocity.x = moveDir.x * speed;
            cc.velocity.z = moveDir.z * speed;

            // Grounding & Coyote Time
            if (cc.isGrounded) cc.coyoteTimer = cc.coyoteTime;
            else cc.coyoteTimer = std::max(0.0f, cc.coyoteTimer - dt);

            if (jumpPressed && cc.coyoteTimer > 0.0f) {
                cc.velocity.y = cc.jumpVelocity;
                cc.isGrounded = false;
                cc.coyoteTimer = 0.0f;
            }

            // Always pull downward even if a positive gravity value was typed in the Inspector
            const f32 gravDown = -std::abs(cc.gravity);
            cc.velocity.y += gravDown * dt;
            tr.position   += cc.velocity * dt;

            // Block horizontal movement against all solid Collider / static RigidBody obstacles
            ResolveHorizontalCollisions(reg, entity, tr.position, cc.capsuleRadius, cc.capsuleHeight);

            const f32 supportY = SampleSupportGroundY(reg, entity, tr.position, cc.capsuleRadius, cc.groundHeight);
            if (tr.position.y <= supportY + (cc.isGrounded ? 0.45f : 0.0f) && cc.velocity.y <= 0.0f) {
                tr.position.y = supportY;
                cc.velocity.y = 0.0f;
                cc.isGrounded = true;
            } else {
                cc.isGrounded = false;
            }

            // Face movement direction for 3D meshes
            if (moveDir.Length() > 0.08f && !reg->all_of<Sprite2DComponent>(entity)) {
                tr.rotation.y = std::atan2(moveDir.x, moveDir.z);
            }
            tr.shadowCacheDirty = true;

            // Auto-sync HD-2D Sprite2D directional/key Flipbooks (skipped when S2DAnimAnimComponent drives the sprite)
            const auto* zdComp = reg->try_get<S2DAnimAnimComponent>(entity);
            if (auto* sp = reg->try_get<Sprite2DComponent>(entity); sp && !(zdComp && zdComp->enabled)) {
                const bool hasDirSlots = !sp->animIdle.empty() || !sp->animUp.empty() || !sp->animDown.empty() ||
                                         !sp->animLeft.empty() || !sp->animRight.empty() || !sp->animAttack.empty() || !sp->animJump.empty();
                if (hasDirSlots && cc.isPlayer) {
                    const f32 fwdKey   = imap.GetAxis("MoveForward");
                    const f32 rightKey = imap.GetAxis("MoveRight");
                    std::string desiredSlot;
                    bool wantFlipX = sp->flipX;

                    if (UI::RuntimeUIState::Get().attackFlashTimer > 0.0f && !sp->animAttack.empty()) {
                        desiredSlot = sp->animAttack;
                    } else if (!cc.isGrounded && !sp->animJump.empty()) {
                        desiredSlot = sp->animJump;
                    } else if (fwdKey > 0.15f && !sp->animUp.empty()) {
                        desiredSlot = sp->animUp;
                        wantFlipX = false;
                    } else if (fwdKey < -0.15f && !sp->animDown.empty()) {
                        desiredSlot = sp->animDown;
                        wantFlipX = false;
                    } else if (rightKey < -0.15f) {
                        if (!sp->animLeft.empty())       { desiredSlot = sp->animLeft;  wantFlipX = false; }
                        else if (!sp->animRight.empty()) { desiredSlot = sp->animRight; wantFlipX = true; }
                    } else if (rightKey > 0.15f) {
                        if (!sp->animRight.empty())      { desiredSlot = sp->animRight; wantFlipX = false; }
                        else if (!sp->animLeft.empty())  { desiredSlot = sp->animLeft;  wantFlipX = true; }
                    } else if (!sp->animIdle.empty()) {
                        desiredSlot = sp->animIdle;
                    }

                    if (cc.autoFlipSprite) sp->flipX = wantFlipX;

                    if (!desiredSlot.empty() && desiredSlot != sp->activeAnimSlotPath) {
                        sp->activeAnimSlotPath = desiredSlot;
                        std::string low = desiredSlot;
                        for (auto& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        if (low.size() >= 11 && low.compare(low.size() - 11, 11, ".sflip.json") == 0) {
                            sp->flipbookPath = desiredSlot;
                            sp->texturePath.clear();
                        } else {
                            sp->flipbookPath.clear();
                            sp->texturePath = desiredSlot;
                        }
                        sp->currentFrame = 0u;
                        sp->animTimer    = 0.0f;
                    }
                } else {
                    if (cc.autoFlipSprite && std::abs(moveDir.x) > 0.08f) {
                        sp->flipX = (moveDir.x < 0.0f);
                    }
                    const f32 horizSpeed = std::sqrt(cc.velocity.x * cc.velocity.x + cc.velocity.z * cc.velocity.z);
                    if (!sp->flipbookPath.empty()) {
                        const std::string desired = (horizSpeed < 0.25f) ? "Idle" : (sprintHeld ? "Run" : "Walk");
                        if (sp->activeClip != desired) {
                            sp->activeClip = desired;
                            sp->currentFrame = 0u;
                            sp->animTimer = 0.0f;
                        }
                    }
                }
            }

            // Sync Main Camera if it exists in the scene and this is the Player
            if (cc.isPlayer && Core::InputContextStack::Get().IsContextAllowed("Gameplay")) {
                // Player Melee / Pulse Attack (LMB / F / Gamepad X / RB)
                static f32 s_playerAttackCd = 0.0f;
                if (s_playerAttackCd > 0.0f) s_playerAttackCd = std::max(0.0f, s_playerAttackCd - dt);
                if ((imap.IsActionPressed("Attack") || gp.btnXPressed || gp.rtPressed) && s_playerAttackCd <= 0.0f) {
                    s_playerAttackCd = 0.32f;
                    UI::RuntimeUIState::Get().attackFlashTimer = 0.25f;
                    S2DAnimRuntime::PlayAnimationOverride(reg, entity, "Attack");
                    constexpr f32 kAttackRange  = 3.6f;
                    constexpr f32 kAttackDamage = 35.0f;
                    std::vector<entt::entity> hitEnemies;
                    for (auto [enE, enTr, enAi] : reg->view<TransformComponent, AIAgentComponent>().each()) {
                        if (!enAi.enabled) continue;
                        if (const auto* ehp = reg->try_get<HealthComponent>(enE); ehp && ehp->isDead) continue;
                        Vec3 diff(enTr.position.x - tr.position.x, 0.0f, enTr.position.z - tr.position.z);
                        const f32 dist = diff.Length();
                        if (dist <= kAttackRange) {
                            hitEnemies.push_back(enE);
                            // Knockback away from player
                            if (dist > 1e-4f) {
                                Vec3 push = diff / dist;
                                enTr.position.x += push.x * 1.15f;
                                enTr.position.z += push.z * 1.15f;
                                enTr.shadowCacheDirty = true;
                            }
                        }
                    }
                    if (!hitEnemies.empty()) {
                        for (auto enE : hitEnemies) {
                            ApplyDamage(reg, enE, kAttackDamage, emitSignal);
                        }
                    }
                }

                for (auto [camE, camTr, cam] : reg->view<TransformComponent, CameraComponent>().each()) {
                    if (!cam.isMain) continue;
                    const Vec3 headPos = tr.position + Vec3(0.0f, cc.cameraHeight, 0.0f);
                    if (cc.cameraMode == 0u) {
                        camTr.position = headPos;
                        camTr.rotation = Vec3(cc.pitch, cc.yaw, 0.0f);
                    } else if (cc.cameraMode == 1u) {
                        const Vec3 offset(
                            std::sin(cc.yaw) * std::cos(cc.pitch) * cc.cameraDistance,
                            -std::sin(cc.pitch) * cc.cameraDistance,
                            std::cos(cc.yaw) * std::cos(cc.pitch) * cc.cameraDistance);
                        camTr.position = headPos + offset;
                        camTr.rotation = Vec3(cc.pitch, cc.yaw, 0.0f);
                    } else if (cc.cameraMode == 2u) {
                        camTr.position = headPos + Vec3(0.0f, 0.5f, cc.cameraDistance);
                        camTr.rotation = Vec3(-0.08f, 0.0f, 0.0f);
                    } else {
                        camTr.position = headPos + Vec3(0.0f, cc.cameraDistance * 1.4f, cc.cameraDistance * 0.7f);
                        camTr.rotation = Vec3(-1.05f, 0.0f, 0.0f);
                    }
                    break;
                }
            }
        }

        // 2. Trigger Volumes (Overlap detection + Damage/Heal + NodeCode Signals)
        std::vector<std::pair<entt::entity, f32>> pendingDamage;
        for (auto [trigE, trigTr, tv] : reg->view<TransformComponent, TriggerVolumeComponent>().each()) {
            if (!tv.enabled) continue;
            if (tv.oneShot && tv.triggered) continue;

            const Mat4 tw = ComputeEntityWorldMatrix(*reg, trigE);
            const Vec3 tc(tw.m[12], tw.m[13], tw.m[14]);
            bool anyInside = false;

            for (auto [candE, candTr] : reg->view<TransformComponent>().each()) {
                if (candE == trigE) continue;
                bool match = reg->all_of<CharacterControllerComponent>(candE);
                if (!match && !tv.targetTag.empty()) {
                    if (const auto* tag = reg->try_get<TagComponent>(candE)) {
                        match = (tag->tag == tv.targetTag || tag->name == tv.targetTag);
                    }
                }
                if (!match) continue;

                const Mat4 cw = ComputeEntityWorldMatrix(*reg, candE);
                const Vec3 cp(cw.m[12], cw.m[13], cw.m[14]);
                if (std::abs(cp.x - tc.x) <= tv.halfExtents.x &&
                    std::abs(cp.y - tc.y) <= tv.halfExtents.y &&
                    std::abs(cp.z - tc.z) <= tv.halfExtents.z)
                {
                    anyInside = true;
                    if (!tv.occupantInside) {
                        if (tv.instantDamage > 0.0f) pendingDamage.push_back({ candE, tv.instantDamage });
                        if (tv.healAmount > 0.0f)    Heal(reg, candE, tv.healAmount);
                    }
                    if (tv.damagePerSecond > 0.0f) {
                        pendingDamage.push_back({ candE, tv.damagePerSecond * dt });
                    }
                }
            }

            if (anyInside && !tv.occupantInside) {
                tv.occupantInside = true;
                tv.triggered = true;
                if (emitSignal && !tv.onEnterSignal.empty()) emitSignal(tv.onEnterSignal);
            } else if (!anyInside && tv.occupantInside) {
                tv.occupantInside = false;
                if (emitSignal && !tv.onExitSignal.empty()) emitSignal(tv.onExitSignal);
            }
        }

        for (const auto& [target, dmg] : pendingDamage) {
            ApplyDamage(reg, target, dmg, emitSignal);
        }

        // Remember enemy Sprite2D template & Random S2D Variant Pool so Level 2+ enemies randomize across configured S2D assets!
        static bool                     s_hasEnemySpriteTemplate = false;
        static Sprite2DComponent        s_enemySpriteTemplate{};
        static std::vector<std::string> s_enemyVariantPool;

        for (auto [e, ai] : reg->view<AIAgentComponent>().each()) {
            if (!ai.spriteVariantPool.empty()) {
                s_enemyVariantPool = ai.spriteVariantPool;
                if (ai.randomizeVariantOnSpawn && !ai.variantApplied) {
                    ai.variantApplied = true;
                    const size_t pick = static_cast<size_t>(std::rand()) % ai.spriteVariantPool.size();
                    S2DAnimRuntime::ApplyVariantPathToEntity(reg, e, ai.spriteVariantPool[pick]);
                }
            }
            if (!s_hasEnemySpriteTemplate) {
                if (const auto* sp = reg->try_get<Sprite2DComponent>(e)) {
                    s_enemySpriteTemplate    = *sp;
                    s_hasEnemySpriteTemplate = true;
                }
            }
        }

        // 3. Wave / Next-Level Progression: when all enemies are eliminated, advance to Level N+1 with more enemies!
        auto& uiState = UI::RuntimeUIState::Get();
        entt::entity playerEnt = entt::null;
        bool playerAlive = false;
        for (auto [e, cc] : reg->view<CharacterControllerComponent>().each()) {
            if (!cc.isPlayer) continue;
            playerEnt = e;
            const auto* hp = reg->try_get<HealthComponent>(e);
            playerAlive = (!hp || (!hp->isDead && hp->currentHealth > 0.0f));
            break;
        }
        if (playerEnt != entt::null && playerAlive) {
            u32 aliveEnemies = 0u;
            for (auto [e, ai] : reg->view<AIAgentComponent>().each()) {
                if (!ai.enabled) continue;
                if (const auto* hp = reg->try_get<HealthComponent>(e); hp && hp->isDead) continue;
                aliveEnemies++;
            }
            if (aliveEnemies == 0u && uiState.totalKills > 0u) {
                if (uiState.levelClearTimer <= 0.0f) {
                    uiState.levelClearTimer = 1.8f;
                    uiState.ShowToast("LEVEL " + std::to_string(uiState.currentLevel) + " CLEARED! Next level...", 1.8f);
                } else {
                    uiState.levelClearTimer -= dt;
                    if (uiState.levelClearTimer <= 0.0f) {
                        uiState.currentLevel++;
                        const u32 nextEnemyCount = 1u + uiState.currentLevel; // L1=2, L2=3, L3=4, L4=5...

                        // Reset player to arena start (on ground y=0) & heal +35 HP
                        if (auto* ptr = reg->try_get<TransformComponent>(playerEnt)) {
                            ptr->position = Vec3(0.0f, 0.0f, 5.5f);
                            ptr->shadowCacheDirty = true;
                        }
                        Heal(reg, playerEnt, 35.0f);

                        // Spawn next level's enemies around the north/east/west perimeter
                        for (u32 i = 0u; i < nextEnemyCount; ++i) {
                            const f32 t   = (nextEnemyCount > 1u) ? (static_cast<f32>(i) / static_cast<f32>(nextEnemyCount - 1u)) : 0.5f;
                            const f32 ang = -1.15f + t * 2.30f; // spread across northern arc
                            const f32 rad = 9.5f + static_cast<f32>(i % 2u) * 2.5f;
                            auto en = reg->create();
                            auto& tag = reg->emplace<TagComponent>(en);
                            tag.name = "Enemy_L" + std::to_string(uiState.currentLevel) + "_" + std::to_string(i + 1u);
                            tag.tag  = "Enemy";
                            auto& etr = reg->emplace<TransformComponent>(en);
                            const bool uses2D = s_hasEnemySpriteTemplate || !s_enemyVariantPool.empty();
                            etr.position = Vec3(std::sin(ang) * rad, uses2D ? 0.0f : 0.5f, -std::cos(ang) * rad);
                            etr.scale    = uses2D ? Vec3(1.0f, 1.0f, 1.0f) : Vec3(1.0f, 1.8f, 1.0f);
                            auto& mat = reg->emplace<MaterialComponent>(en);
                            mat.albedo    = (i % 2u == 0u) ? Vec3(0.92f, 0.22f, 0.20f) : Vec3(0.96f, 0.48f, 0.16f);
                            mat.metallic  = 0.45f;
                            mat.roughness = 0.35f;
                            auto& ai = reg->emplace<AIAgentComponent>(en);
                            ai.behaviorPreset = (i % 2u);
                            ai.moveSpeed      = 3.0f + std::min(static_cast<f32>(uiState.currentLevel - 1u) * 0.25f, 2.0f);
                            ai.chaseSpeed     = 4.8f + std::min(static_cast<f32>(uiState.currentLevel - 1u) * 0.30f, 2.5f);
                            ai.patrolRadius   = 7.0f;
                            ai.sightRange     = 14.0f;
                            ai.attackRange    = 2.0f;
                            ai.attackDamage   = 12.0f + static_cast<f32>(uiState.currentLevel - 1u) * 2.0f;
                            ai.attackCooldown = 1.15f;
                            ai.targetTag      = "Player";
                            ai.spriteVariantPool = s_enemyVariantPool;
                            ai.variantApplied    = true;
                            auto& ehp = reg->emplace<HealthComponent>(en);
                            ehp.maxHealth      = 60.0f + static_cast<f32>(uiState.currentLevel - 1u) * 10.0f;
                            ehp.currentHealth  = ehp.maxHealth;
                            ehp.destroyOnDeath = true;
                            if (s_hasEnemySpriteTemplate) {
                                auto& esp = reg->emplace<Sprite2DComponent>(en, s_enemySpriteTemplate);
                                esp.currentFrame = i % std::max(1u, esp.gridCols);
                                esp.animTimer    = 0.0f;
                            }
                            if (!s_enemyVariantPool.empty()) {
                                const size_t pick = static_cast<size_t>(std::rand()) % s_enemyVariantPool.size();
                                S2DAnimRuntime::ApplyVariantPathToEntity(reg, en, s_enemyVariantPool[pick]);
                            }
                        }

                        uiState.objectiveText = "Level " + std::to_string(uiState.currentLevel) +
                            " - Eliminate " + std::to_string(nextEnemyCount) + " Enemies! (Click / F to Attack)";
                        uiState.ShowToast("LEVEL " + std::to_string(uiState.currentLevel) + " - " + std::to_string(nextEnemyCount) + " ENEMIES!", 2.5f);
                    }
                }
            }
        }
    }
};

} // namespace StrataEngine::Gameplay
