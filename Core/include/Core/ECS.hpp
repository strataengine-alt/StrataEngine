#pragma once

#include "Core/CollisionProfile.hpp"
#include "Core/Types.hpp"
#include <entt/entt.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine {

struct TagComponent {
    std::string name = "Entity";
    std::string tag;
    bool visible = true;
    bool locked  = false;
};

struct ParentComponent {
    entt::entity parent = entt::null;
};

struct ChildrenComponent {
    std::vector<entt::entity> children;
};

struct TransformComponent {
    Vec3 position = Vec3(0.0f, 0.0f, 0.0f);
    Vec3 rotation = Vec3(0.0f, 0.0f, 0.0f); // Radians (pitch, yaw, roll)
    Vec3 scale    = Vec3(1.0f, 1.0f, 1.0f);
    bool shadowCacheDirty = true;

    Mat4 GetWorldMatrix() const noexcept {
        return Mat4::Translation(position) *
               Mat4::RotationEuler(rotation) *
               Mat4::Scale(scale);
    }

    Vec3 GetForward() const noexcept {
        f32 pitch = rotation.x;
        f32 yaw   = rotation.y;
        return Vec3(
            -std::sin(yaw) * std::cos(pitch),
             std::sin(pitch),
            -std::cos(yaw) * std::cos(pitch)
        ).Normalized();
    }

    Vec3 GetRight() const noexcept { return GetForward().Cross(Vec3::Up()).Normalized(); }
    Vec3 GetUp() const noexcept    { return GetRight().Cross(GetForward()).Normalized(); }
};

inline Mat4 ComputeEntityWorldMatrix(const entt::registry& registry, entt::entity entity) noexcept {
    if (!registry.valid(entity) || !registry.all_of<TransformComponent>(entity)) {
        return Mat4::Identity();
    }
    Mat4 world = registry.get<TransformComponent>(entity).GetWorldMatrix();
    entt::entity current = entity;
    int guard = 0;
    while (guard++ < 32 && registry.all_of<ParentComponent>(current)) {
        entt::entity parent = registry.get<ParentComponent>(current).parent;
        if (parent == entt::null || !registry.valid(parent) || !registry.all_of<TransformComponent>(parent)) {
            break;
        }
        world = registry.get<TransformComponent>(parent).GetWorldMatrix() * world;
        current = parent;
    }
    return world;
}

struct MaterialComponent {
    enum class LobeModel : u32 {
        StandardGGX    = 0,
        CharlieSheen   = 1,
        Clearcoat      = 2,
        AnisotropicGGX = 3
    };

    Vec3 albedo = Vec3(0.75f, 0.78f, 0.85f);
    f32 metallic = 0.1f;
    f32 roughness = 0.5f;
    Vec3 emissive = Vec3(0.0f, 0.0f, 0.0f);
    f32 emissiveIntensity = 0.0f;

    LobeModel lobeModel = LobeModel::StandardGGX;
    Vec3 sheenColor = Vec3(0.95f, 0.90f, 0.85f);
    f32 secondaryRoughness = 0.25f;
    f32 clearcoatWeight = 0.85f;
    f32 clearcoatF0 = 0.04f;
    f32 anisotropy = 0.65f;
    f32 anisotropyAngle = 0.0f;
    f32 porosity = 0.5f;

    std::string albedoMapPath;
    std::string normalMapPath;
    std::string metallicRoughnessMapPath;
    std::string materialAssetPath;

    // StrataEngine-parity UV Transform & Material Properties
    Vec2 uvTiling         = Vec2(1.0f, 1.0f);
    Vec2 uvOffset         = Vec2(0.0f, 0.0f);
    f32  uvRotationDeg    = 0.0f;
    u32  uvProjection     = 0u; // 0=MeshDefault, 1=PlanarXZ, 2=BoxTriplanar, 3=Cylindrical, 4=Spherical
    f32  specular         = 0.5f;
    f32  ambientOcclusion = 1.0f;
    f32  opacityMaskClip  = 0.3333f;
    f32  opacity          = 1.0f;   // 0..1 (used when blendMode == Translucent or Additive)
    f32  ior              = 1.52f;  // Index of Refraction for glass/translucent Fresnel (1.52 = automotive/window glass)
    u32  blendMode        = 0u;     // 0=Opaque, 1=Masked, 2=Translucent, 3=Additive
    u32  shadingModel     = 0u; // 0=DefaultLit, 1=Unlit, 2=ClearCoat, 3=Cloth, 4=Anisotropic
    bool twoSided         = false;

    // Material-level Color Correction (works live on textures & colors even without Live PSO)
    f32  colorHueShift    = 0.0f; // -1..1 (full 360 deg wrap)
    f32  colorSaturation  = 1.0f; // 0..2
    f32  colorBrightness  = 0.0f; // -1..1
    f32  colorContrast    = 1.0f; // 0..3
    f32  colorGamma       = 1.0f; // 0.2..3
    f32  colorTemperature = 0.0f; // -1..1
    f32  colorTint        = 0.0f; // -1..1
    f32  colorInvert      = 0.0f; // 0..1

