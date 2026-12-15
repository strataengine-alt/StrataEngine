#pragma once

#include "Renderer/CinematicCameraSettings.hpp"
#include "Renderer/PostProcessSettings.hpp"
#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"

namespace StrataEngine {

class CineCameraPanel {
public:
    void Render() noexcept {
        if (!ImGui::Begin("Camera Optics")) {
            ImGui::End();
            return;
        }

        auto& cam = Renderer::GetGlobalCineCameraSettings();
        const auto& pp = Renderer::GetGlobalPostProcessSettings();

        ImGui::Checkbox("Enable Cinematic Camera", &cam.enabled);
        ImGui::Separator();

        ImGui::TextUnformatted("Camera Presets:");
        if (ImGui::SmallButton("Cinema 35mm"))     cam.ApplyCinema35mmPreset();
        ImGui::SameLine();
        if (ImGui::SmallButton("Portrait f/1.4"))  cam.ApplyPortraitF14Preset();
        ImGui::SameLine();
        if (ImGui::SmallButton("Anamorphic 2.39")) cam.ApplyAnamorphic239Preset();
        ImGui::SameLine();
        if (ImGui::SmallButton("Action 1/1000"))   cam.ApplyAction1000Preset();

        ImGui::Separator();
        ImGui::BeginDisabled(!cam.enabled);

        if (ImGui::CollapsingHeader("1. Sensor & Lens (Optics)", ImGuiTreeNodeFlags_DefaultOpen)) {
            const char* sensorNames[] = { "Full Frame 35mm", "Super 35 Cinema", "Micro 4/3", "IMAX 70mm", "Custom" };
            int sIdx = static_cast<int>(cam.sensorPreset);
            if (ImGui::Combo("Sensor Preset", &sIdx, sensorNames, 5)) {
                cam.ApplySensorPreset(static_cast<Renderer::SensorPreset>(sIdx));
            }
            if (cam.sensorPreset == Renderer::SensorPreset::Custom) {
                ImGui::DragFloat("Sensor Width (mm)",  &cam.sensorWidthMm,  0.5f, 8.0f, 80.0f);
                ImGui::DragFloat("Sensor Height (mm)", &cam.sensorHeightMm, 0.5f, 6.0f, 60.0f);
            } else {
                ImGui::TextDisabled("Sensor: %.2f x %.2f mm", cam.sensorWidthMm, cam.sensorHeightMm);
            }

            StrataUI::SliderFloat("Focal Length (mm)", &cam.focalLengthMm, 14.0f, 200.0f, "%.1f mm");
            ImGui::TextDisabled("Derived Vertical FOV: %.1f deg", cam.GetVerticalFovDeg());
            StrataUI::SliderFloat("Anamorphic Squeeze", &cam.anamorphicSqueeze, 1.0f, 2.0f, "%.2fx");
            ImGui::DragFloat("Near Clip (m)", &cam.nearClip, 0.01f, 0.05f, 5.0f);
            ImGui::DragFloat("Far Clip (m)",  &cam.farClip,  5.0f,  50.0f, 2000.0f);
        }

        if (ImGui::CollapsingHeader("2. Physical Exposure (EV100)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Use Physical Exposure", &cam.usePhysicalExposure);
            ImGui::BeginDisabled(!cam.usePhysicalExposure);
            StrataUI::SliderFloat("Aperture (f-stop)", &cam.apertureFStop, 1.4f, 16.0f, "f/%.1f");
            StrataUI::SliderFloat("Shutter (1/x s)",   &cam.shutterSpeedInv, 24.0f, 4000.0f, "1/%.0f s", ImGuiSliderFlags_Logarithmic);
            StrataUI::SliderFloat("Shutter Angle",     &cam.shutterAngleDeg, 90.0f, 360.0f, "%.0f deg");
            StrataUI::SliderFloat("ISO",               &cam.iso, 100.0f, 6400.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
            StrataUI::SliderFloat("Exposure Comp (EV)", &cam.exposureCompensationEV, -5.0f, 5.0f, "%+.2f EV");
            ImGui::TextDisabled("EV100: %.2f | Effective Exposure: %.2fx",
                                cam.ComputeEV100(),
                                cam.ComputePhysicalExposure(pp.exposure));
            ImGui::EndDisabled();
        }

        if (ImGui::CollapsingHeader("3. Focus & Depth of Field (Bokeh)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Enable Depth of Field", &cam.enableDoF);
            ImGui::SameLine();
            ImGui::Checkbox("Focus Peaking", &cam.focusPeaking);

            const char* dofMethods[] = { "Vogel Disk (Circular)", "Polygonal Bokeh (5-8 Blades)", "Fast Gaussian (Performance)" };
            int mIdx = static_cast<int>(cam.dofMethod);
            if (ImGui::Combo("DoF Method", &mIdx, dofMethods, 3)) {
                cam.dofMethod = static_cast<Renderer::DoFMethod>(mIdx);
            }

            ImGui::Checkbox("Depth-Aware Bokeh (Anti-Bleed)", &cam.depthAwareDoF);

            if (cam.dofMethod == Renderer::DoFMethod::PolygonalBokeh) {
                int blades = static_cast<int>(cam.bokehBlades);
                if (StrataUI::SliderInt("Bokeh Blades", &blades, 5, 8)) {
                    cam.bokehBlades = static_cast<u32>(blades);
                }
            }

            ImGui::Checkbox("Auto-Focus Selected Entity", &cam.autoFocusSelected);
            ImGui::BeginDisabled(cam.autoFocusSelected);
            ImGui::DragFloat("Focus Distance (m)", &cam.focusDistance, 0.1f, 0.3f, 300.0f, "%.2f m");
            ImGui::EndDisabled();

            StrataUI::SliderFloat("Max Bokeh Radius (px)", &cam.maxCoCRadiusPx, 0.0f, 24.0f, "%.1f px");
            StrataUI::SliderFloat("Bokeh Highlight Boost", &cam.bokehHighlightBoost, 0.0f, 1.5f);
            ImGui::TextDisabled("DoF Samples: %u (ajustable en Post-Processing)", pp.dofSamples);
        }

        if (ImGui::CollapsingHeader("4. Motion Blur & Film Grain", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Enable Camera Motion Blur", &cam.enableMotionBlur);
            ImGui::BeginDisabled(!cam.enableMotionBlur);
            StrataUI::SliderFloat("Motion Blur Intensity", &cam.motionBlurIntensity, 0.0f, 1.0f);
            StrataUI::SliderFloat("Max Velocity Clamp",    &cam.maxVelocityClamp, 0.005f, 0.08f, "%.3f");
            ImGui::EndDisabled();

            ImGui::Separator();
            StrataUI::SliderFloat("Film Grain", &cam.filmGrainIntensity, 0.0f, 0.40f);
            ImGui::SameLine();
            ImGui::Checkbox("Link to ISO", &cam.linkGrainToISO);
        }

        if (ImGui::CollapsingHeader("5. Framing Guides", ImGuiTreeNodeFlags_DefaultOpen)) {
            const char* guideNames[] = { "None", "16:9 (HD)", "2.39:1 (Cinemascope)", "1.85:1 (Flat)", "4:3 (Academy)" };
            int gIdx = static_cast<int>(cam.aspectGuide);
            if (ImGui::Combo("Aspect Letterbox", &gIdx, guideNames, 5)) {
                cam.aspectGuide = static_cast<Renderer::AspectGuide>(gIdx);
            }
            ImGui::Checkbox("Rule of Thirds Grid", &cam.ruleOfThirds);
        }

        ImGui::EndDisabled();
        ImGui::End();
    }
};

} // namespace StrataEngine
