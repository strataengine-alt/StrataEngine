#pragma once

#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/core/EditableWidgets.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "Renderer/Vfx/EffekseerBackendDX12.hpp"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <imgui.h>
#include <string>

namespace StrataEngine {

class VfxStudioPanel {
public:
    static ParticleEmitterComponent MakePreset(const std::string& presetName) noexcept {
        ParticleEmitterComponent pe{};
        pe.enabled = true;
        pe.previewInEdit = true;
        if (presetName == "Campfire") {
            pe.emissionRate = 32.0f; pe.particleLifetime = 1.3f; pe.particleSize = 0.22f;
            pe.initialVelocity = Vec3(0.0f, 2.8f, 0.0f); pe.spread = 0.7f; pe.gravity = 0.6f;
            pe.color = Vec3(1.0f, 0.42f, 0.08f); pe.maxParticles = 160;
        } else if (presetName == "Electric Sparks") {
            pe.emissionRate = 55.0f; pe.particleLifetime = 0.65f; pe.particleSize = 0.08f;
            pe.initialVelocity = Vec3(0.0f, 4.5f, 0.0f); pe.spread = 3.2f; pe.gravity = -9.8f;
            pe.color = Vec3(0.35f, 0.85f, 1.0f); pe.maxParticles = 220;
        } else if (presetName == "Magic Aura") {
            pe.emissionRate = 28.0f; pe.particleLifetime = 2.0f; pe.particleSize = 0.16f;
            pe.initialVelocity = Vec3(0.0f, 1.4f, 0.0f); pe.spread = 1.5f; pe.gravity = 0.35f;
            pe.color = Vec3(0.68f, 0.28f, 1.0f); pe.maxParticles = 140;
        } else if (presetName == "Smoke Plume") {
            pe.emissionRate = 18.0f; pe.particleLifetime = 3.2f; pe.particleSize = 0.42f;
            pe.initialVelocity = Vec3(0.2f, 1.8f, 0.0f); pe.spread = 0.9f; pe.gravity = 0.15f;
            pe.color = Vec3(0.45f, 0.48f, 0.52f); pe.maxParticles = 120;
        } else if (presetName == "Healing Fountain") {
            pe.emissionRate = 36.0f; pe.particleLifetime = 1.6f; pe.particleSize = 0.14f;
            pe.initialVelocity = Vec3(0.0f, 3.2f, 0.0f); pe.spread = 1.1f; pe.gravity = -1.2f;
            pe.color = Vec3(0.22f, 0.98f, 0.55f); pe.maxParticles = 160;
        } else { // Hit Burst
            pe.emissionRate = 64.0f; pe.particleLifetime = 0.45f; pe.particleSize = 0.12f;
            pe.initialVelocity = Vec3(0.0f, 2.5f, 0.0f); pe.spread = 4.2f; pe.gravity = -6.0f;
            pe.color = Vec3(1.0f, 0.82f, 0.25f); pe.maxParticles = 128;
        }
        return pe;
    }

    static entt::entity SpawnVfxPreset(entt::registry* reg, const std::string& presetName, const Vec3& pos) {
        if (!reg) return entt::null;
        EditorContext::PushUndoSnapshot();
        entt::entity e = reg->create();
        auto& tag = reg->emplace<TagComponent>(e);
        tag.name = "VFX_" + presetName;
        tag.tag  = "VFX";
        auto& tr = reg->emplace<TransformComponent>(e);
        tr.position = pos;
        reg->emplace<ParticleEmitterComponent>(e, MakePreset(presetName));
        EditorContext::SetSelectedEntity(e);
        ConsolePanel::LogInfo("[StrataFX] Spawned VFX preset: " + presetName);
        return e;
    }