    // Editor-only: Material Graph JSON for unique (embedded) materials, persisted with the scene
    std::string editorGraphJson;
};

struct MeshComponent {
    ResourceHandle mesh;
    ResourceHandle indexBuffer;
    ResourceHandle material;
    u32 vertexCount = 0;
    u32 indexCount = 0;
    bool castShadow = true;
    bool visible = true;
    std::string sourcePath;
    i32 meshIndex = -1;

    Vec3 boundsMin = Vec3(-0.5f, -0.5f, -0.5f);
    Vec3 boundsMax = Vec3( 0.5f,  0.5f,  0.5f);
    bool hasBounds = false;

    std::vector<Vec3> cpuVertices;
    std::vector<Vec2> cpuUVs;
    std::vector<u32>  cpuIndices;
};

struct LightComponent {
    enum class Type : u32 { Point = 0, Spot = 1, Directional = 2 };

    Type type = Type::Point;
    Vec3 color = Vec3(1.0f, 1.0f, 1.0f);
    f32 intensity = 1.0f;
    f32 radius = 10.0f;
    f32 spotAngle = 45.0f;
    f32 spotInnerAngle = 30.0f;
    bool castShadow = true;
    bool linkToTimeOfDay = false; // Sync Directional Light rotation, color & intensity with Sky & Time of Day
};

struct CameraComponent {
    f32 fov = 60.0f;
    f32 nearPlane = 0.1f;
    f32 farPlane = 1000.0f;
    f32 aspectRatio = 16.0f / 9.0f;
    bool isMain = false;

    Mat4 GetProjectionMatrix() const noexcept {
        return Mat4::Perspective(DegToRad(fov), aspectRatio, nearPlane, farPlane);
    }
};

struct RigidBodyComponent {
    f32 mass = 1.0f;
    f32 friction = 0.5f;
    f32 restitution = 0.0f;
    bool isStatic = false;
    bool isKinematic = false;
    Vec3 velocity = Vec3::Zero();
    Vec3 angularVelocity = Vec3::Zero();
};

struct ColliderComponent {
    enum class Type : u32 { Box = 0, Sphere = 1, Capsule = 2, Mesh = 3 };
    enum class CollisionEnabled : u32 {
        NoCollision     = 0,
        QueryOnly       = 1, // Raycasts / Overlaps only (no physical blocking)
        PhysicsOnly     = 2, // Solid physical collision only
        QueryAndPhysics = 3  // Both queries and solid physics (default)
    };

    Type type = Type::Box;
    CollisionEnabled collisionEnabled = CollisionEnabled::QueryAndPhysics;
    Vec3 boxSize = Vec3(1.0f, 1.0f, 1.0f);
    f32 sphereRadius = 0.5f;
    f32 capsuleHeight = 2.0f;
    f32 capsuleRadius = 0.5f;
    Vec3 center = Vec3::Zero();
    bool isTrigger = false;
    CollisionProfile collision{};
};

struct AudioSourceComponent {
    std::string clipPath = "Content/Audio/sfx.wav";
    f32 volume = 1.0f;
    f32 pitch = 1.0f;
    bool loop = false;
    bool spatial3D = true;
    bool playOnStart = false;
    bool isPlaying = false;
    bool playRequested = false;
    bool stopRequested = false;
};

struct ParticleInstance {
    Vec3 position = Vec3::Zero();
    Vec3 velocity = Vec3::Zero();
    f32 age = 0.0f;
    f32 lifetime = 1.5f;
};

struct ParticleEmitterComponent {
    bool enabled = true;
    bool previewInEdit = true;
    bool localSpace = false;
    f32 emissionRate = 18.0f;
    f32 particleLifetime = 1.8f;
    f32 particleSize = 0.14f;
    Vec3 initialVelocity = Vec3(0.0f, 3.5f, 0.0f);
    f32 spread = 1.4f;
    f32 gravity = -5.5f;
    Vec3 color = Vec3(1.0f, 0.55f, 0.15f);
    u32 maxParticles = 128;

    f32 spawnAccumulator = 0.0f;
    std::vector<ParticleInstance> particles;
};

struct ClothParticle {
    Vec3 pos     = Vec3::Zero();
    Vec3 prevPos = Vec3::Zero();
    Vec3 vel     = Vec3::Zero();
    f32  invMass = 1.0f;
};

struct ClothConstraint {
    u32 idxA = 0;
    u32 idxB = 0;
    f32 restLength = 0.2f;
    f32 compliance = 0.0001f;
};

