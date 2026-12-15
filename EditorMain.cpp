#include "Audio/AudioEngine.hpp"
#include "Editor/AppBase.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ViewportPanel.hpp"
#include "Gameplay/GameplayWorld.hpp"
#include "Physics/JoltPhysicsBackend.hpp"

#include <Windows.h>
#include <algorithm>
#include <chrono>

namespace {

class StrataEditorApp final : public StrataEngine::Editor::AppBase {
public:
    bool InitScene() {
        world_.Initialize();
        physics_.Initialize();

        StrataEngine::Audio::AudioConfig audioCfg{};
        audio_.Initialize(audioCfg);

        // Suelo estático
        auto floor = world_.CreateEntity("Floor");
        auto& floorTr = world_.GetComponent<StrataEngine::TransformComponent>(floor);
        floorTr.position = StrataEngine::Vec3(0.0f, -1.0f, 0.0f);
        floorTr.scale    = StrataEngine::Vec3(12.0f, 0.5f, 12.0f);
        auto& floorRb = world_.AddComponent<StrataEngine::RigidBodyComponent>(floor);
        floorRb.isStatic = true;
        auto& floorCol = world_.AddComponent<StrataEngine::ColliderComponent>(floor);
        floorCol.boxSize = floorTr.scale;

        // Cubo dinámico cayendo por gravedad
        auto cube = world_.CreateEntity("Falling Cube");
        auto& cubeTr = world_.GetComponent<StrataEngine::TransformComponent>(cube);
        cubeTr.position = StrataEngine::Vec3(0.0f, 4.0f, 0.0f);
        auto& cubeRb = world_.AddComponent<StrataEngine::RigidBodyComponent>(cube);
        cubeRb.mass = 1.0f;
        cubeRb.restitution = 0.35f;
        auto& cubeCol = world_.AddComponent<StrataEngine::ColliderComponent>(cube);
        cubeCol.boxSize = StrataEngine::Vec3(1.0f, 1.0f, 1.0f);

        StrataEngine::EditorContext::SetRegistry(world_.GetRegistry());
        if (auto* vp = StrataEngine::EditorContext::GetViewportPanel()) {
            vp->Initialize(1280, 720);
        }

        lastTime_ = std::chrono::steady_clock::now();
        return true;
    }

    void ShutdownScene() {
        if (auto* vp = StrataEngine::EditorContext::GetViewportPanel()) {
            vp->Shutdown();
        }
        audio_.Shutdown();
        physics_.Shutdown();
        world_.Shutdown();
    }

protected:
    void OnUpdate() noexcept override {
        auto now = std::chrono::steady_clock::now();
        f32 dt = std::chrono::duration<f32>(now - lastTime_).count();
        lastTime_ = now;
        dt = std::clamp(dt, 0.001f, 0.05f);

        if (auto* vp = StrataEngine::EditorContext::GetViewportPanel()) {
            vp->UpdateCamera(dt);
        }

        world_.Update(dt);
        physics_.SyncFromRegistry(world_.GetRegistry(), dt);
        physics_.Step(dt);
        physics_.SyncToRegistry(world_.GetRegistry());
        audio_.Update(dt);
    }

private:
    StrataEngine::Gameplay::GameplayWorld world_;
    StrataEngine::Physics::JoltPhysicsBackend physics_;
    StrataEngine::Audio::AudioEngine audio_;
    std::chrono::steady_clock::time_point lastTime_;
};

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    StrataEditorApp app;
    StrataEngine::Editor::AppDesc desc{};
    if (!app.Initialize(desc)) {
        return -1;
    }

    app.InitScene();
    i32 exitCode = app.Run();
    app.ShutdownScene();
    app.Shutdown();
    return exitCode;
}
