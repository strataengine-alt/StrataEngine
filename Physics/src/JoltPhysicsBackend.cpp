#include "Physics/JoltPhysicsBackend.hpp"
#include "Core/JobSystem.hpp"

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/FixedSizeFreeList.h>
#include <Jolt/Core/JobSystemWithBarrier.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Physics {

namespace Layers {
static constexpr JPH::ObjectLayer NON_MOVING = 0;
static constexpr JPH::ObjectLayer MOVING     = 1;
static constexpr JPH::ObjectLayer TRIGGER    = 2;
static constexpr JPH::ObjectLayer NUM_LAYERS = 3;
} // namespace Layers

namespace BroadPhaseLayers {
static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
static constexpr JPH::BroadPhaseLayer MOVING(1);
static constexpr JPH::BroadPhaseLayer TRIGGER(2);
static constexpr JPH::uint NUM_LAYERS(3);
} // namespace BroadPhaseLayers

namespace {

JoltPhysicsBackend* s_activeBackend = nullptr;
bool s_joltTypesRegistered = false;

static constexpr JPH::uint kMaxBodies             = 16384;
static constexpr JPH::uint kMaxBodyPairs          = 65536;
static constexpr JPH::uint kMaxContactConstraints = 10240;

entt::entity BodyUserDataToEntity(JPH::uint64 userData) noexcept {
    if (userData == 0) return entt::null;
    return static_cast<entt::entity>(static_cast<u32>(userData - 1ull));
}

JPH::uint64 EntityToBodyUserData(entt::entity e) noexcept {
    if (e == entt::null) return 0ull;
    return static_cast<JPH::uint64>(static_cast<u32>(e)) + 1ull;
}

class StrataJoltJobSystem final : public JPH::JobSystemWithBarrier {
public:
    JPH_OVERRIDE_NEW_DELETE

    StrataJoltJobSystem(JPH::uint inMaxJobs, JPH::uint inMaxBarriers) {
        JobSystemWithBarrier::Init(inMaxBarriers);
        mJobs.Init(inMaxJobs, inMaxJobs);
    }

    int GetMaxConcurrency() const override {
        return std::max(1, static_cast<int>(StrataEngine::JobSystem::GetWorkerCount()) + 1);
    }

    JobHandle CreateJob(const char* inName, JPH::ColorArg inColor, const JobFunction& inJobFunction, JPH::uint32 inNumDependencies = 0) override {
        JPH::uint32 index = JPH::FixedSizeFreeList<Job>::cInvalidObjectIndex;
        for (;;) {
            index = mJobs.ConstructObject(inName, inColor, this, inJobFunction, inNumDependencies);
            if (index != JPH::FixedSizeFreeList<Job>::cInvalidObjectIndex) break;
            std::this_thread::yield();
        }
        Job* job = &mJobs.Get(index);
        JobHandle handle(job);
        if (inNumDependencies == 0) {
            QueueJob(job);
        }
        return handle;
    }

    void CreateJobs(const char* inName, JPH::ColorArg inColor, const JobFunction& inJobFunction, JobHandle* outJobs, JPH::uint32 inNumJobs, JPH::uint32 inNumDependencies = 0) override {
        for (JPH::uint32 i = 0; i < inNumJobs; ++i) {
            outJobs[i] = CreateJob(inName, inColor, inJobFunction, inNumDependencies);
        }
    }

protected:
    void QueueJob(Job* inJob) override {
        inJob->AddRef();
        if (StrataEngine::JobSystem::IsRunning()) {
            StrataEngine::JobSystem::Execute([inJob]() {
                inJob->Execute();
                inJob->Release();
            });
        } else {
            inJob->Execute();
            inJob->Release();
        }
    }

    void QueueJobs(Job** inJobs, JPH::uint inNumJobs) override {
        for (JPH::uint i = 0; i < inNumJobs; ++i) {
            QueueJob(inJobs[i]);
        }
    }