struct ClothComponent {
    bool enabled = true;
    bool previewInEdit = true;
    bool pinTopRow = true;
    u32  gridWidth = 12;
    u32  gridHeight = 10;
    f32  spacing = 0.25f;
    f32  compliance = 0.0002f;
    f32  damping = 0.992f;
    Vec3 gravity = Vec3(0.0f, -9.81f, 0.0f);
    Vec3 wind = Vec3(4.5f, 0.5f, 2.2f);
    f32  windTurbulence = 2.0f;

    bool initialized = false;
    f32  simTime = 0.0f;
    std::vector<ClothParticle> particles;
    std::vector<ClothConstraint> constraints;
    ResourceHandle dynamicVB;
    ResourceHandle dynamicVBs[2];
    ResourceHandle dynamicIB;
    u32 indexCount = 0;
};

struct TransformKeyframe {
    f32 time = 0.0f;
    Vec3 position = Vec3::Zero();
    Vec3 rotation = Vec3::Zero();
    Vec3 scale    = Vec3(1.0f, 1.0f, 1.0f);
};

struct AnimationComponent {
    bool playing = false;
    bool loop = true;
    f32 currentTime = 0.0f;
    f32 duration = 4.0f;
    std::vector<TransformKeyframe> keyframes;
};

struct NodeCodeComponent {
    std::string graphPath;
    bool enabled = true;
    bool autoStart = true;
    std::unordered_map<std::string, std::string> varOverrides;
};

struct ConstructInstanceComponent {
    std::string constructPath;
};

struct Sprite2DComponent {
    std::string texturePath;
    std::string flipbookPath;         // Optional .sflip.json multi-clip asset
    std::string activeClip   = "Idle";
    Vec4        tint         = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    Vec2        size         = Vec2(1.6f, 1.6f);
    Vec2        pivot        = Vec2(0.5f, 0.0f); // Bottom-center default (stands on ground)
    Vec2        uvMin        = Vec2(0.0f, 0.0f);
    Vec2        uvMax        = Vec2(1.0f, 1.0f);
    u32         gridCols     = 1u;
    u32         gridRows     = 1u;
    u32         currentFrame = 0u;
    f32         fps          = 10.0f;
    f32         animTimer    = 0.0f;
    f32         alphaCutoff  = 0.35f;
    f32         groundOffsetY = 0.0f; // Manual vertical fine-tune (m) to align feet flush on ground
    u32         billboardMode = 1u;   // 0=WorldPlane3D, 1=CylindricalY (HD-2D), 2=FullCameraBillboard
    bool        playing      = true;
    bool        loop         = true;
    bool        flipX        = false;
    bool        flipY        = false;
    bool        litPbr       = true;  // HD-2D: illuminated by StrataBake + lights + shadows
    bool        castShadow   = true;
    bool        pixelPerfect = false; // Uses Point/Nearest sampling (s3) — zero bilinear/trilinear blur!
    bool        visible      = true;

    // Directional / Key-driven Flipbook or Sprite Sheet map (accepts .sflip.json OR .png)
    std::string animIdle;
    std::string animUp;      // W
    std::string animDown;    // S
    std::string animLeft;    // A
    std::string animRight;   // D
    std::string animAttack;  // Click / F
    std::string animJump;    // Space
    std::string activeAnimSlotPath; // Runtime tracker so frame resets only on state change
};

struct CharacterControllerComponent {
    bool enabled          = true;
    bool isPlayer         = true;
    f32  moveSpeed        = 5.5f;
    f32  sprintMultiplier = 1.6f;
    f32  jumpVelocity     = 7.2f;
    f32  gravity          = -20.0f;
    f32  groundHeight     = 0.0f;
    f32  capsuleRadius    = 0.4f;
    f32  capsuleHeight    = 1.8f;
    f32  coyoteTime       = 0.12f;
    u32  cameraMode       = 1u;   // 0=FirstPerson, 1=ThirdPerson, 2=Side2_5D, 3=TopDown
    f32  cameraDistance   = 5.5f;
    f32  cameraHeight     = 2.2f;
    f32  mouseSensitivity = 0.003f;
    bool autoFlipSprite   = true;

    // Runtime state (not serialized)
    Vec3 velocity         = Vec3::Zero();
    f32  yaw              = 0.0f;
    f32  pitch            = -0.22f;
    bool isGrounded       = true;
    f32  coyoteTimer      = 0.0f;
};

struct HealthComponent {
    f32         maxHealth      = 100.0f;
    f32         currentHealth  = 100.0f;
    bool        invulnerable   = false;
    bool        destroyOnDeath = false;
    bool        isDead         = false;
    std::string onDamageSignal = "OnDamaged";
    std::string onDeathSignal  = "OnDeath";
};

