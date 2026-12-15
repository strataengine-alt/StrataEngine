#pragma once

#include "Renderer/CinematicCameraSettings.hpp"
#include "Renderer/EnvironmentSettings.hpp"
#include "Renderer/PostProcessSettings.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <filesystem>
#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <string>

namespace StrataEngine {

class PostProcessPanel {
public:
    void Render() noexcept {
        if (!ImGui::Begin("Post-FX & Grading")) {
            ImGui::End();
            return;
        }

        auto& pp  = Renderer::GetGlobalPostProcessSettings();
        auto& env = Renderer::GetGlobalEnvironmentSettings();

        ImGui::Checkbox("Enable Post-Processing", &pp.enabled);
        ImGui::SameLine();
        ImGui::TextDisabled("[HDR R11G11B10F]");

        const char* toneMappers[] = {
            "None (Linear Clamp)",
            "ACES Filmic",
            "AgX Filmic (Default)",
            "AgX Filmic (Punchy)"
        };
        int tmIdx = static_cast<int>(pp.toneMapper);
        if (ImGui::Combo("Tone Mapper", &tmIdx, toneMappers, 4)) {
            pp.toneMapper = static_cast<Renderer::ToneMapper>(tmIdx);
            pp.enableACES = (pp.toneMapper != Renderer::ToneMapper::None);
        }

        ImGui::Separator();
        if (ImGui::CollapsingHeader("HDRI Environment Light (.hdr)", ImGuiTreeNodeFlags_DefaultOpen)) {
            const std::string hdrLabel = env.hdrPath.empty()
                ? "<None - Drag .hdr to Viewport>"
                : std::filesystem::path(env.hdrPath).filename().string();
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "HDRI: %s", hdrLabel.c_str());

            if (ImGui::SmallButton("Browse .hdr...")) {
                char fileBuf[MAX_PATH] = {};
                OPENFILENAMEA ofn{};
                ofn.lStructSize     = sizeof(OPENFILENAMEA);
                ofn.lpstrFilter     = "Radiance HDR (*.hdr)\0*.hdr\0All Files (*.*)\0*.*\0";
                ofn.lpstrFile       = fileBuf;
                ofn.nMaxFile        = MAX_PATH;
                ofn.lpstrInitialDir = "E:\\StrataEngine\\Content\\Textures";
                ofn.lpstrTitle      = "Select HDRI Environment Map (.hdr)";
                ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                if (GetOpenFileNameA(&ofn)) {
                    env.SetHdr(fileBuf);
                }
            }
            if (!env.hdrPath.empty()) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Clear##ClearHdr")) {
                    env.ClearHdr();
                }
            }

