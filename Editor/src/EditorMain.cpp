#include "Assets/GltfImporter.hpp"
#include "Assets/StaticMeshCache.hpp"
#include "Audio/AudioEngine.hpp"
#include "Core/PathResolver.hpp"
#include "Editor/AppBase.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "Gameplay/GameplayWorld.hpp"
#include "Physics/JoltPhysicsBackend.hpp"
#include "Physics/XPBDClothSystem.hpp"

#include <Windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>

namespace {

f32 RandRange(f32 minVal, f32 maxVal) noexcept {
    f32 r = static_cast<f32>(std::rand()) / static_cast<f32>(RAND_MAX);
    return minVal + r * (maxVal - minVal);
}

StrataEngine::Vec3 LerpVec3(const StrataEngine::Vec3& a, const StrataEngine::Vec3& b, f32 t) noexcept {
    return StrataEngine::Vec3(
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t
    );
}

class StrataEditorApp final : public StrataEngine::Editor::AppBase {
public:
    bool InitSimulation() {
        if (!world_.Initialize()) return false;
        if (!physics_.Initialize()) return false;

        StrataEngine::Audio::AudioConfig audioCfg{};
        audio_.Initialize(audioCfg);

        BuildDefaultScene();
        lastTime_ = std::chrono::steady_clock::now();
        return true;
    }

    void ShutdownSimulation() {
        if (auto* reg = world_.GetRegistry()) {
            for (auto [entity, cloth] : reg->view<StrataEngine::ClothComponent>().each()) {
                StrataEngine::Physics::XPBDClothSystem::DestroyClothBuffers(cloth);
            }
        }
        StrataEngine::EditorContext::SetRegistry(nullptr);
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

        if (StrataEngine::EditorContext::ConsumeResetSceneRequest()) {
            ResetScene();
            return;
        }

        if (StrataEngine::EditorContext::ConsumeStopRestoreRequest()) {
            physics_.Shutdown();
            physics_.Initialize();
            StrataEngine::EditorContext::RestorePlaySnapshot();
            physics_.SyncFromRegistry(world_.GetRegistry(), 1.0f / 60.0f);
            wasPlaying_ = false;
            return;
        }

        ProcessAudioComponents();

        const bool isPlaying = StrataEngine::EditorContext::IsPlaying();
        const bool isPaused  = StrataEngine::EditorContext::IsPaused();
        const bool stepOnce  = StrataEngine::EditorContext::ConsumeStepFrameRequest();

        if (isPlaying && !wasPlaying_) {
            physics_.Shutdown();
            physics_.Initialize();
            physics_.SyncFromRegistry(world_.GetRegistry(), 1.0f / 60.0f);
            TriggerPlayOnStartAudio();
        }
        wasPlaying_ = isPlaying;

        const bool simStep = (isPlaying && !isPaused) || stepOnce;
        constexpr f32 kFixedDt = 1.0f / 60.0f;
        constexpr int kMaxSubSteps = 4;

        if (!isPlaying) {
            fixedAccumulator_ = 0.0f;
        }

        if (simStep) {
            if (stepOnce) {
                StepFixedSimulation(kFixedDt);
            } else {
                fixedAccumulator_ = std::min(fixedAccumulator_ + dt, kFixedDt * static_cast<f32>(kMaxSubSteps));
                int steps = 0;
                while (fixedAccumulator_ >= kFixedDt && steps < kMaxSubSteps) {
                    StepFixedSimulation(kFixedDt);
                    fixedAccumulator_ -= kFixedDt;
                    ++steps;
                }
            }
        } else {
            // Allow edit-mode preview of explicitly playing animations, particles & cloth
            UpdateAnimations(dt, false);
            UpdateParticles(dt, false);
            StrataEngine::Physics::XPBDClothSystem::StepAll(world_.GetRegistry(), dt, false);
        }
    }