    void FreeJob(Job* inJob) override {
        mJobs.DestructObject(inJob);
    }

private:
    JPH::FixedSizeFreeList<Job> mJobs;
};

struct BodyMeta {
    entt::entity     entity   = entt::null;
    bool             isSensor = false;
    bool             isStatic = false;
    CollisionProfile profile{};
};

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BPLayerInterfaceImpl() {
        mObjectToBroadPhase[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        mObjectToBroadPhase[Layers::MOVING]     = BroadPhaseLayers::MOVING;
        mObjectToBroadPhase[Layers::TRIGGER]    = BroadPhaseLayers::TRIGGER;
    }
    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return mObjectToBroadPhase[inLayer];
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        switch (inLayer.GetValue()) {
            case 0:  return "NON_MOVING";
            case 1:  return "MOVING";
            default: return "TRIGGER";
        }
    }
#endif
private:
    JPH::BroadPhaseLayer mObjectToBroadPhase[Layers::NUM_LAYERS];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        if (inLayer1 == Layers::NON_MOVING) return inLayer2 == BroadPhaseLayers::MOVING;
        if (inLayer1 == Layers::TRIGGER)    return inLayer2 == BroadPhaseLayers::MOVING;
        return true;
    }
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
        if (inObject1 == Layers::NON_MOVING) return inObject2 == Layers::MOVING;
        if (inObject1 == Layers::TRIGGER)    return inObject2 == Layers::MOVING;
        return true;
    }
};

class IgnoreTriggersObjectFilter final : public JPH::ObjectLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer) const override {
        return inLayer != Layers::TRIGGER;
    }
};

class StrataContactListener final : public JPH::ContactListener {
public:
    struct MetaSlot {
        JPH::uint32 idAndSeq = JPH::BodyID::cInvalidBodyID;
        BodyMeta    meta{};
    };

    std::mutex queueMutex;
    std::vector<PhysicsContactEvent> pendingEvents;
    std::vector<MetaSlot> bodyMetaTable;

    StrataContactListener() : bodyMetaTable(kMaxBodies) {}

    void RegisterBody(const JPH::BodyID& id, const BodyMeta& meta) {
        if (id.IsInvalid()) return;
        const JPH::uint32 idx = id.GetIndex();
        if (idx >= bodyMetaTable.size()) return;
        bodyMetaTable[idx].meta = meta;
        bodyMetaTable[idx].idAndSeq = id.GetIndexAndSequenceNumber();
    }

    void UnregisterBody(const JPH::BodyID& id) {
        if (id.IsInvalid()) return;
        const JPH::uint32 idx = id.GetIndex();
        if (idx >= bodyMetaTable.size()) return;
        if (bodyMetaTable[idx].idAndSeq == id.GetIndexAndSequenceNumber()) {
            bodyMetaTable[idx].idAndSeq = JPH::BodyID::cInvalidBodyID;
            bodyMetaTable[idx].meta = {};
        }
    }

    void ClearMeta() {
        for (auto& slot : bodyMetaTable) {
            slot.idAndSeq = JPH::BodyID::cInvalidBodyID;
            slot.meta = {};
        }
    }

    // Lock-free O(1) lookup safe during multi-threaded PhysicsSystem::Update (table mutated only on main thread outside Step)
    bool TryGetMeta(const JPH::BodyID& id, BodyMeta& out) const noexcept {
        if (id.IsInvalid()) return false;
        const JPH::uint32 idx = id.GetIndex();
        if (idx >= bodyMetaTable.size()) return false;
        const auto& slot = bodyMetaTable[idx];
        if (slot.idAndSeq != id.GetIndexAndSequenceNumber()) return false;
        out = slot.meta;
        return true;
    }

    JPH::ValidateResult OnContactValidate(const JPH::Body& inBody1, const JPH::Body& inBody2,
                                          JPH::RVec3Arg, const JPH::CollideShapeResult&) override {
        BodyMeta metaA{}, metaB{};
        if (TryGetMeta(inBody1.GetID(), metaA) && TryGetMeta(inBody2.GetID(), metaB)) {
            if (CollisionProfile::ResolvePairResponse(metaA.profile, metaB.profile) == CollisionResponse::Ignore) {
                return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
            }
        }
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }

