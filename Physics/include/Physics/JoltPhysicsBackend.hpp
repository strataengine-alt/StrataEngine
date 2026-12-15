#pragma once

#include "Core/CollisionProfile.hpp"
#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include <entt/entt.hpp>
#include <memory>
#include <vector>

namespace StrataEngine::Physics {

enum class ContactEventType : u8 {
    Hit          = 0,
    BeginOverlap = 1,
    EndOverlap   = 2
};

struct PhysicsContactEvent {
    ContactEventType type        = ContactEventType::Hit;
    entt::entity     entityA     = entt::null;
    entt::entity     entityB     = entt::null;
    Vec3             hitPosition = Vec3::Zero();
};

struct RaycastResult {
    bool         hit         = false;
    Vec3         hitPosition = Vec3::Zero();
    Vec3         hitNormal   = Vec3::Up();
    f32          fraction    = 1.0f;
    entt::entity hitEntity   = entt::null;
};

class JoltPhysicsBackend {
public:
    JoltPhysicsBackend();
    ~JoltPhysicsBackend();

    bool Initialize();
    void Shutdown() noexcept;

    void SyncFromRegistry(entt::registry* registry, f32 dt);
    void Step(f32 dt) noexcept;
    void SyncToRegistry(entt::registry* registry);

    static JoltPhysicsBackend* GetActive() noexcept;

    void AddImpulse(entt::entity entity, const Vec3& impulse) noexcept;
    void AddForce(entt::entity entity, const Vec3& force) noexcept;
    void SetSimulatePhysics(entt::entity entity, bool simulate) noexcept;
    RaycastResult Raycast(const Vec3& origin, const Vec3& direction, f32 maxDistance,
                          bool ignoreTriggers = true, entt::entity ignoreEntity = entt::null,
                          CollisionChannel traceChannel = CollisionChannel::Visibility) const noexcept;

    std::vector<PhysicsContactEvent> ConsumeContactEvents();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace StrataEngine::Physics
