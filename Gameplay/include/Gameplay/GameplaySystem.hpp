#pragma once

#include "Core/ECS.hpp"

namespace StrataEngine::Gameplay {

class GameplaySystem {
public:
    bool Initialize(entt::registry* registry) noexcept;
    void Update(f32 deltaTime) noexcept;

private:
    entt::registry* registry_ = nullptr;
};

} // namespace StrataEngine::Gameplay
