#pragma once

#include "Animation/StrataAutoRigger.hpp"
#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/viewport/ViewportTypes.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace StrataEngine::ViewportDetail {

enum class GizmoMode : u32 { Translate = 0, Rotate = 1, Scale = 2 };

class ViewportGizmoController {
public:
    GizmoMode mode       = GizmoMode::Translate;
    bool      localSpace = true; // Default to Local so Move & Scale follow the object's rotation

    bool IsActive() const noexcept { return activeAxis_ >= 0; }
    bool IsHoveredOrActive() const noexcept { return activeAxis_ >= 0 || hoveredAxis_ >= 0; }

    void RenderAndManipulate(
        entt::registry* reg,
        const Vec3& cameraPos,
        const Mat4& viewProj,
        f32 imageMinX,
        f32 imageMinY,
        f32 imageWidth,
        f32 imageHeight,
        bool isHovered) noexcept
    {
        hoveredAxis_ = -1;
        entt::entity sel = EditorContext::GetSelectedEntity();
        if (!reg || sel == entt::null || !reg->valid(sel) || !reg->all_of<TransformComponent>(sel)) {
            activeAxis_ = -1;
            return;
        }

        auto& tr = reg->get<TransformComponent>(sel);
        const bool isLocked = reg->all_of<TagComponent>(sel) && reg->get<TagComponent>(sel).locked;

        Mat4 entityWorld = ComputeEntityWorldMatrix(*reg, sel);
        Vec3 origin(entityWorld.m[12], entityWorld.m[13], entityWorld.m[14]);

        ImVec2 originScreen;
        if (!WorldToScreen(origin, viewProj, imageMinX, imageMinY, imageWidth, imageHeight, originScreen)) {
            activeAxis_ = -1;
            return;
        }

        const f32 camDist = std::max((origin - cameraPos).Length(), 1.2f);
        const f32 gizmoLen = camDist * 0.18f;

        Vec3 axes[3] = {
            Vec3(1.0f, 0.0f, 0.0f),
            Vec3(0.0f, 1.0f, 0.0f),
            Vec3(0.0f, 0.0f, 1.0f)
        };
        // Scale always operates in local object space; Translate/Rotate follow object orientation when localSpace is enabled.
        // Orthonormalize via Gram-Schmidt so non-uniform scale or shear never warps the rotation rings.
        if (localSpace || mode == GizmoMode::Scale) {
            Vec3 rx(entityWorld.m[0], entityWorld.m[1], entityWorld.m[2]);
            Vec3 ry(entityWorld.m[4], entityWorld.m[5], entityWorld.m[6]);
            Vec3 rz(entityWorld.m[8], entityWorld.m[9], entityWorld.m[10]);

            axes[0] = (rx.Length() > 1e-5f) ? rx.Normalized() : Vec3(1.0f, 0.0f, 0.0f);
            Vec3 ryOrtho = ry - axes[0] * ry.Dot(axes[0]);
            if (ryOrtho.Length() > 1e-5f) {
                axes[1] = ryOrtho.Normalized();
            } else {
                Vec3 fallback = (std::abs(axes[0].y) < 0.9f) ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(1.0f, 0.0f, 0.0f);
                axes[1] = (fallback - axes[0] * fallback.Dot(axes[0])).Normalized();
            }
            axes[2] = axes[0].Cross(axes[1]);
            if (axes[2].Length() > 1e-5f) {
                axes[2] = axes[2].Normalized();
            } else {
                axes[2] = (rz.Length() > 1e-5f) ? rz.Normalized() : Vec3(0.0f, 0.0f, 1.0f);
            }
        }

        const ImU32 baseColors[3] = {
            IM_COL32(235, 65, 65, 255),
            IM_COL32(65, 225, 85, 255),
            IM_COL32(75, 130, 250, 255)
        };
        const ImU32 hoverColor = IM_COL32(255, 235, 65, 255);
        const char* axisLabels[3] = { "X", "Y", "Z" };

        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRect(ImVec2(imageMinX, imageMinY), ImVec2(imageMinX + imageWidth, imageMinY + imageHeight), true);

        ImVec2 mousePos = ImGui::GetMousePos();
        f32 bestDist = 14.0f;

        ImVec2 tipScreens[3]{};
        bool tipValid[3]{};

        if (mode == GizmoMode::Translate || mode == GizmoMode::Scale) {
            for (int a = 0; a < 3; ++a) {
                tipValid[a] = WorldToScreen(origin + axes[a] * gizmoLen, viewProj, imageMinX, imageMinY, imageWidth, imageHeight, tipScreens[a]);
                if (tipValid[a] && isHovered) {
                    f32 d = DistancePointToSegment2D(mousePos, originScreen, tipScreens[a]);
                    if (d < bestDist) {
                        bestDist = d;
                        hoveredAxis_ = a;
                    }
                }
            }

            if (mode == GizmoMode::Scale && isHovered) {
                f32 dx = mousePos.x - originScreen.x;
                f32 dy = mousePos.y - originScreen.y;
                if (std::sqrt(dx * dx + dy * dy) <= 12.0f) {
                    hoveredAxis_ = 3;
                }
            }

            for (int a = 0; a < 3; ++a) {
                if (!tipValid[a]) continue;
                bool highlighted = (activeAxis_ == a) || (activeAxis_ == 3) ||
                                   (activeAxis_ < 0 && (hoveredAxis_ == a || hoveredAxis_ == 3));
                ImU32 col = highlighted ? hoverColor : baseColors[a];
                f32 thickness = highlighted ? 4.0f : 2.8f;

                dl->AddLine(originScreen, tipScreens[a], col, thickness);

                f32 dx = tipScreens[a].x - originScreen.x;
                f32 dy = tipScreens[a].y - originScreen.y;
                f32 len = std::sqrt(dx * dx + dy * dy);
                if (len > 4.0f) {
                    f32 ux = dx / len, uy = dy / len;
                    f32 px = -uy, py = ux;

                    if (mode == GizmoMode::Translate) {
                        ImVec2 p0(tipScreens[a].x + ux * 10.0f, tipScreens[a].y + uy * 10.0f);
                        ImVec2 p1(tipScreens[a].x - ux * 4.0f + px * 6.0f, tipScreens[a].y - uy * 4.0f + py * 6.0f);
                        ImVec2 p2(tipScreens[a].x - ux * 4.0f - px * 6.0f, tipScreens[a].y - uy * 4.0f - py * 6.0f);
                        dl->AddTriangleFilled(p0, p1, p2, col);
                    } else {
                        f32 s = highlighted ? 6.5f : 5.0f;
                        dl->AddRectFilled(ImVec2(tipScreens[a].x - s, tipScreens[a].y - s),
                                          ImVec2(tipScreens[a].x + s, tipScreens[a].y + s), col);
                    }
                    dl->AddText(ImVec2(tipScreens[a].x + ux * 14.0f - 4.0f, tipScreens[a].y + uy * 14.0f - 7.0f), col, axisLabels[a]);
                }
            }

            if (mode == GizmoMode::Scale) {
                bool centerHot = (activeAxis_ == 3) || (activeAxis_ < 0 && hoveredAxis_ == 3);
                f32 cs = centerHot ? 9.0f : 7.5f;
                ImU32 fillCol   = centerHot ? IM_COL32(255, 235, 65, 220) : IM_COL32(235, 235, 235, 190);
                ImU32 borderCol = centerHot ? IM_COL32(255, 255, 255, 255) : IM_COL32(40, 40, 40, 255);
                dl->AddRectFilled(ImVec2(originScreen.x - cs, originScreen.y - cs),
                                  ImVec2(originScreen.x + cs, originScreen.y + cs), fillCol);
                dl->AddRect(ImVec2(originScreen.x - cs, originScreen.y - cs),
                            ImVec2(originScreen.x + cs, originScreen.y + cs), borderCol, 0.0f, 0, 1.5f);
            } else {
                dl->AddCircleFilled(originScreen, 4.5f, IM_COL32(255, 255, 255, 255));
            }
        } else {
            constexpr int kSegs = 64;
            constexpr f32 kTwoPi = 6.28318530718f;
            const f32 ringRadius = gizmoLen * 0.92f;
            const Vec3 viewDir = (cameraPos - origin).Normalized();

            // Outer screen-facing silhouette circle to visually ground the 3D rotation sphere
            {
                Vec3 upRef = (std::abs(viewDir.y) < 0.98f) ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(1.0f, 0.0f, 0.0f);
                Vec3 camRight = upRef.Cross(viewDir).Normalized();
                Vec3 camUp    = viewDir.Cross(camRight).Normalized();
                ImVec2 prevPt{};
                bool prevOk = false;
                const f32 silRadius = ringRadius * 1.03f;
                for (int s = 0; s <= kSegs; ++s) {
                    f32 ang = (static_cast<f32>(s) / static_cast<f32>(kSegs)) * kTwoPi;
                    Vec3 pt = origin + (camRight * std::cos(ang) + camUp * std::sin(ang)) * silRadius;
                    ImVec2 sp{};
                    bool ok = WorldToScreen(pt, viewProj, imageMinX, imageMinY, imageWidth, imageHeight, sp);
                    if (s > 0 && prevOk && ok) {
                        dl->AddLine(prevPt, sp, IM_COL32(220, 225, 235, 75), 1.4f);
                    }
                    prevPt = sp;
                    prevOk = ok;
                }
            }

            ImVec2 ringPts[3][kSegs + 1]{};
            bool   ringValid[3][kSegs + 1]{};
            bool   ringFront[3][kSegs + 1]{};

            for (int a = 0; a < 3; ++a) {
                Vec3 u = axes[(a + 1) % 3];
                Vec3 v = axes[(a + 2) % 3];
                for (int s = 0; s <= kSegs; ++s) {
                    f32 ang = (static_cast<f32>(s) / static_cast<f32>(kSegs)) * kTwoPi;
                    Vec3 offset = (u * std::cos(ang) + v * std::sin(ang)) * ringRadius;
                    Vec3 pt = origin + offset;
                    ringValid[a][s] = WorldToScreen(pt, viewProj, imageMinX, imageMinY, imageWidth, imageHeight, ringPts[a][s]);
                    ringFront[a][s] = (offset.Dot(viewDir) >= -ringRadius * 0.05f);

                    // Hit-test only front-hemisphere segments so back arcs never steal clicks
                    if (s > 0 && ringValid[a][s - 1] && ringValid[a][s] &&
                        (ringFront[a][s - 1] || ringFront[a][s]) && isHovered) {
                        f32 d = DistancePointToSegment2D(mousePos, ringPts[a][s - 1], ringPts[a][s]);
                        if (d < bestDist) {
                            bestDist = d;
                            hoveredAxis_ = a;
                        }
                    }
                }
            }

            const ImU32 backColors[3] = {
                IM_COL32(235, 65, 65, 45),
                IM_COL32(65, 225, 85, 45),
                IM_COL32(75, 130, 250, 45)
            };

            // Pass 1: back-hemisphere arcs (dimmed & thin)
            for (int a = 0; a < 3; ++a) {
                bool highlighted = (activeAxis_ == a) || (activeAxis_ < 0 && hoveredAxis_ == a);
                ImU32 col = highlighted ? IM_COL32(255, 235, 65, 75) : backColors[a];
                for (int s = 1; s <= kSegs; ++s) {
                    if (ringValid[a][s - 1] && ringValid[a][s] && !(ringFront[a][s - 1] && ringFront[a][s])) {
                        dl->AddLine(ringPts[a][s - 1], ringPts[a][s], col, 1.2f);
                    }
                }
            }

            // Pass 2: front-hemisphere arcs (non-highlighted first, then highlighted on top)
            for (int pass = 0; pass < 2; ++pass) {
                for (int a = 0; a < 3; ++a) {
                    bool highlighted = (activeAxis_ == a) || (activeAxis_ < 0 && hoveredAxis_ == a);
                    if ((pass == 0 && highlighted) || (pass == 1 && !highlighted)) continue;
                    ImU32 col = highlighted ? hoverColor : baseColors[a];
                    f32 thickness = highlighted ? 4.2f : 2.8f;
                    for (int s = 1; s <= kSegs; ++s) {
                        if (ringValid[a][s - 1] && ringValid[a][s] && (ringFront[a][s - 1] || ringFront[a][s])) {
                            dl->AddLine(ringPts[a][s - 1], ringPts[a][s], col, thickness);
                        }
                    }
                }
            }

            // Active rotation feedback: translucent angle sector + degree badge
            if (activeAxis_ >= 0 && activeAxis_ < 3 && std::abs(dragDisplayAngleDeg_) > 0.01f) {
                Vec3 u = axes[(activeAxis_ + 1) % 3];
                Vec3 v = axes[(activeAxis_ + 2) % 3];
                const f32 deltaRad = DegToRad(dragDisplayAngleDeg_);
                constexpr int kArcSteps = 24;
                ImVec2 prevArc{};
                bool prevArcOk = false;
                for (int i = 0; i <= kArcSteps; ++i) {
                    f32 t = static_cast<f32>(i) / static_cast<f32>(kArcSteps);
                    f32 ang = dragStartRingAngle_ + deltaRad * t;
                    Vec3 pt = origin + (u * std::cos(ang) + v * std::sin(ang)) * (ringRadius * 0.96f);
                    ImVec2 sp{};
                    bool ok = WorldToScreen(pt, viewProj, imageMinX, imageMinY, imageWidth, imageHeight, sp);
                    if (i > 0 && prevArcOk && ok) {
                        dl->AddTriangleFilled(originScreen, prevArc, sp, IM_COL32(255, 235, 65, 58));
                    }
                    prevArc = sp;
                    prevArcOk = ok;
                }

                char degBuf[32];
                std::snprintf(degBuf, sizeof(degBuf), "%+.1f deg", dragDisplayAngleDeg_);
                ImVec2 txtPos(originScreen.x + 14.0f, originScreen.y - 24.0f);
                ImVec2 txtSize = ImGui::CalcTextSize(degBuf);
                dl->AddRectFilled(
                    ImVec2(txtPos.x - 5.0f, txtPos.y - 3.0f),
                    ImVec2(txtPos.x + txtSize.x + 5.0f, txtPos.y + txtSize.y + 3.0f),
                    IM_COL32(18, 22, 28, 210), 4.0f);
                dl->AddText(txtPos, hoverColor, degBuf);
            }
        }

        dl->PopClipRect();

        if (!isLocked && isHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hoveredAxis_ >= 0) {
            if (ImGui::GetIO().KeyAlt && mode == GizmoMode::Translate) {
                EditorContext::DuplicateSelectedEntities();
                sel = EditorContext::GetSelectedEntity();
                if (!reg->valid(sel) || !reg->all_of<TransformComponent>(sel)) {
                    activeAxis_ = -1;
                    return;
                }
            } else {
                const auto* selTag = reg->try_get<TagComponent>(sel);
                if (selTag && selTag->tag == "AutoRigBone") {
                    const auto& prevTr = reg->get<TransformComponent>(sel);
                    Animation::AutoRigLivePreviewState::Get().PushBoneTransformUndo(
                        static_cast<u32>(entt::to_integral(sel)),
                        prevTr.position, prevTr.rotation, prevTr.scale);
                } else {
                    EditorContext::PushUndoSnapshot();
                }
            }
            auto& activeTr = reg->get<TransformComponent>(sel);
            activeAxis_ = hoveredAxis_;
            dragStartMouse_ = Vec2(mousePos.x, mousePos.y);
            dragStartTr_ = activeTr;

            if (activeAxis_ < 3) {
                dragAxisWS_ = axes[activeAxis_];
                ImVec2 tip;
                if (WorldToScreen(origin + dragAxisWS_ * gizmoLen, viewProj, imageMinX, imageMinY, imageWidth, imageHeight, tip)) {
                    Vec2 dir2D(tip.x - originScreen.x, tip.y - originScreen.y);
                    f32 len2D = std::sqrt(dir2D.x * dir2D.x + dir2D.y * dir2D.y);
                    dragAxisScreenDir_ = (len2D > 1e-3f) ? Vec2(dir2D.x / len2D, dir2D.y / len2D) : Vec2(1.0f, 0.0f);
                } else {
                    dragAxisScreenDir_ = Vec2(1.0f, 0.0f);
                }

                // Initialize angular drag state for Rotate mode
                dragPrevAngleScreen_ = std::atan2(mousePos.y - originScreen.y, mousePos.x - originScreen.x);
                dragAccumAngleDeg_   = 0.0f;
                dragDisplayAngleDeg_ = 0.0f;
                dragStartRingAngle_  = 0.0f;

                Vec3 u = axes[(activeAxis_ + 1) % 3];
                Vec3 v = axes[(activeAxis_ + 2) % 3];
                ImVec2 pU{}, pV{};
                if (WorldToScreen(origin + u * (gizmoLen * 0.92f), viewProj, imageMinX, imageMinY, imageWidth, imageHeight, pU) &&
                    WorldToScreen(origin + v * (gizmoLen * 0.92f), viewProj, imageMinX, imageMinY, imageWidth, imageHeight, pV)) {
                    f32 cross2D = (pU.x - originScreen.x) * (pV.y - originScreen.y)
                                - (pU.y - originScreen.y) * (pV.x - originScreen.x);
                    dragRotateSign_ = (cross2D >= 0.0f) ? 1.0f : -1.0f;
                } else {
                    dragRotateSign_ = 1.0f;
                }

                Vec3 viewDir = (cameraPos - origin).Normalized();
                dragEdgeOnRotate_ = (std::abs(dragAxisWS_.Dot(viewDir)) < 0.18f);
            }
        }

        if (activeAxis_ >= 0) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                activeAxis_ = -1;
            } else {
                Vec2 mouseDelta(mousePos.x - dragStartMouse_.x, mousePos.y - dragStartMouse_.y);
                f32 projectedPx = mouseDelta.x * dragAxisScreenDir_.x + mouseDelta.y * dragAxisScreenDir_.y;
                const auto& snap = EditorContext::GetSnapSettings();

                if (mode == GizmoMode::Translate) {
                    f32 worldDelta = projectedPx * (camDist * 0.0022f);
                    if (snap.enabled) worldDelta = EditorContext::ApplySnap(worldDelta, snap.moveStep);
                    tr.position = dragStartTr_.position + dragAxisWS_ * worldDelta;
                } else if (mode == GizmoMode::Rotate) {
                    f32 angleDeg = 0.0f;
                    if (dragEdgeOnRotate_) {
                        // Edge-on ring: use perpendicular screen-space tangent for smooth, jump-free rotation
                        Vec2 tangent(-dragAxisScreenDir_.y, dragAxisScreenDir_.x);
                        f32 tangentPx = mouseDelta.x * tangent.x + mouseDelta.y * tangent.y;
                        angleDeg = tangentPx * 0.45f * dragRotateSign_;
                    } else {
                        f32 curAngle = std::atan2(mousePos.y - originScreen.y, mousePos.x - originScreen.x);
                        f32 dAng = curAngle - dragPrevAngleScreen_;
                        constexpr f32 kPi = 3.14159265359f;
                        if (dAng > kPi)       dAng -= 2.0f * kPi;
                        else if (dAng < -kPi) dAng += 2.0f * kPi;
                        dragPrevAngleScreen_ = curAngle;
                        dragAccumAngleDeg_ += RadToDeg(dAng) * dragRotateSign_;
                        angleDeg = dragAccumAngleDeg_;
                    }
                    if (snap.enabled) angleDeg = EditorContext::ApplySnap(angleDeg, snap.rotateStepDeg);
                    dragDisplayAngleDeg_ = angleDeg;
                    f32 angleRad = DegToRad(angleDeg);
                    tr.rotation = dragStartTr_.rotation;
                    if (activeAxis_ == 0)      tr.rotation.x += angleRad;
                    else if (activeAxis_ == 1) tr.rotation.y += angleRad;
                    else                       tr.rotation.z += angleRad;
                } else if (mode == GizmoMode::Scale) {
                    tr.scale = dragStartTr_.scale;
                    if (activeAxis_ == 3) {
                        f32 uniformDelta = (mouseDelta.x - mouseDelta.y) * 0.010f;
                        if (snap.enabled) uniformDelta = EditorContext::ApplySnap(uniformDelta, snap.scaleStep);
                        tr.scale.x = std::max(0.05f, tr.scale.x + uniformDelta);
                        tr.scale.y = std::max(0.05f, tr.scale.y + uniformDelta);
                        tr.scale.z = std::max(0.05f, tr.scale.z + uniformDelta);
                    } else {
                        f32 scaleDelta = projectedPx * 0.012f;
                        if (snap.enabled) scaleDelta = EditorContext::ApplySnap(scaleDelta, snap.scaleStep);
                        if (activeAxis_ == 0)      tr.scale.x = std::max(0.05f, tr.scale.x + scaleDelta);
                        else if (activeAxis_ == 1) tr.scale.y = std::max(0.05f, tr.scale.y + scaleDelta);
                        else                       tr.scale.z = std::max(0.05f, tr.scale.z + scaleDelta);
                    }
                }
                tr.shadowCacheDirty = true;
            }
        }
    }

private:
    int                hoveredAxis_       = -1; // -1 = ninguno, 0 = X, 1 = Y, 2 = Z, 3 = Uniform Scale
    int                activeAxis_        = -1;
    Vec2               dragStartMouse_    = Vec2::Zero();
    TransformComponent dragStartTr_{};
    Vec3               dragAxisWS_          = Vec3::Zero();
    Vec2               dragAxisScreenDir_   = Vec2::Zero();
    f32                dragPrevAngleScreen_ = 0.0f;
    f32                dragAccumAngleDeg_   = 0.0f;
    f32                dragDisplayAngleDeg_ = 0.0f;
    f32                dragStartRingAngle_  = 0.0f;
    f32                dragRotateSign_      = 1.0f;
    bool               dragEdgeOnRotate_    = false;
};

} // namespace StrataEngine::ViewportDetail