    void OnContactAdded(const JPH::Body& inBody1, const JPH::Body& inBody2,
                        const JPH::ContactManifold& inManifold, JPH::ContactSettings& ioSettings) override {
        entt::entity eA = BodyUserDataToEntity(inBody1.GetUserData());
        entt::entity eB = BodyUserDataToEntity(inBody2.GetUserData());
        if (eA == entt::null || eB == entt::null || eA == eB) return;

        BodyMeta metaA{}, metaB{};
        const bool hasMeta = TryGetMeta(inBody1.GetID(), metaA) && TryGetMeta(inBody2.GetID(), metaB);

        CollisionResponse pairResp = CollisionResponse::Block;
        if (hasMeta) {
            pairResp = CollisionProfile::ResolvePairResponse(metaA.profile, metaB.profile);
        }
        if (pairResp == CollisionResponse::Ignore) return;

        const bool isOverlap = inBody1.IsSensor() || inBody2.IsSensor() || (pairResp == CollisionResponse::Overlap);
        if (isOverlap) {
            ioSettings.mIsSensor = true;
            if (hasMeta && !metaA.profile.generateOverlapEvents && !metaB.profile.generateOverlapEvents) {
                return;
            }
        } else {
            if (hasMeta && !metaA.profile.notifyRigidBodyCollision && !metaB.profile.notifyRigidBodyCollision) {
                return;
            }
        }

        Vec3 pt = Vec3::Zero();
        if (!inManifold.mRelativeContactPointsOn1.empty()) {
            JPH::RVec3 worldPt = inManifold.GetWorldSpaceContactPointOn1(0);
            pt = Vec3(static_cast<f32>(worldPt.GetX()), static_cast<f32>(worldPt.GetY()), static_cast<f32>(worldPt.GetZ()));
        }

        PhysicsContactEvent ev{};
        ev.type        = isOverlap ? ContactEventType::BeginOverlap : ContactEventType::Hit;
        ev.entityA     = eA;
        ev.entityB     = eB;
        ev.hitPosition = pt;

        std::lock_guard<std::mutex> lock(queueMutex);
        pendingEvents.push_back(ev);
    }

    void OnContactRemoved(const JPH::SubShapeIDPair& inSubShapePair) override {
        BodyMeta metaA{}, metaB{};
        if (!TryGetMeta(inSubShapePair.GetBody1ID(), metaA) || !TryGetMeta(inSubShapePair.GetBody2ID(), metaB)) {
            return;
        }
        if (metaA.entity == entt::null || metaB.entity == entt::null || metaA.entity == metaB.entity) {
            return;
        }

        const CollisionResponse pairResp = CollisionProfile::ResolvePairResponse(metaA.profile, metaB.profile);
        const bool isOverlap = metaA.isSensor || metaB.isSensor || (pairResp == CollisionResponse::Overlap);
        if (!isOverlap) return;
        if (!metaA.profile.generateOverlapEvents && !metaB.profile.generateOverlapEvents) return;

        PhysicsContactEvent ev{};
        ev.type    = ContactEventType::EndOverlap;
        ev.entityA = metaA.entity;
        ev.entityB = metaB.entity;

        std::lock_guard<std::mutex> lock(queueMutex);
        pendingEvents.push_back(ev);
    }
};

} // namespace

struct JoltPhysicsBackend::Impl {
    BPLayerInterfaceImpl bpLayerInterface;
    ObjectVsBroadPhaseLayerFilterImpl objVsBpFilter;
    ObjectLayerPairFilterImpl objPairFilter;
    StrataContactListener contactListener;

    std::unique_ptr<JPH::TempAllocatorImpl> tempAllocator;
    std::unique_ptr<StrataJoltJobSystem> jobSystem;
    std::unique_ptr<JPH::PhysicsSystem> physicsSystem;

    std::unordered_map<entt::entity, JPH::BodyID> entityBodies;
};

JoltPhysicsBackend::JoltPhysicsBackend() = default;
JoltPhysicsBackend::~JoltPhysicsBackend() { Shutdown(); }

JoltPhysicsBackend* JoltPhysicsBackend::GetActive() noexcept {
    return s_activeBackend;
}

bool JoltPhysicsBackend::Initialize() {
    if (impl_) {
        s_activeBackend = this;
        return true;
    }

    if (!s_joltTypesRegistered) {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
        s_joltTypesRegistered = true;
    }

    impl_ = std::make_unique<Impl>();
    impl_->tempAllocator = std::make_unique<JPH::TempAllocatorImpl>(16 * 1024 * 1024);
    impl_->jobSystem = std::make_unique<StrataJoltJobSystem>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers);

    impl_->physicsSystem = std::make_unique<JPH::PhysicsSystem>();
    impl_->physicsSystem->Init(
        kMaxBodies, 0, kMaxBodyPairs, kMaxContactConstraints,
        impl_->bpLayerInterface,
        impl_->objVsBpFilter,
        impl_->objPairFilter
    );
    impl_->physicsSystem->SetGravity(JPH::Vec3(0.0f, -9.81f, 0.0f));
    impl_->physicsSystem->SetContactListener(&impl_->contactListener);
    s_activeBackend = this;
    return true;
}

