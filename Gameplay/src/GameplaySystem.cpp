#include "Gameplay/GameplaySystem.hpp"

namespace StrataEngine::Gameplay {

bool GameplaySystem::Initialize(entt::registry* registry) noexcept {
    registry_ = registry;
    return registry_ != nullptr;
}

void GameplaySystem::Update(f32 deltaTime) noexcept {
    (void)deltaTime;
    if (!registry_) return;
}

} // namespace StrataEngine::Gameplay