    void StepFixedSimulation(f32 fixedDt) noexcept {
        UpdateAnimations(fixedDt, true);

        world_.BeginFrame();
        world_.Update(fixedDt);

        physics_.SyncFromRegistry(world_.GetRegistry(), fixedDt);
        physics_.Step(fixedDt);
        physics_.SyncToRegistry(world_.GetRegistry());

        audio_.Update(fixedDt);
        world_.EndFrame();

        UpdateParticles(fixedDt, true);
        StrataEngine::Physics::XPBDClothSystem::StepAll(world_.GetRegistry(), fixedDt, true);
    }

private:
    void UpdateAnimations(f32 dt, bool isSimulating) noexcept {
        auto* reg = world_.GetRegistry();
        if (!reg) return;

        for (auto [entity, tr, anim] : reg->view<StrataEngine::TransformComponent, StrataEngine::AnimationComponent>().each()) {
            if (!anim.playing || anim.keyframes.empty()) continue;
            (void)isSimulating;

            anim.currentTime += dt;
            if (anim.currentTime > anim.duration) {
                if (anim.loop) {
                    anim.currentTime = std::fmod(anim.currentTime, std::max(anim.duration, 0.01f));
                } else {
                    anim.currentTime = anim.duration;
                    anim.playing = false;
                }
            }

            if (anim.keyframes.size() == 1 || anim.currentTime <= anim.keyframes.front().time) {
                tr.position = anim.keyframes.front().position;
                tr.rotation = anim.keyframes.front().rotation;
                tr.scale    = anim.keyframes.front().scale;
            } else if (anim.currentTime >= anim.keyframes.back().time) {
                tr.position = anim.keyframes.back().position;
                tr.rotation = anim.keyframes.back().rotation;
                tr.scale    = anim.keyframes.back().scale;
            } else {
                for (size_t i = 0; i + 1 < anim.keyframes.size(); ++i) {
                    const auto& k0 = anim.keyframes[i];
                    const auto& k1 = anim.keyframes[i + 1];
                    if (anim.currentTime >= k0.time && anim.currentTime <= k1.time) {
                        f32 span = k1.time - k0.time;
                        f32 t = (span > 1e-5f) ? ((anim.currentTime - k0.time) / span) : 0.0f;
                        tr.position = LerpVec3(k0.position, k1.position, t);
                        tr.rotation = LerpVec3(k0.rotation, k1.rotation, t);
                        tr.scale    = LerpVec3(k0.scale,    k1.scale,    t);
                        break;
                    }
                }
            }
            tr.shadowCacheDirty = true;
        }
    }

    void UpdateParticles(f32 dt, bool isSimulating) noexcept {
        auto* reg = world_.GetRegistry();
        if (!reg) return;

        for (auto [entity, tr, pe] : reg->view<StrataEngine::TransformComponent, StrataEngine::ParticleEmitterComponent>().each()) {
            if (!pe.enabled || (!isSimulating && !pe.previewInEdit)) continue;

            for (size_t i = 0; i < pe.particles.size(); ) {
                auto& p = pe.particles[i];
                p.age += dt;
                if (p.age >= p.lifetime) {
                    pe.particles[i] = pe.particles.back();
                    pe.particles.pop_back();
                } else {
                    p.velocity.y += pe.gravity * dt;
                    p.position   += p.velocity * dt;
                    ++i;
                }
            }

            StrataEngine::Mat4 world = StrataEngine::ComputeEntityWorldMatrix(*reg, entity);
            StrataEngine::Vec3 origin(world.m[12], world.m[13], world.m[14]);

            pe.spawnAccumulator += pe.emissionRate * dt;
            while (pe.spawnAccumulator >= 1.0f) {
                pe.spawnAccumulator -= 1.0f;
                if (pe.particles.size() < pe.maxParticles) {
                    StrataEngine::ParticleInstance p{};
                    p.position = pe.localSpace ? StrataEngine::Vec3::Zero() : origin;
                    p.velocity = StrataEngine::Vec3(
                        pe.initialVelocity.x + RandRange(-pe.spread, pe.spread),
                        pe.initialVelocity.y + RandRange(-pe.spread * 0.5f, pe.spread * 0.5f),
                        pe.initialVelocity.z + RandRange(-pe.spread, pe.spread)
                    );
                    p.age = 0.0f;
                    p.lifetime = std::max(0.1f, pe.particleLifetime * RandRange(0.75f, 1.25f));
                    pe.particles.push_back(p);
                }
            }
        }
    }