void JoltPhysicsBackend::Shutdown() noexcept {
    if (s_activeBackend == this) s_activeBackend = nullptr;
    if (!impl_) return;
    if (impl_->physicsSystem) {
        impl_->physicsSystem->SetContactListener(nullptr);
        auto& bodyInterface = impl_->physicsSystem->GetBodyInterface();
        for (const auto& [ent, id] : impl_->entityBodies) {
            if (!id.IsInvalid()) {
                bodyInterface.RemoveBody(id);
                bodyInterface.DestroyBody(id);
            }
        }
        impl_->entityBodies.clear();
        impl_->contactListener.ClearMeta();
    }
    impl_.reset();
}

void JoltPhysicsBackend::SyncFromRegistry(entt::registry* registry, f32 /*dt*/) {
    if (!impl_ || !impl_->physicsSystem || !registry) return;
    auto& bodyInterface = impl_->physicsSystem->GetBodyInterface();

    for (auto it = impl_->entityBodies.begin(); it != impl_->entityBodies.end(); ) {
        if (!registry->valid(it->first) ||
            (!registry->all_of<RigidBodyComponent>(it->first) && !registry->all_of<ColliderComponent>(it->first))) {
            if (!it->second.IsInvalid()) {
                impl_->contactListener.UnregisterBody(it->second);
                bodyInterface.RemoveBody(it->second);
                bodyInterface.DestroyBody(it->second);
            }
            it = impl_->entityBodies.erase(it);
        } else {
            ++it;
        }
    }

    for (auto [entity, tr] : registry->view<TransformComponent>().each()) {
        const auto* rb  = registry->try_get<RigidBodyComponent>(entity);
        const auto* col = registry->try_get<ColliderComponent>(entity);
        if (!rb && !col) continue;
        if (col && col->collisionEnabled == ColliderComponent::CollisionEnabled::NoCollision) continue;

        CollisionProfile profile{};
        if (col) {
            profile = col->collision;
            if (col->isTrigger && profile.preset == CollisionPreset::BlockAll) {
                profile.ApplyPreset(CollisionPreset::TriggerVolume);
            }
        } else if (rb && !rb->isStatic) {
            profile.ApplyPreset(CollisionPreset::PhysicsProp);
        }

        const bool isQueryOnly = (col && col->collisionEnabled == ColliderComponent::CollisionEnabled::QueryOnly);
        const bool isSensor = (col && col->isTrigger) || isQueryOnly ||
                              (profile.preset == CollisionPreset::TriggerVolume) ||
                              (profile.objectChannel == CollisionChannel::Trigger);
        const bool isStatic = rb ? rb->isStatic : true;
        const bool isKin    = rb ? rb->isKinematic : false;

        auto it = impl_->entityBodies.find(entity);
        if (it == impl_->entityBodies.end()) {
            JPH::ShapeRefC shape;
            bool forceStatic = isStatic;

            if (col) {
                if (col->type == ColliderComponent::Type::Sphere) {
                    f32 r = std::max(0.05f, col->sphereRadius * std::max({ std::abs(tr.scale.x), std::abs(tr.scale.y), std::abs(tr.scale.z) }));
                    shape = new JPH::SphereShape(r);
                } else if (col->type == ColliderComponent::Type::Capsule) {
                    f32 halfH = std::max(0.05f, col->capsuleHeight * 0.5f * std::abs(tr.scale.y));
                    f32 r     = std::max(0.05f, col->capsuleRadius * std::max(std::abs(tr.scale.x), std::abs(tr.scale.z)));
                    shape = new JPH::CapsuleShape(halfH, r);
                } else if (col->type == ColliderComponent::Type::Mesh) {
                    if (const auto* mc = registry->try_get<MeshComponent>(entity);
                        mc && !mc->cpuVertices.empty() && mc->cpuIndices.size() >= 3)
                    {
                        JPH::VertexList jVerts;
                        jVerts.reserve(mc->cpuVertices.size());
                        for (const auto& v : mc->cpuVertices) {
                            jVerts.push_back(JPH::Float3(v.x * tr.scale.x, v.y * tr.scale.y, v.z * tr.scale.z));
                        }
                        JPH::IndexedTriangleList jTris;
                        jTris.reserve(mc->cpuIndices.size() / 3);
                        for (size_t i = 0; i + 2 < mc->cpuIndices.size(); i += 3) {
                            jTris.push_back(JPH::IndexedTriangle(mc->cpuIndices[i], mc->cpuIndices[i + 1], mc->cpuIndices[i + 2]));
                        }
                        JPH::MeshShapeSettings meshSettings(jVerts, jTris);
                        auto result = meshSettings.Create();
                        if (result.IsValid()) {
                            shape = result.Get();
                            forceStatic = true;
                        }
                    }
                }
            }

            if (!shape) {
                Vec3 halfExtents(
                    std::max(0.05f, std::abs(tr.scale.x) * 0.5f),
                    std::max(0.05f, std::abs(tr.scale.y) * 0.5f),
                    std::max(0.05f, std::abs(tr.scale.z) * 0.5f)
                );
                if (col && col->type == ColliderComponent::Type::Box) {
                    halfExtents = Vec3(
                        std::max(0.05f, std::abs(col->boxSize.x * tr.scale.x) * 0.5f),
                        std::max(0.05f, std::abs(col->boxSize.y * tr.scale.y) * 0.5f),
                        std::max(0.05f, std::abs(col->boxSize.z * tr.scale.z) * 0.5f)
                    );
                }
                shape = new JPH::BoxShape(JPH::Vec3(halfExtents.x, halfExtents.y, halfExtents.z));
            }

            JPH::EMotionType motion = forceStatic ? JPH::EMotionType::Static
                                                  : (isKin ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic);
            JPH::ObjectLayer layer = isSensor ? Layers::TRIGGER
                                              : (forceStatic ? Layers::NON_MOVING : Layers::MOVING);

            JPH::Quat q = JPH::Quat::sEulerAngles(JPH::Vec3(tr.rotation.x, tr.rotation.y, tr.rotation.z));
            JPH::Vec3 rotatedCenter = col
                ? (q * JPH::Vec3(col->center.x * tr.scale.x, col->center.y * tr.scale.y, col->center.z * tr.scale.z))
                : JPH::Vec3::sZero();
            JPH::RVec3 pos(
                tr.position.x + rotatedCenter.GetX(),
                tr.position.y + rotatedCenter.GetY(),
                tr.position.z + rotatedCenter.GetZ()
            );
            JPH::BodyCreationSettings bcs(shape, pos, q, motion, layer);
            bcs.mIsSensor    = isSensor;
            bcs.mFriction    = rb ? rb->friction : 0.5f;
            bcs.mRestitution = rb ? rb->restitution : 0.0f;
            bcs.mUserData    = EntityToBodyUserData(entity);
            if (rb && motion == JPH::EMotionType::Dynamic && rb->mass > 0.001f) {
                bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
                bcs.mMassPropertiesOverride.mMass = rb->mass;
            }
            if (isSensor && isKin) {
                bcs.mCollideKinematicVsNonDynamic = true;
            }

            JPH::Body* body = bodyInterface.CreateBody(bcs);
            if (body) {
                JPH::EActivation act = (forceStatic && !isSensor) ? JPH::EActivation::DontActivate : JPH::EActivation::Activate;
                bodyInterface.AddBody(body->GetID(), act);
                if (rb && motion == JPH::EMotionType::Dynamic && rb->velocity.Length() > 0.001f) {
                    bodyInterface.SetLinearVelocity(body->GetID(), JPH::Vec3(rb->velocity.x, rb->velocity.y, rb->velocity.z));
                }
                impl_->entityBodies[entity] = body->GetID();
                impl_->contactListener.RegisterBody(body->GetID(), BodyMeta{ entity, isSensor, forceStatic, profile });
            }
        } else {
            JPH::BodyID id = it->second;
            if (!id.IsInvalid()) {
                // Only update kinematic bodies from ECS transform; dynamic bodies stay Jolt-driven so sleeping works properly
                if (isKin && !isStatic) {
                    JPH::Quat q = JPH::Quat::sEulerAngles(JPH::Vec3(tr.rotation.x, tr.rotation.y, tr.rotation.z));
                    JPH::Vec3 rotatedCenter = col
                        ? (q * JPH::Vec3(col->center.x * tr.scale.x, col->center.y * tr.scale.y, col->center.z * tr.scale.z))
                        : JPH::Vec3::sZero();
                    JPH::RVec3 targetPos(
                        tr.position.x + rotatedCenter.GetX(),
                        tr.position.y + rotatedCenter.GetY(),
                        tr.position.z + rotatedCenter.GetZ()
                    );
                    bodyInterface.MoveKinematic(id, targetPos, q, 1.0f / 60.0f);
                } else if (isStatic) {
                    // Always keep static/query colliders synced with their entity's TransformComponent!
                    JPH::Quat q = JPH::Quat::sEulerAngles(JPH::Vec3(tr.rotation.x, tr.rotation.y, tr.rotation.z));
                    JPH::Vec3 rotatedCenter = col
                        ? (q * JPH::Vec3(col->center.x * tr.scale.x, col->center.y * tr.scale.y, col->center.z * tr.scale.z))
                        : JPH::Vec3::sZero();
                    JPH::RVec3 targetPos(
                        tr.position.x + rotatedCenter.GetX(),
                        tr.position.y + rotatedCenter.GetY(),
                        tr.position.z + rotatedCenter.GetZ()
                    );
                    bodyInterface.SetPositionAndRotationWhenChanged(id, targetPos, q, JPH::EActivation::DontActivate);
                }
            }
        }
    }
}

