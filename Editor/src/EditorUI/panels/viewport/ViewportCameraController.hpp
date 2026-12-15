#pragma once

#include "Core/ECS.hpp"
#include "Core/Input.hpp"
#include "Core/Types.hpp"
#include "Editor/EditorContext.hpp"
#include "Renderer/CinematicCameraSettings.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>

namespace StrataEngine::ViewportDetail {

enum class CameraShortcutAction : u32 {
    None = 0,
    ModeTranslate,
    ModeRotate,
    ModeScale,
    FocusSelected
};

struct CameraFrameData {
    Vec3 forward    = Vec3(0.0f, 0.0f, -1.0f);
    Vec3 right      = Vec3(1.0f, 0.0f, 0.0f);
    Vec3 up         = Vec3(0.0f, 1.0f, 0.0f);
    f32  zNear      = 0.1f;
    f32  zFar       = 500.0f;
    f32  fovDeg     = 60.0f;
    f32  aspect     = 16.0f / 9.0f;
    f32  tanHalfFov = 0.57735f;
    Mat4 view       = Mat4::Identity();
    Mat4 proj       = Mat4::Identity();
    Mat4 viewProj   = Mat4::Identity();
};

class ViewportCameraController {
public:
    Vec3 position = Vec3(0.0f, 3.0f, 7.0f);
    f32  yaw      = 0.0f;
    f32  pitch    = -0.35f;
    f32  speed    = 6.0f;

    Vec3 GetForward() const noexcept {
        return Vec3(
            -std::sin(yaw) * std::cos(pitch),
             std::sin(pitch),
            -std::cos(yaw) * std::cos(pitch)
        ).Normalized();
    }

    Vec3 GetRight() const noexcept {
        return GetForward().Cross(Vec3::Up()).Normalized();
    }

    Vec3 GetUp() const noexcept {
        Vec3 f = GetForward();
        Vec3 r = f.Cross(Vec3::Up()).Normalized();
        return r.Cross(f).Normalized();
    }

    void FocusOnSelected(entt::registry* reg) noexcept {
        entt::entity sel = EditorContext::GetSelectedEntity();
        if (!reg || sel == entt::null || !reg->valid(sel) || !reg->all_of<TransformComponent>(sel)) return;

        Mat4 world = ComputeEntityWorldMatrix(*reg, sel);
        Vec3 target(world.m[12], world.m[13], world.m[14]);
        position = target - GetForward() * 5.0f;
    }

    CameraShortcutAction UpdateNavigation(f32 deltaTime, bool isHovered, bool isGizmoActive) noexcept {
        const bool rightHeld = isHovered && Input::IsMouseButtonHeld(Input::KeyCode::MouseRight);
        if (!isHovered) {
            wasRightMouseHeld_ = false;
            return CameraShortcutAction::None;
        }

        ImGuiIO& io = ImGui::GetIO();
        if (io.WantTextInput) {
            wasRightMouseHeld_ = false;
            return CameraShortcutAction::None;
        }

        if (io.MouseWheel != 0.0f) {
            speed = Clamp(speed + io.MouseWheel * 1.0f, 1.0f, 30.0f);
        }

        if (!rightHeld) {
            wasRightMouseHeld_ = false;
            const bool isMovingKeys = Input::IsKeyHeld(Input::KeyCode::W) || Input::IsKeyHeld(Input::KeyCode::A) ||
                                      Input::IsKeyHeld(Input::KeyCode::S) || Input::IsKeyHeld(Input::KeyCode::D);
            if (!isMovingKeys && !isGizmoActive) {
                if (ImGui::IsKeyPressed(ImGuiKey_W, false)) return CameraShortcutAction::ModeTranslate;
                if (ImGui::IsKeyPressed(ImGuiKey_E, false)) return CameraShortcutAction::ModeRotate;
                if (ImGui::IsKeyPressed(ImGuiKey_R, false)) return CameraShortcutAction::ModeScale;
                if (ImGui::IsKeyPressed(ImGuiKey_F, false)) return CameraShortcutAction::FocusSelected;
            }
            return CameraShortcutAction::None;
        }

        if (!wasRightMouseHeld_) {
            wasRightMouseHeld_ = true;
            return CameraShortcutAction::None;
        }

        Vec2 delta = Input::GetMouseDelta();
        delta.x = Clamp(delta.x, -60.0f, 60.0f);
        delta.y = Clamp(delta.y, -60.0f, 60.0f);

        constexpr f32 sensitivity = 0.004f;
        yaw   -= delta.x * sensitivity;
        pitch  = Clamp(pitch - delta.y * sensitivity, -1.5f, 1.5f);

        Vec3 forward = GetForward();
        Vec3 right   = forward.Cross(Vec3::Up()).Normalized();

        f32 moveStep = speed * deltaTime;
        if (Input::IsKeyHeld(Input::KeyCode::W)) position += forward * moveStep;
        if (Input::IsKeyHeld(Input::KeyCode::S)) position -= forward * moveStep;
        if (Input::IsKeyHeld(Input::KeyCode::D)) position += right * moveStep;
        if (Input::IsKeyHeld(Input::KeyCode::A)) position -= right * moveStep;
        if (Input::IsKeyHeld(Input::KeyCode::E)) position += Vec3::Up() * moveStep;
        if (Input::IsKeyHeld(Input::KeyCode::Q)) position -= Vec3::Up() * moveStep;

        return CameraShortcutAction::None;
    }

