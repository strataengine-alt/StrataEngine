#include "Renderer/Renderer.hpp"
#include "Renderer/ClusteredLighting.hpp"
#include "Renderer/GlobalSkinningBuffer.hpp"
#include "Renderer/RenderGraph.hpp"
#include "Renderer/ShadowCache.hpp"
#include "Core/Anim/FbxAnimImporter.hpp"
#include "Core/Anim/ProceduralIK.hpp"

namespace StrataEngine::Renderer {

Renderer::Renderer() = default;
Renderer::~Renderer() { Shutdown(); }

bool Renderer::Initialize(const RendererConfig& config) {
    if (initialized_) return true;
    config_ = config;

    clusteredLighting_ = std::make_unique<ClusteredLighting>();
    if (!clusteredLighting_->Initialize(config.maxLights)) return false;

    shadowCache_ = std::make_unique<ShadowCache>();
    if (!shadowCache_->Initialize(config.shadowMapSize, config.maxShadows)) return false;

    renderGraph_ = std::make_unique<RenderGraph>();
    if (!renderGraph_->Initialize()) return false;

    lights_.reserve(config.maxLights);
    initialized_ = true;
    return true;
}

void Renderer::Shutdown() noexcept {
    if (!initialized_) return;

    renderGraph_.reset();
    shadowCache_.reset();
    if (clusteredLighting_) {
        clusteredLighting_->Shutdown();
        clusteredLighting_.reset();
    }
    lights_.clear();
    initialized_ = false;
}

void Renderer::BeginFrame() noexcept {
    if (!initialized_) return;
    stats_ = RenderStats{};
    renderGraph_->BeginFrame();
    lights_.clear();
}

void Renderer::EndFrame() noexcept {
    if (!initialized_) return;

    clusteredLighting_->UpdateLights(lights_);

    if (!lights_.empty()) {
        shadowCache_->RenderShadowMaps(lights_);
        stats_.shadowsRendered = shadowCache_->GetActiveShadowCount();
    }

    renderGraph_->Execute();
    stats_.lightsRendered = static_cast<u32>(lights_.size());
}

void Renderer::RenderScene(entt::registry* registry) {
    if (!registry || !initialized_) return;

    auto meshView = registry->view<TransformComponent, MeshComponent>();
    for (auto [entity, transform, mesh] : meshView.each()) {
        if (!mesh.visible) continue;
        renderGraph_->AddDrawCall(transform, mesh);
        stats_.drawCalls++;
        if (mesh.mesh.Valid()) {
            stats_.triangles += mesh.indexCount / 3;
            stats_.vertices += mesh.vertexCount;
        }
    }

    auto lightView = registry->view<TransformComponent, LightComponent>();
    for (auto [entity, transform, light] : lightView.each()) {
        if (lights_.size() >= config_.maxLights) break;

        LightData data{};
        data.position = transform.position;
        data.color = light.color;
        data.intensity = light.intensity;
        data.radius = light.radius;
        data.direction = transform.GetForward();
        data.type = static_cast<u32>(light.type);
        data.spotAngle = light.spotAngle;
        data.spotInnerAngle = light.spotInnerAngle;
        lights_.push_back(data);
    }
}

void Renderer::AddLight(const LightData& light) {
    if (lights_.size() < config_.maxLights) {
        lights_.push_back(light);
    }
}

void Renderer::ClearLights() noexcept {
    lights_.clear();
}

} // namespace StrataEngine::Renderer
