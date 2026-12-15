#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "EditorUI/panels/viewport/ViewportCameraController.hpp"
#include "EditorUI/panels/viewport/ViewportGizmo.hpp"
#include "EditorUI/panels/viewport/ViewportPicking.hpp"
#include "EditorUI/panels/viewport/ViewportScenePass.hpp"

namespace StrataEngine {

class ViewportPanel {
public:
    using GizmoMode = ViewportDetail::GizmoMode;
    enum class ViewMode : u32 { Lit = 0, Normals = 1, Wireframe = 2 };
    enum class ResolutionPreset : u32 {
        Auto       = 0,
        HD720      = 1,
        FHD1080    = 2,
        QHD1440    = 3,
        UHD4K      = 4,
        Square1024 = 5,
        Custom     = 6
    };

    ViewportPanel() = default;
    ~ViewportPanel();

    bool Initialize(u32 width = 1280, u32 height = 720);
    void Shutdown() noexcept;

    void UpdateCamera(f32 deltaTime) noexcept;
    void UpdateCameraEmbedded(f32 deltaTime) noexcept;
    void RenderSceneToTexture(entt::registry* registry) noexcept;
    void Render() noexcept;
    void RenderEmbedded(entt::registry* customRegistry, entt::entity& selectedEntity, const char* idPrefix = "ConstructVP") noexcept;

    void InvalidateStaticShadowCache() noexcept { sceneRenderer_.InvalidateStaticShadowCache(); }
    bool IsInitialized() const noexcept { return sceneRenderer_.IsInitialized(); }

    ViewportDetail::ViewportSceneRenderer&          GetSceneRenderer() noexcept { return sceneRenderer_; }
    const ViewportDetail::ViewportSceneRenderer&    GetSceneRenderer() const noexcept { return sceneRenderer_; }
    ViewportDetail::ViewportCameraController&       GetCamera() noexcept { return camera_; }
    const ViewportDetail::ViewportCameraController& GetCamera() const noexcept { return camera_; }
    ViewportDetail::ViewportGizmoController&        GetGizmo() noexcept { return gizmo_; }
    const ViewportDetail::ViewportGizmoController&  GetGizmo() const noexcept { return gizmo_; }

    ViewMode         GetViewMode() const noexcept { return viewMode_; }
    void             SetViewMode(ViewMode mode) noexcept { viewMode_ = mode; }
    ResolutionPreset GetResolutionPreset() const noexcept { return resPreset_; }
    void             SetResolutionPreset(ResolutionPreset preset) noexcept { resPreset_ = preset; }
    u32              GetCustomResWidth() const noexcept { return customResWidth_; }
    u32              GetCustomResHeight() const noexcept { return customResHeight_; }
    void             SetCustomResolution(u32 w, u32 h) noexcept { customResWidth_ = w; customResHeight_ = h; }
    f32              GetScreenPercentage() const noexcept { return screenPercentage_; }
    void             SetScreenPercentage(f32 pct) noexcept { screenPercentage_ = pct; }

private:
    void PerformPicking(f32 mouseX, f32 mouseY) noexcept;
    void FocusOnSelected() noexcept;
    void RenderAndManipulateGizmo() noexcept;
    void RenderResolutionControl(const char* popupId) noexcept;
    void ComputeTargetResolution(f32 availW, f32 availH, u32& outW, u32& outH) const noexcept;

    ViewportDetail::ViewportSceneRenderer    sceneRenderer_;
    ViewportDetail::ViewportSceneRenderer    pipRenderer_;
    ViewportDetail::ViewportCameraController camera_;
    ViewportDetail::ViewportGizmoController  gizmo_;

    bool             pipHasFrame_         = false;
    std::string      pipCameraName_;
    bool             gameView_            = false; // 'G' key toggles all editor icons, arrows, grid & debug overlays
    ViewportDetail::SelectionFilter selectionFilter_{};

    Mat4             lastViewProj_        = Mat4::Identity();
    ViewMode         viewMode_            = ViewMode::Lit;
    ResolutionPreset resPreset_           = ResolutionPreset::Auto;
    u32              customResWidth_      = 1920;
    u32              customResHeight_     = 1080;
    f32              screenPercentage_    = 100.0f;
    bool             isHovered_           = false;
    bool             pendingFocusRequest_ = false;

    u32 pendingResizeWidth_  = 0;
    u32 pendingResizeHeight_ = 0;

    f32 imageMinX_   = 0.0f;
    f32 imageMinY_   = 0.0f;
    f32 imageWidth_  = 1.0f;
    f32 imageHeight_ = 1.0f;
};

} // namespace StrataEngine