    void UpdateAutoFocus(entt::registry* registry, Renderer::CinematicCameraSettings& cineCam) const noexcept {
        if (!registry || !cineCam.enabled || !cineCam.autoFocusSelected) return;
        entt::entity sel = EditorContext::GetSelectedEntity();
        if (sel != entt::null && registry->valid(sel) && registry->all_of<TransformComponent>(sel)) {
            Mat4 sw = ComputeEntityWorldMatrix(*registry, sel);
            Vec3 targetPos(sw.m[12], sw.m[13], sw.m[14]);
            f32 dist = (targetPos - position).Length();
            if (dist > 0.25f) cineCam.focusDistance = dist;
        }
    }

    void ComputeMotionBlurVelocity(const Renderer::CinematicCameraSettings& cineCam, f32& outVelX, f32& outVelY) noexcept {
        f32 dYaw   = yaw - prevYaw_;
        f32 dPitch = pitch - prevPitch_;
        prevYaw_   = yaw;
        prevPitch_ = pitch;

        outVelX = 0.0f;
        outVelY = 0.0f;
        if (cineCam.enabled && cineCam.enableMotionBlur) {
            f32 scale = cineCam.motionBlurIntensity * (cineCam.shutterAngleDeg / 180.0f) * 0.85f;
            outVelX = Clamp(-dYaw * scale, -cineCam.maxVelocityClamp, cineCam.maxVelocityClamp);
            outVelY = Clamp(dPitch * scale, -cineCam.maxVelocityClamp, cineCam.maxVelocityClamp);
        }
    }

    CameraFrameData BuildFrameData(
        u32 width,
        u32 height,
        const Renderer::CinematicCameraSettings& cineCam,
        f32 overrideAspect = 0.0f,
        bool reversedZ = true) const noexcept
    {
        CameraFrameData fd{};
        fd.forward    = GetForward();
        fd.right      = fd.forward.Cross(Vec3::Up()).Normalized();
        fd.up         = fd.right.Cross(fd.forward).Normalized();
        fd.zNear      = cineCam.enabled ? std::max(cineCam.nearClip, 0.05f) : 0.1f;
        fd.zFar       = cineCam.enabled ? std::max(cineCam.farClip, fd.zNear + 10.0f) : 500.0f;
        fd.fovDeg     = cineCam.GetVerticalFovDeg();
        if (overrideAspect > 0.01f) {
            fd.aspect = overrideAspect;
        } else {
            fd.aspect = (height > 0) ? (static_cast<f32>(width) / static_cast<f32>(height)) : (16.0f / 9.0f);
        }
        fd.tanHalfFov = std::tan(DegToRad(fd.fovDeg) * 0.5f);
        fd.view       = Mat4::LookAt(position, position + fd.forward, Vec3::Up());
        fd.proj       = reversedZ
            ? Mat4::PerspectiveReversedZ(DegToRad(fd.fovDeg), fd.aspect, fd.zNear, fd.zFar)
            : Mat4::Perspective(DegToRad(fd.fovDeg), fd.aspect, fd.zNear, fd.zFar);
        fd.viewProj   = fd.proj * fd.view;
        return fd;
    }

private:
    bool wasRightMouseHeld_ = false;
    f32  prevYaw_           = 0.0f;
    f32  prevPitch_         = -0.35f;
};

} // namespace StrataEngine::ViewportDetail
