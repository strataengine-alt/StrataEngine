#pragma once

#include "Audio/AudioDSPSystem.hpp"
#include "Core/ECS.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"

#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <string>

namespace StrataEngine {

class AudioMixerPanel {
public:
    void Render() noexcept {
        auto* reg = EditorContext::GetRegistry();
        auto& dsp = Audio::AudioDSPSystem::Get();
        dsp.EvaluateScene(reg, ImGui::GetIO().DeltaTime);

        if (!ImGui::Begin("Audio Mixer")) {
            ImGui::End();
            return;
        }

        auto& s = dsp.GetSettings();

        ImGui::TextUnformatted("Fox-Strata v7 â€” AudioDSP Graph & 3D Spatializer");
        ImGui::Separator();

        ImGui::Checkbox("Mute All", &s.muted);
        ImGui::SameLine();
        if (ImGui::SmallButton("Spawn 3D Audio Beacon")) {
            if (reg) {
                EditorContext::PushUndoSnapshot();
                auto e = reg->create();
                reg->emplace<TagComponent>(e).name = "Audio_Beacon_3D";
                auto& tr = reg->emplace<TransformComponent>(e);
                tr.position = Vec3(3.0f, 1.5f, 0.0f);
                tr.scale    = Vec3(0.4f, 0.4f, 0.4f);
                auto& mat = reg->emplace<MaterialComponent>(e);
                mat.albedo = Vec3(0.15f, 0.90f, 0.50f);
                mat.emissive = Vec3(0.15f, 0.90f, 0.50f);
                mat.emissiveIntensity = 0.8f;
                auto& aud = reg->emplace<AudioSourceComponent>(e);
                aud.clipPath  = "Content/Audio/beacon_loop.wav";
                aud.loop      = true;
                aud.spatial3D = true;
                aud.isPlaying = true;
                EditorContext::SetSelectedEntity(e);
                ConsolePanel::LogInfo("[AudioDSP] Audio_Beacon_3D creado y reproduciendo.");
            }
        }

        // Medidores VU EstÃ©reo (L / R)
        ImGui::Text("Master L:");
        ImGui::SameLine(80.0f);
        ImGui::ProgressBar(dsp.GetMasterMeterL(), ImVec2(-1.0f, 14.0f), "");
        ImGui::Text("Master R:");
        ImGui::SameLine(80.0f);
        ImGui::ProgressBar(dsp.GetMasterMeterR(), ImVec2(-1.0f, 14.0f), "");

        ImGui::Separator();
        if (ImGui::CollapsingHeader("Mixer Buses", ImGuiTreeNodeFlags_DefaultOpen)) {
            StrataUI::SliderFloat("Master",   &s.masterVolume,   0.0f, 1.5f);
            StrataUI::SliderFloat("SFX 3D",   &s.sfxVolume,      0.0f, 1.5f);
            StrataUI::SliderFloat("Ambience", &s.ambienceVolume, 0.0f, 1.5f);
            StrataUI::SliderFloat("UI",       &s.uiVolume,       0.0f, 1.5f);
        }

        if (ImGui::CollapsingHeader("Procedural Reverb & 3D Attenuation", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Enable Reverb", &s.reverbEnabled);
            ImGui::BeginDisabled(!s.reverbEnabled);
            StrataUI::SliderFloat("Reverb Wet Mix", &s.reverbWetMix,   0.0f, 1.0f);
            StrataUI::SliderFloat("Room Size",      &s.reverbRoomSize, 0.1f, 1.0f);
            StrataUI::SliderFloat("Damping",        &s.reverbDamping,  0.0f, 1.0f);
            ImGui::EndDisabled();

            ImGui::Separator();
            ImGui::DragFloat("Min Distance (m)", &s.minDistance,   0.1f, 0.2f, 20.0f);
            ImGui::DragFloat("Max Distance (m)", &s.maxDistance,   0.5f, 5.0f, 200.0f);
            StrataUI::SliderFloat("Rolloff Factor", &s.rolloffFactor, 0.2f, 4.0f);
            StrataUI::SliderFloat("Air Absorption", &s.airAbsorption, 0.0f, 1.0f);
        }

        ImGui::Separator();
        const auto& voices = dsp.GetVoices();
        ImGui::Text("Active 3D Audio Sources (%zu):", voices.size());
        if (ImGui::BeginChild("AudioVoicesList", ImVec2(0, 120), true)) {
            for (const auto& v : voices) {
                ImGui::Text("%s %s | Dist: %.1fm | Pan: %+.2f | LPF: %.0fHz",
                            v.isPlaying ? "[PLAY]" : "[STOP]",
                            v.name.c_str(),
                            v.distance,
                            v.pan,
                            v.lowPassCutoffHz);
            }
        }
        ImGui::EndChild();

        ImGui::End();
    }
};

} // namespace StrataEngine