void JoltPhysicsBackend::Step(f32 dt) noexcept {
    if (!impl_ || !impl_->physicsSystem || dt <= 0.0f) return;
    const int collisionSteps = std::clamp(static_cast<int>(std::ceil(dt * 60.0f)), 1, 4);
    impl_->physicsSystem->Update(dt, collisionSteps, impl_->tempAllocator.get(), impl_->jobSystem.get());
}

void JoltPhysicsBackend::SyncToRegistry(entt::registry* registry) {
    if (!impl_ || !impl_->physicsSystem || !registry) return;
    auto& bodyInterface = impl_->physicsSystem->GetBodyInterface();

    for (auto& [entity, id] : impl_->entityBodies) {
        if (!registry->valid(entity) || id.IsInvalid()) continue;
        auto* rb = registry->try_get<RigidBodyComponent>(entity);
        auto* tr = registry->try_get<TransformComponent>(entity);
        if (!rb || !tr || rb->isStatic) continue;

        if (!bodyInterface.IsActive(id)) continue;

        const auto* col = registry->try_get<ColliderComponent>(entity);
        JPH::RVec3 pos;
        JPH::Quat  rot;
        bodyInterface.GetPositionAndRotation(id, pos, rot);
        JPH::Vec3 euler = rot.GetEulerAngles();
        JPH::Vec3 vel   = bodyInterface.GetLinearVelocity(id);
        JPH::Vec3 rotatedCenter = col
            ? (rot * JPH::Vec3(col->center.x * tr->scale.x, col->center.y * tr->scale.y, col->center.z * tr->scale.z))
            : JPH::Vec3::sZero();

        tr->position = Vec3(
            static_cast<f32>(pos.GetX()) - rotatedCenter.GetX(),
            static_cast<f32>(pos.GetY()) - rotatedCenter.GetY(),
            static_cast<f32>(pos.GetZ()) - rotatedCenter.GetZ()
        );
        tr->rotation = Vec3(euler.GetX(), euler.GetY(), euler.GetZ());
        tr->shadowCacheDirty = true;
        rb->velocity = Vec3(vel.GetX(), vel.GetY(), vel.GetZ());
    }
}