            ImGui::Checkbox("Enable HDRI Light", &env.enabled);
            ImGui::SameLine();
            ImGui::Checkbox("Show Skybox", &env.showSkybox);
            StrataUI::SliderFloat("HDRI Intensity", &env.intensity, 0.0f, 5.0f, "%.2f");
            StrataUI::SliderFloat("HDRI Rotation (deg)", &env.rotationDeg, 0.0f, 360.0f, "%.1f");
            ImGui::BeginDisabled(!env.showSkybox);
            StrataUI::SliderFloat("Skybox Blur", &env.skyboxBlur, 0.0f, 1.0f, "%.2f");
            ImGui::EndDisabled();
        }

        ImGui::Separator();
        if (ImGui::CollapsingHeader("Anti-Aliasing (Spatial & Post-Process)", ImGuiTreeNodeFlags_DefaultOpen)) {
            const char* aaModes[] = {
                "Off",
                "FXAA (Post-Process)",
                "MLAA (Morphological)",
                "SMAA (Subpixel Morphological)",
                "SSAA (Supersampling)",
                "MSAA (Multisampling)",
                "CSAA / EQAA (Coverage)"
            };
            int aaIdx = static_cast<int>(pp.aaMode);
            if (ImGui::Combo("AA Mode", &aaIdx, aaModes, 7)) {
                pp.aaMode = static_cast<Renderer::AntiAliasingMode>(aaIdx);
            }

            if (pp.aaMode == Renderer::AntiAliasingMode::FXAA ||
                pp.aaMode == Renderer::AntiAliasingMode::MLAA ||
                pp.aaMode == Renderer::AntiAliasingMode::SMAA) {
                StrataUI::SliderFloat("Edge Threshold", &pp.aaEdgeThreshold, 0.02f, 0.25f, "%.4f");
                if (pp.aaMode != Renderer::AntiAliasingMode::MLAA) {
                    StrataUI::SliderFloat("Subpixel Quality", &pp.aaSubpixelQuality, 0.0f, 1.0f, "%.2f");
                }
                if (pp.aaMode == Renderer::AntiAliasingMode::SMAA) {
                    StrataUI::SliderFloat("SMAA Sharpness", &pp.aaSharpness, 0.0f, 0.6f, "%.2f");
                }
            } else if (pp.aaMode == Renderer::AntiAliasingMode::SSAA) {
                StrataUI::SliderFloat("SSAA Scale", &pp.ssaaScale, 1.25f, 2.0f, "%.2fx");
                ImGui::TextDisabled("Renderiza a resolucion escalada y reduce con filtro nitido.");
            } else if (pp.aaMode == Renderer::AntiAliasingMode::MSAA ||
                       pp.aaMode == Renderer::AntiAliasingMode::CSAA_EQAA) {
                const char* sampleOpts[] = { "2x", "4x", "8x" };
                int sIdx = (pp.msaaSamples <= 2u) ? 0 : ((pp.msaaSamples <= 4u) ? 1 : 2);
                if (ImGui::Combo("Samples", &sIdx, sampleOpts, 3)) {
                    pp.msaaSamples = (sIdx == 0) ? 2u : ((sIdx == 1) ? 4u : 8u);
                }
                if (pp.aaMode == Renderer::AntiAliasingMode::CSAA_EQAA) {
                    ImGui::TextDisabled("Usa nivel de calidad de cobertura maximo del driver DX12.");
                }
            }
        }

        ImGui::Separator();
        ImGui::TextUnformatted("Color Presets:");
        if (ImGui::SmallButton("Cinematic AgX"))  pp.ApplyAgXCinematicPreset();
        ImGui::SameLine();
        if (ImGui::SmallButton("Cinematic ACES")) pp.ApplyCinematicPreset();
        ImGui::SameLine();
        if (ImGui::SmallButton("Neutral"))        pp.ApplyNeutralPreset();
        ImGui::SameLine();
        if (ImGui::SmallButton("Warm Sunset"))    pp.ApplyWarmSunsetPreset();
        ImGui::SameLine();
        if (ImGui::SmallButton("Noir"))           pp.ApplyNoirPreset();

        ImGui::Separator();
        if (ImGui::CollapsingHeader("Render Quality & Samples (Vogel + IGN)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::TextUnformatted("Quality Presets:");
            ImGui::SameLine();
            if (ImGui::SmallButton("Performance")) pp.ApplyPerformanceQuality();
            ImGui::SameLine();
            if (ImGui::SmallButton("Realtime"))    pp.ApplyRealtimeQuality();
            ImGui::SameLine();
            if (ImGui::SmallButton("Ultra"))       pp.ApplyUltraQuality();

            int bloomS = static_cast<int>(pp.bloomSamples);
            if (StrataUI::SliderInt("Bloom Samples", &bloomS, 8, 64)) {
                pp.bloomSamples = static_cast<u32>(bloomS);
            }
            StrataUI::SliderFloat("Bloom Radius (px)", &pp.bloomRadius, 0.5f, 6.0f);

            int giS = static_cast<int>(pp.giRaySamples);
            if (StrataUI::SliderInt("Strata-GI Ray Samples", &giS, 4, 32)) {
                pp.giRaySamples = static_cast<u32>(giS);
            }

            int pcfS = static_cast<int>(pp.shadowPcfSamples);
            if (StrataUI::SliderInt("Shadow PCF Samples", &pcfS, 4, 25)) {
                pp.shadowPcfSamples = static_cast<u32>(pcfS);
            }

            int dofS = static_cast<int>(pp.dofSamples);
            if (StrataUI::SliderInt("DoF Bokeh Samples", &dofS, 8, 64)) {
                pp.dofSamples = static_cast<u32>(dofS);
            }

            int mbS = static_cast<int>(pp.motionBlurSamples);
            if (StrataUI::SliderInt("Motion Blur Samples", &mbS, 4, 24)) {
                pp.motionBlurSamples = static_cast<u32>(mbS);
            }
        }

        ImGui::Separator();
        ImGui::BeginDisabled(!pp.enabled);

        if (ImGui::CollapsingHeader("Tone Mapping & Exposure", ImGuiTreeNodeFlags_DefaultOpen)) {
            StrataUI::SliderFloat("Exposure", &pp.exposure, 0.05f, 5.0f, "%.3f");
            const auto& cineCam = Renderer::GetGlobalCineCameraSettings();
            if (cineCam.enabled && cineCam.usePhysicalExposure) {
                const f32 effExp = cineCam.ComputePhysicalExposure(pp.exposure);
                ImGui::TextDisabled("Effective Exposure: %.2fx (Cine EV100 x Post)", effExp);
            }
            StrataUI::SliderFloat("Gamma", &pp.gamma, 0.6f, 1.6f, "%.3f");
        }

        if (ImGui::CollapsingHeader("Bloom (HDR)", ImGuiTreeNodeFlags_DefaultOpen)) {
            StrataUI::SliderFloat("Bloom Threshold", &pp.bloomThreshold, 0.2f, 3.0f);
            StrataUI::SliderFloat("Bloom Intensity", &pp.bloomIntensity, 0.0f, 1.5f);
        }

        if (ImGui::CollapsingHeader("Color Grading & Lens", ImGuiTreeNodeFlags_DefaultOpen)) {
            StrataUI::SliderFloat("Temperature", &pp.temperature, -1.0f, 1.0f);
            StrataUI::SliderFloat("Saturation", &pp.saturation, 0.0f, 2.0f);
            StrataUI::SliderFloat("Contrast", &pp.contrast, 0.5f, 1.8f);
            StrataUI::SliderFloat("Vignette", &pp.vignette, 0.0f, 0.85f);
            StrataUI::SliderFloat("Chromatic Aberration", &pp.chromaticAberration, 0.0f, 0.01f, "%.4f");
        }

        ImGui::EndDisabled();
        ImGui::End();
    }
};

} // namespace StrataEngine
