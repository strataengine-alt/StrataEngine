#include "EditorUI/panels/ProfilerPanel.hpp"
#include "Core/ECS.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "RHI/Device.hpp"
#include "RHI/ShaderCompiler.hpp"
#include "RHI/VulkanBackend.hpp"

#include <imgui.h>
#include <string>

namespace StrataEngine {

namespace {

void RunSceneValidation(entt::registry* reg) {
    if (!reg) return;
    int warnings = 0;

    for (auto entity : reg->view<TransformComponent>()) {
        std::string name = "Entity";
        if (auto* tag = reg->try_get<TagComponent>(entity)) {
            if (tag->name.empty()) {
                ConsolePanel::LogWarning("[Validator] Entidad sin nombre detectada.");
                warnings++;
            } else {
                name = tag->name;
            }
        }

        const auto& tr = reg->get<TransformComponent>(entity);
        if (tr.scale.x <= 0.0001f || tr.scale.y <= 0.0001f || tr.scale.z <= 0.0001f) {
            ConsolePanel::LogWarning("[Validator] '" + name + "' tiene escala en 0 o negativa.");
            warnings++;
        }

        if (reg->all_of<RigidBodyComponent>(entity) && !reg->all_of<ColliderComponent>(entity)) {
            ConsolePanel::LogWarning("[Validator] '" + name + "' tiene RigidBody pero falta Collider.");
            warnings++;
        }

        if (auto* aud = reg->try_get<AudioSourceComponent>(entity)) {
            if (aud->clipPath.empty()) {
                ConsolePanel::LogWarning("[Validator] '" + name + "' tiene AudioSource con clipPath vacio.");
                warnings++;
            }
        }
    }

    if (warnings == 0) {
        ConsolePanel::LogInfo("[Validator] Escena valida: 0 advertencias encontradas.");
    } else {
        ConsolePanel::LogWarning("[Validator] Validacion completada con " + std::to_string(warnings) + " advertencia(s).");
    }
}

} // namespace

void ProfilerPanel::Render() noexcept {
    if (ImGui::Begin("Profiler & Stats")) {
        ImGuiIO& io = ImGui::GetIO();
        f32 fps = io.Framerate;
        f32 ms  = (fps > 0.001f) ? (1000.0f / fps) : 0.0f;

        frameTimeHistory_[historyOffset_] = ms;
        historyOffset_ = (historyOffset_ + 1) % kHistorySize;

        ImGui::Text("FPS: %.1f   |   Frame Time: %.2f ms", fps, ms);
        ImGui::PlotLines("Frame (ms)", frameTimeHistory_, kHistorySize, historyOffset_, nullptr, 0.0f, 33.3f, ImVec2(0.0f, 60.0f));

        ImGui::Separator();

        auto& stats = EditorContext::GetRenderStats();
        ImGui::Checkbox("Frustum Culling", &stats.frustumCullingEnabled);
        ImGui::Text("Entidades Totales:   %u", stats.totalEntities);
        ImGui::Text("Entidades Visibles:  %u", stats.visibleEntities);
        ImGui::Text("Entidades Culled:    %u", stats.culledEntities);
        ImGui::Text("Draw Calls:          %u", stats.drawCalls);
        ImGui::Text("Triangulos:          %u", stats.triangles);

        ImGui::Separator();
        ImGui::TextUnformatted("RHI & GPU Telemetry");
        auto& gpu = RHI::GpuDevice::Get();
        auto& sc  = RHI::ShaderCompiler::Get();
        ImGui::Text("Backend Activo:  DirectX 12  |  Vulkan 1.3 SDK: %s",
                    RHI::VulkanRHIDevice::IsCompiledWithVulkanSDK() ? "Habilitado" : "Pendiente SDK");
        ImGui::Text("Shader Compiler: %s", sc.GetBackendName());
        ImGui::Text("Shader Cache:    %u hits / %u misses (.dxil/.spv)", sc.GetCacheHits(), sc.GetCacheMisses());

        const f32 rtvFrac = static_cast<f32>(gpu.GetRtvUsage()) / static_cast<f32>(RHI::GpuDevice::MAX_RTV_DESCRIPTORS);
        const f32 dsvFrac = static_cast<f32>(gpu.GetDsvUsage()) / static_cast<f32>(RHI::GpuDevice::MAX_DSV_DESCRIPTORS);
        const f32 cbvFrac = static_cast<f32>(gpu.GetCbvSrvUavUsage()) / static_cast<f32>(RHI::GpuDevice::MAX_CBV_SRV_UAV);

        char rtvLbl[48], dsvLbl[48], cbvLbl[48];
        std::snprintf(rtvLbl, sizeof(rtvLbl), "RTV Heap: %u / %u", gpu.GetRtvUsage(), RHI::GpuDevice::MAX_RTV_DESCRIPTORS);
        std::snprintf(dsvLbl, sizeof(dsvLbl), "DSV Heap: %u / %u", gpu.GetDsvUsage(), RHI::GpuDevice::MAX_DSV_DESCRIPTORS);
        std::snprintf(cbvLbl, sizeof(cbvLbl), "CBV/SRV/UAV: %u / %u", gpu.GetCbvSrvUavUsage(), RHI::GpuDevice::MAX_CBV_SRV_UAV);
        ImGui::ProgressBar(rtvFrac, ImVec2(-1.0f, 0.0f), rtvLbl);
        ImGui::ProgressBar(dsvFrac, ImVec2(-1.0f, 0.0f), dsvLbl);
        ImGui::ProgressBar(cbvFrac, ImVec2(-1.0f, 0.0f), cbvLbl);

        ImGui::Separator();
        if (ImGui::Button("Validate Scene")) {
            RunSceneValidation(EditorContext::GetRegistry());
        }
    }
    ImGui::End();
}

} // namespace StrataEngine