void JoltPhysicsBackend::AddImpulse(entt::entity entity, const Vec3& impulse) noexcept {
    if (!impl_ || !impl_->physicsSystem || entity == entt::null) return;
    auto it = impl_->entityBodies.find(entity);
    if (it == impl_->entityBodies.end() || it->second.IsInvalid()) return;
    auto& bodyInterface = impl_->physicsSystem->GetBodyInterface();
    bodyInterface.ActivateBody(it->second);
    bodyInterface.AddImpulse(it->second, JPH::Vec3(impulse.x, impulse.y, impulse.z));
}

void JoltPhysicsBackend::AddForce(entt::entity entity, const Vec3& force) noexcept {
    if (!impl_ || !impl_->physicsSystem || entity == entt::null) return;
    auto it = impl_->entityBodies.find(entity);
    if (it == impl_->entityBodies.end() || it->second.IsInvalid()) return;
    auto& bodyInterface = impl_->physicsSystem->GetBodyInterface();
    bodyInterface.ActivateBody(it->second);
    bodyInterface.AddForce(it->second, JPH::Vec3(force.x, force.y, force.z));
}

void JoltPhysicsBackend::SetSimulatePhysics(entt::entity entity, bool simulate) noexcept {
    if (!impl_ || !impl_->physicsSystem || entity == entt::null) return;
    auto it = impl_->entityBodies.find(entity);
    if (it == impl_->entityBodies.end() || it->second.IsInvalid()) return;
    auto& bodyInterface = impl_->physicsSystem->GetBodyInterface();
    bodyInterface.SetMotionType(it->second, simulate ? JPH::EMotionType::Dynamic : JPH::EMotionType::Kinematic, JPH::EActivation::Activate);
}