    void TriggerPlayOnStartAudio() {
        auto* reg = world_.GetRegistry();
        if (!reg) return;
        for (auto [entity, aud] : reg->view<StrataEngine::AudioSourceComponent>().each()) {
            if (aud.playOnStart) aud.playRequested = true;
        }
    }

    void ProcessAudioComponents() {
        auto* reg = world_.GetRegistry();
        if (!reg) return;
        for (auto [entity, aud] : reg->view<StrataEngine::AudioSourceComponent>().each()) {
            if (aud.playRequested) {
                aud.playRequested = false;
                aud.isPlaying = true;
                StrataEngine::ConsolePanel::LogInfo("[Audio] Play: " + aud.clipPath);
            }
            if (aud.stopRequested) {
                aud.stopRequested = false;
                aud.isPlaying = false;
                StrataEngine::ConsolePanel::LogInfo("[Audio] Stop: " + aud.clipPath);
            }
        }
    }

    void LoadModelsFromContent() {
        namespace fs = std::filesystem;
        const fs::path modelsDir = StrataEngine::Core::PathResolver::GetModelsDir();
        if (!fs::exists(modelsDir) || !fs::is_directory(modelsDir)) return;

        auto* reg = world_.GetRegistry();
        if (!reg) return;

        f32 xOffset = 2.5f;

        for (const auto& entry : fs::recursive_directory_iterator(modelsDir)) {
            if (!entry.is_regular_file()) continue;
            auto ext = entry.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (ext != ".glb" && ext != ".gltf") continue;

            std::string errorMsg;
            const auto* sceneAsset = StrataEngine::Assets::StaticMeshCache::Get().GetOrLoadScene(entry.path().string(), &errorMsg);
            if (sceneAsset) {
                const std::string groupName = entry.path().stem().string();
                auto groupEntity = world_.CreateEntity(groupName.empty() ? "ModelGroup" : groupName);
                reg->get<StrataEngine::TagComponent>(groupEntity).tag = "Group";
                auto& gtr = world_.GetComponent<StrataEngine::TransformComponent>(groupEntity);
                gtr.position = StrataEngine::Vec3(xOffset, 1.0f, 0.0f);
                auto& groupChildren = reg->emplace<StrataEngine::ChildrenComponent>(groupEntity);

                u32 count = 0;
                for (const auto& node : sceneAsset->nodes) {
                    if (node.meshIndex < 0 || static_cast<size_t>(node.meshIndex) >= sceneAsset->meshes.size()) continue;
                    const auto& meshAsset = sceneAsset->meshes[static_cast<size_t>(node.meshIndex)];
                    if (!meshAsset.vertexBuffer.Valid() || !meshAsset.indexBuffer.Valid()) continue;

                    auto entity = world_.CreateEntity(node.name.empty() ? ("Mesh_" + std::to_string(count)) : node.name);
                    auto& tr = world_.GetComponent<StrataEngine::TransformComponent>(entity);
                    tr.position = StrataEngine::Vec3(0.0f, 0.0f, 0.0f);

                    auto& mc = world_.AddComponent<StrataEngine::MeshComponent>(entity);
                    mc.mesh        = meshAsset.vertexBuffer;
                    mc.indexBuffer = meshAsset.indexBuffer;
                    mc.vertexCount = meshAsset.vertexCount;
                    mc.indexCount  = meshAsset.indexCount;
                    mc.sourcePath  = entry.path().string();
                    mc.meshIndex   = node.meshIndex;

                    reg->emplace<StrataEngine::ParentComponent>(entity, StrataEngine::ParentComponent{ groupEntity });
                    groupChildren.children.push_back(entity);
                    count++;
                }

                if (count == 0) {
                    reg->destroy(groupEntity);
                } else {
                    xOffset += 2.5f;
                }
            }
        }
    }