    void Render() noexcept {
        if (!ImGui::Begin("StrataFX (VFX Studio)")) {
            ImGui::End();
            return;
        }

        auto* reg = EditorContext::GetRegistry();
        ImGui::TextUnformatted("Quick-Spawn 3D / HD-2D VFX Presets:");
        const char* presets[] = { "Campfire", "Electric Sparks", "Magic Aura", "Smoke Plume", "Healing Fountain", "Hit Burst" };
        for (int i = 0; i < 6; ++i) {
            if (i % 3 != 0) ImGui::SameLine();
            if (ImGui::Button(presets[i], ImVec2(128.0f, 0.0f))) {
                SpawnVfxPreset(reg, presets[i], Vec3(0.0f, 0.5f, 0.0f));
            }
        }

        ImGui::Separator();

        entt::entity sel = EditorContext::GetSelectedEntity();
        if (reg && sel != entt::null && reg->valid(sel) && reg->all_of<ParticleEmitterComponent>(sel)) {
            auto& pe = reg->get<ParticleEmitterComponent>(sel);
            ImGui::TextColored(ImVec4(0.45f, 0.90f, 1.0f, 1.0f), "Active Emitter (%zu live particles)", pe.particles.size());
            ImGui::Checkbox("Enabled", &pe.enabled);
            ImGui::SameLine();
            ImGui::Checkbox("Preview in Edit Mode", &pe.previewInEdit);
            ImGui::SameLine();
            ImGui::Checkbox("Local Space", &pe.localSpace);

            StrataUI::SliderFloat("Emission Rate (/s)", &pe.emissionRate, 0.0f, 120.0f);
            StrataUI::SliderFloat("Lifetime (s)", &pe.particleLifetime, 0.1f, 8.0f);
            StrataUI::SliderFloat("Particle Size", &pe.particleSize, 0.02f, 1.5f);
            ImGui::DragFloat3("Initial Velocity", &pe.initialVelocity.x, 0.1f, -20.0f, 20.0f);
            StrataUI::SliderFloat("Spread", &pe.spread, 0.0f, 10.0f);
            StrataUI::SliderFloat("Gravity", &pe.gravity, -25.0f, 15.0f);
            ImGui::ColorEdit3("Color", &pe.color.x);
            int maxP = static_cast<int>(pe.maxParticles);
            if (StrataUI::SliderInt("Max Particles", &maxP, 16, 512)) {
                pe.maxParticles = static_cast<u32>(maxP);
            }

            if (ImGui::Button("Save Preset (.svfx.json)")) {
                std::filesystem::path dir = Core::PathResolver::GetContentDir() / "VFX";
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                std::string name = reg->all_of<TagComponent>(sel) ? reg->get<TagComponent>(sel).name : "CustomVFX";
                std::string path = (dir / (name + ".svfx.json")).string();
                nlohmann::json j = {
                    { "emissionRate", pe.emissionRate }, { "particleLifetime", pe.particleLifetime },
                    { "particleSize", pe.particleSize }, { "spread", pe.spread }, { "gravity", pe.gravity },
                    { "maxParticles", pe.maxParticles },
                    { "initialVelocity", { pe.initialVelocity.x, pe.initialVelocity.y, pe.initialVelocity.z } },
                    { "color", { pe.color.x, pe.color.y, pe.color.z } }
                };
                std::ofstream f(path);
                if (f.is_open()) {
                    f << j.dump(2);
                    ConsolePanel::LogInfo("[StrataFX] Saved VFX preset: " + path);
                }
            }
        } else {
            ImGui::TextDisabled("Select an entity with ParticleEmitterComponent or click a preset above.");
        }

        ImGui::Separator();
        auto& efk = Renderer::EffekseerRuntime::Get();
        ImGui::TextColored(
            efk.IsCompiledIn() ? ImVec4(0.35f, 0.95f, 0.55f, 1.0f) : ImVec4(0.95f, 0.72f, 0.30f, 1.0f),
            "Effekseer Native DX12 Runtime: %s (%d active instances)",
            efk.IsCompiledIn() ? "COMPILED & READY" : "FALLBACK (Particles Only)",
            efk.GetActiveInstanceCount());
        static char s_efkPath[256] = "Content/VFX/sample.efkefc";
        ImGui::InputText("Effekseer File (.efkefc)", s_efkPath, sizeof(s_efkPath));
        if (ImGui::Button("Play .efkefc at Origin")) {
            i32 h = efk.PlayEffect(s_efkPath, Vec3(0.0f, 1.0f, 0.0f));
            if (h >= 0) ConsolePanel::LogInfo(std::string("[Effekseer] Playing ") + s_efkPath);
            else ConsolePanel::LogWarning(std::string("[Effekseer] Could not play ") + s_efkPath + " (check file path / DX12 init)");
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop All Effekseer")) {
            efk.StopAll();
        }

        ImGui::End();
    }
};

} // namespace StrataEngine