RaycastResult JoltPhysicsBackend::Raycast(const Vec3& origin, const Vec3& direction, f32 maxDistance,
                                          bool ignoreTriggers, entt::entity ignoreEntity,
                                          CollisionChannel /*traceChannel*/) const noexcept {
    RaycastResult res{};
    if (!impl_ || !impl_->physicsSystem) return res;

    Vec3 dir = direction.Normalized();
    if (dir.Length() < 1e-5f || maxDistance <= 0.001f) return res;

    JPH::RRayCast ray(
        JPH::RVec3(origin.x, origin.y, origin.z),
        JPH::Vec3(dir.x * maxDistance, dir.y * maxDistance, dir.z * maxDistance)
    );

    JPH::RayCastResult hit{};
    IgnoreTriggersObjectFilter noTriggersFilter;
    JPH::BroadPhaseLayerFilter defaultBpFilter;
    JPH::ObjectLayerFilter defaultObjFilter;
    const JPH::ObjectLayerFilter& objFilter = ignoreTriggers
        ? static_cast<const JPH::ObjectLayerFilter&>(noTriggersFilter)
        : static_cast<const JPH::ObjectLayerFilter&>(defaultObjFilter);

    std::unique_ptr<JPH::IgnoreSingleBodyFilter> selfFilter;
    if (ignoreEntity != entt::null) {
        auto it = impl_->entityBodies.find(ignoreEntity);
        if (it != impl_->entityBodies.end() && !it->second.IsInvalid()) {
            selfFilter = std::make_unique<JPH::IgnoreSingleBodyFilter>(it->second);
        }
    }
    JPH::BodyFilter defaultBodyFilter;
    const JPH::BodyFilter& bodyFilter = selfFilter
        ? static_cast<const JPH::BodyFilter&>(*selfFilter)
        : defaultBodyFilter;

    const auto& narrowPhase = impl_->physicsSystem->GetNarrowPhaseQuery();
    if (narrowPhase.CastRay(ray, hit, defaultBpFilter, objFilter, bodyFilter)) {
        res.hit      = true;
        res.fraction = hit.mFraction;
        JPH::RVec3 worldPt = ray.GetPointOnRay(hit.mFraction);
        res.hitPosition = Vec3(static_cast<f32>(worldPt.GetX()), static_cast<f32>(worldPt.GetY()), static_cast<f32>(worldPt.GetZ()));

        JPH::BodyLockRead lock(impl_->physicsSystem->GetBodyLockInterface(), hit.mBodyID);
        if (lock.Succeeded()) {
            const JPH::Body& b = lock.GetBody();
            res.hitEntity = BodyUserDataToEntity(b.GetUserData());
            JPH::Vec3 nrm = b.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, worldPt);
            res.hitNormal = Vec3(nrm.GetX(), nrm.GetY(), nrm.GetZ()).Normalized();
        }
    }
    return res;
}

std::vector<PhysicsContactEvent> JoltPhysicsBackend::ConsumeContactEvents() {
    std::vector<PhysicsContactEvent> out;
    if (!impl_) return out;
    std::lock_guard<std::mutex> lock(impl_->contactListener.queueMutex);
    out.swap(impl_->contactListener.pendingEvents);
    return out;
}

} // namespace StrataEngine::Physics
