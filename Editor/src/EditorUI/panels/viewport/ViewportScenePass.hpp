#pragma once

#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/construct/ConstructPreviewRenderer.hpp"
#include "EditorUI/panels/material/MaterialPsoCache.hpp"
#include "EditorUI/panels/material/MaterialPreviewRenderer.hpp"
#include "EditorUI/panels/viewport/ViewportCameraController.hpp"
#include "Renderer/SceneRenderer.hpp"

namespace StrataEngine::ViewportDetail {

class ViewportSceneRenderer : public Renderer::SceneRenderer {
public:
    void RenderScene(
        entt::registry* registry,
        ViewportCameraController& camera,
        u32 viewMode,
        f32 displayAspect,
        Mat4& outLastViewProj) noexcept
    {
        if (!registry) return;

        auto& cineCam = Renderer::GetGlobalCineCameraSettings();
        camera.UpdateAutoFocus(registry, cineCam);

        f32 mbVelX = 0.0f, mbVelY = 0.0f;
        camera.ComputeMotionBlurVelocity(cineCam, mbVelX, mbVelY);

        Renderer::SceneCameraView camView{};
        camView.position        = camera.position;
        camView.forward         = camera.GetForward();
        camView.mbVelX          = mbVelX;
        camView.mbVelY          = mbVelY;
        camView.useCinematicFov = true;

        const bool isMainEditorScene = (registry == EditorContext::GetRegistry());
        const auto& psoCache = MaterialGraph::MaterialPsoCache::Get();

        Renderer::SceneRenderOptions opts{};
        opts.viewMode       = viewMode;
        opts.displayAspect  = displayAspect;
        opts.drawEditorGrid = true;
        opts.selectedEntity = isMainEditorScene ? EditorContext::GetSelectedEntity() : entt::null;
        opts.liveMaterialPso = (isMainEditorScene && psoCache.IsActive()) ? psoCache.GetLivePso() : RHI::Handle{};
        opts.outStats       = isMainEditorScene ? &EditorContext::GetRenderStats() : nullptr;

        Renderer::SceneRenderer::RenderScene(registry, camView, opts, outLastViewProj);

        // Render offscreen 3D Editor previews once per frame (only on the main viewport, never duplicated by ConstructViewportHost)
        if (isMainEditorScene) {
            if (auto* cmd = RHI::GpuDevice::Get().GetCommandList()) {
                MaterialGraph::MaterialPreviewRenderer::Get().RenderPreview(cmd);
                Construct::ConstructPreviewRenderer::Get().RenderPreview(cmd);
            }
        }
    }
};

} // namespace StrataEngine::ViewportDetail