struct TriggerVolumeComponent {
    bool        enabled         = true;
    Vec3        halfExtents     = Vec3(1.5f, 1.5f, 1.5f);
    f32         instantDamage   = 0.0f;
    f32         damagePerSecond = 0.0f;
    f32         healAmount      = 0.0f;
    bool        oneShot         = false;
    bool        triggered       = false;
    std::string targetTag       = "Player";
    std::string onEnterSignal   = "OnTriggerEnter";
    std::string onExitSignal    = "OnTriggerExit";

    // Runtime state
    bool        occupantInside  = false;
};

struct AIAgentComponent {
    bool        enabled          = true;
    u32         behaviorPreset   = 0u; // 0=Patrol&Chase, 1=Guard&Alert, 2=Flee, 3=BehaviorTree(.sbt.json)
    std::string behaviorTreePath;
    f32         moveSpeed        = 3.2f;
    f32         chaseSpeed       = 5.2f;
    f32         stoppingDistance = 1.6f;
    f32         patrolRadius     = 8.0f;
    f32         patrolWaitSec    = 1.5f;
    f32         sightRange       = 14.0f;
    f32         sightFovDeg      = 110.0f;
    f32         hearingRange     = 6.5f;
    f32         loseTargetSec    = 4.0f;
    f32         attackRange      = 2.1f;
    f32         attackDamage     = 15.0f;
    f32         attackCooldown   = 1.2f;
    std::string targetTag        = "Player";
    std::string onAlertSignal    = "OnEnemyAlert";
    std::string onAttackSignal   = "OnEnemyAttack";

    // Runtime AI Blackboard & Path state (used by EnemyAISystem + Live AI Debugger)
    u32               state              = 1u; // 0=Idle, 1=Patrol, 2=Investigate, 3=Chase, 4=Attack, 5=Flee
    Vec3              homePos            = Vec3::Zero();
    Vec3              lastKnownTargetPos = Vec3::Zero();
    Vec3              patrolTargetPos    = Vec3::Zero();
    bool              hasHome            = false;
    bool              hasPatrolTarget    = false;
    f32               alertLevel         = 0.0f; // 0..1
    f32               loseTimer          = 0.0f;
    f32               waitTimer          = 0.0f;
    f32               attackTimer        = 0.0f;
    f32               repathTimer        = 0.0f;
    std::vector<Vec3> currentPath;
    u32               pathIndex          = 0u;

    // Random S2D Variant Pool (.schar2d.json / .sanimbp.json / .sanimsrc.json / .sflip.json / .png)
    std::vector<std::string> spriteVariantPool;
    bool                     randomizeVariantOnSpawn = true;
    bool                     variantApplied          = false;
};

struct S2DAnimAnimComponent {
    bool        enabled           = true;
    std::string animSourcePath;     // .sanimsrc.json
    std::string animLogicGraphPath;  // .sanimbp.json
    f32         playbackRate      = 1.0f;
    bool        autoUpdateFromVel = true;

    // Live S2DAnim runtime instance state (also drives Live PIE Debugger in S2DAnim Studio)
    u32         currentStateId           = 0u;
    std::string activeStateName          = "Idle";
    std::string activeSequenceName       = "Idle";
    u32         activeSector             = 0u;
    u32         currentFrame             = 0u;
    i32         lastNotifiedFrame        = -1;
    f32         animTime                 = 0.0f;
    Vec2        facingDir                = Vec2(0.0f, 1.0f);
    bool        overrideActive           = false;
    std::string overrideSequenceName;
    f32         overrideTime             = 0.0f;
    bool        inTransitional           = false;
    std::string transitionalSequenceName;
    u32         pendingTargetStateId     = 0u;
    std::string pendingJumpStateName;
    bool        hitboxWindowActive       = false;
    bool        invulnerableWindowActive = false;
};

struct SkeletalAnimationComponent {
    bool        enabled      = true;
    std::string animFilePath;  // .fbx/.glb/.bvh containing skeletal animation (defaults to mesh sourcePath)
    std::string animGraphPath; // Optional .sanim3d.json State Machine (3D Anim Studio)
    i32         clipIndex    = 0;
    f32         playbackRate = 1.0f;
    bool        playing      = true;
    bool        loop         = true;
    f32         currentTime  = 0.0f;
    u32         activeStateId  = 1u;
    f32         stateTimeRatio = 0.0f;
};

// Native StrataEngine Animation Blueprint equivalent attached to any 3D character entity
struct AnimConstructComponent {
    bool        enabled             = true;
    std::string constructPath;      // .sanimconstruct.json State Machine
    std::string directClipPath;     // Direct .sanim.json (imported from .glb/.gltf/.fbx/.bvh/.mp4)
    bool        playInEditor        = true;
    bool        syncWithPlayer      = true;
    bool        enableFootLockIK    = false;
    bool        enableSpringInertia = false;
    f32         playRate            = 1.0f;
};

} // namespace StrataEngine
