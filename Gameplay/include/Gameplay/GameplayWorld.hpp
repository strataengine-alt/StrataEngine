#pragma once

#include "Core/ECS.hpp"
#include "Core/Math.hpp"
#include "Core/StrataCompat.hpp"
#include <memory>
#include <string>

namespace StrataEngine::Gameplay {

class GameplaySystem;
class ScriptManager;

class GameplayWorld {
public:
    GameplayWorld();
    ~GameplayWorld();

    bool Initialize();
    void Shutdown() noexcept;

    void BeginFrame() noexcept;
    void Update(f32 deltaTime) noexcept;
    void EndFrame() noexcept;

    entt::entity CreateEntity(const std::string& name = "Entity");
    void DestroyEntity(entt::entity entity) noexcept;

    template<typename T, typename... Args>
    T& AddComponent(entt::entity entity, Args&&... args) {
        return registry_.emplace<T>(entity, std::forward<Args>(args)...);
    }

    template<typename T>
    void RemoveComponent(entt::entity entity) {
        registry_.remove<T>(entity);
    }

    template<typename T>
    T& GetComponent(entt::entity entity) {
        return registry_.get<T>(entity);
    }

    template<typename T>
    bool HasComponent(entt::entity entity) const {
        return registry_.all_of<T>(entity);
    }

    entt::registry* GetRegistry() noexcept { return &registry_; }

private:
    entt::registry registry_;
    std::unique_ptr<GameplaySystem> gameplaySystem_;
    std::unique_ptr<ScriptManager> scriptManager_;
    bool initialized_ = false;
};

} // namespace StrataEngine::Gameplay