    void BuildDefaultScene() {
        StrataEngine::EditorContext::SetSelectedEntity(entt::null);

        auto floor = world_.CreateEntity("Floor");
        auto& floorTr = world_.GetComponent<StrataEngine::TransformComponent>(floor);
        floorTr.position = StrataEngine::Vec3(0.0f, -0.25f, 0.0f);
        floorTr.scale    = StrataEngine::Vec3(10.0f, 0.5f, 10.0f);
        auto& floorRb = world_.AddComponent<StrataEngine::RigidBodyComponent>(floor);
        floorRb.isStatic = true;
        auto& floorCol = world_.AddComponent<StrataEngine::ColliderComponent>(floor);
        floorCol.boxSize = StrataEngine::Vec3::One();

        auto cube1 = world_.CreateEntity("Falling Cube 1");
        auto& c1Tr = world_.GetComponent<StrataEngine::TransformComponent>(cube1);
        c1Tr.position = StrataEngine::Vec3(0.0f, 3.5f, 0.0f);
        c1Tr.rotation = StrataEngine::Vec3(0.2f, 0.4f, 0.1f);
        auto& c1Rb = world_.AddComponent<StrataEngine::RigidBodyComponent>(cube1);
        c1Rb.mass = 1.0f;
        c1Rb.restitution = 0.4f;
        auto& c1Col = world_.AddComponent<StrataEngine::ColliderComponent>(cube1);
        c1Col.boxSize = StrataEngine::Vec3(1.0f, 1.0f, 1.0f);

        auto cube2 = world_.CreateEntity("Falling Cube 2");
        auto& c2Tr = world_.GetComponent<StrataEngine::TransformComponent>(cube2);
        c2Tr.position = StrataEngine::Vec3(0.35f, 6.0f, 0.15f);
        c2Tr.rotation = StrataEngine::Vec3(0.0f, 0.25f, 0.3f);
        auto& c2Rb = world_.AddComponent<StrataEngine::RigidBodyComponent>(cube2);
        c2Rb.mass = 1.5f;
        c2Rb.restitution = 0.35f;
        auto& c2Col = world_.AddComponent<StrataEngine::ColliderComponent>(cube2);
        c2Col.boxSize = StrataEngine::Vec3(1.0f, 1.0f, 1.0f);

        LoadModelsFromContent();

        StrataEngine::EditorContext::SetRegistry(world_.GetRegistry());
        physics_.SyncFromRegistry(world_.GetRegistry(), 1.0f / 60.0f);
    }

    void ResetScene() {
        if (auto* reg = world_.GetRegistry()) {
            for (auto [entity, cloth] : reg->view<StrataEngine::ClothComponent>().each()) {
                StrataEngine::Physics::XPBDClothSystem::DestroyClothBuffers(cloth);
            }
        }
        physics_.Shutdown();
        world_.Shutdown();
        world_.Initialize();
        physics_.Initialize();
        BuildDefaultScene();
        wasPlaying_ = false;
        fixedAccumulator_ = 0.0f;
    }

    StrataEngine::Gameplay::GameplayWorld world_;
    StrataEngine::Physics::JoltPhysicsBackend physics_;
    StrataEngine::Audio::AudioEngine audio_;
    std::chrono::steady_clock::time_point lastTime_;
    f32  fixedAccumulator_ = 0.0f;
    bool wasPlaying_ = false;
};

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    StrataEditorApp app;
    StrataEngine::Editor::AppDesc desc{};
    if (!app.Initialize(desc)) return -1;
    if (!app.InitSimulation()) { app.Shutdown(); return -1; }
    i32 exitCode = app.Run();
    app.ShutdownSimulation();
    app.Shutdown();
    return exitCode;
}
