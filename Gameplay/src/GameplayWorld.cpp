#include "Gameplay/GameplayWorld.hpp"
#include "Gameplay/GameplaySystem.hpp"
#include "Gameplay/ScriptManager.hpp"

namespace StrataEngine::Gameplay {

GameplayWorld::GameplayWorld() = default;
GameplayWorld::~GameplayWorld() { Shutdown(); }

bool GameplayWorld::Initialize() {
    if (initialized_) return true;

    gameplaySystem_ = std::make_unique<GameplaySystem>();
    if (!gameplaySystem_->Initialize(&registry_)) return false;

    scriptManager_ = std::make_unique<ScriptManager>();
    if (!scriptManager_->Initialize()) return false;

    initialized_ = true;
    return true;
}

void GameplayWorld::Shutdown() noexcept {
    if (!initialized_) return;
    scriptManager_.reset();
    gameplaySystem_.reset();
    registry_.clear();
    initialized_ = false;
}

void GameplayWorld::BeginFrame() noexcept {}

void GameplayWorld::Update(f32 deltaTime) noexcept {
    if (!initialized_) return;
    if (gameplaySystem_) gameplaySystem_->Update(deltaTime);
    if (scriptManager_) scriptManager_->Update(deltaTime);
}

void GameplayWorld::EndFrame() noexcept {}

entt::entity GameplayWorld::CreateEntity(const std::string& name) {
    entt::entity entity = registry_.create();
    auto& tag = registry_.emplace<TagComponent>(entity);
    tag.name = name;
    registry_.emplace<TransformComponent>(entity);
    return entity;
}

void GameplayWorld::DestroyEntity(entt::entity entity) noexcept {
    if (registry_.valid(entity)) {
        registry_.destroy(entity);
    }
}

} // namespace StrataEngine::Gameplay
