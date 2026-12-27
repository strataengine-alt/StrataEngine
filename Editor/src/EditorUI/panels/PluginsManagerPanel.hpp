#pragma once

#include "Core/PathResolver.hpp"
#include "Core/PluginSystem.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include <filesystem>
#include <imgui.h>
#include <string>

namespace StrataEngine {

class PluginsManagerPanel {
public:
    void Render() noexcept {
        if (!ImGui::Begin("Plugins Manager")) {
            ImGui::End();
            return;
        }

        auto& pm = Core::PluginManager::Get();
        ImGui::TextUnformatted("StrataEngine Modular Architecture — Core Native Modules & Toggleable Plugins");
        if (ImGui::Button("Save Project Plugin Config")) {
            const std::string cfgPath = (Core::PathResolver::GetProjectRoot() / "strata_plugins.json").string();
            if (pm.SaveProjectPluginState(cfgPath)) {
                ConsolePanel::LogInfo("[Plugins] Saved plugin configuration: " + cfgPath);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Reload Config")) {
            const std::string cfgPath = (Core::PathResolver::GetProjectRoot() / "strata_plugins.json").string();
            if (pm.LoadProjectPluginState(cfgPath)) {
                ConsolePanel::LogInfo("[Plugins] Reloaded plugin configuration.");
            }
        }
        ImGui::Separator();

        auto renderGroup = [&](const char* title, bool wantNative) {
            ImGui::TextColored(wantNative ? ImVec4(0.35f, 0.90f, 0.55f, 1.0f) : ImVec4(0.45f, 0.80f, 1.0f, 1.0f), "%s", title);
            ImGui::Spacing();
            for (auto& p : pm.GetPluginsMutable()) {
                if (p.isNative != wantNative) continue;
                ImGui::PushID(p.id.c_str());

                if (p.isNative) {
                    bool alwaysOn = true;
                    ImGui::BeginDisabled();
                    ImGui::Checkbox("##en", &alwaysOn);
                    ImGui::EndDisabled();
                } else {
                    if (ImGui::Checkbox("##en", &p.enabled)) {
                        ConsolePanel::LogInfo("[Plugins] " + p.displayName + (p.enabled ? " ENABLED" : " DISABLED"));
                    }
                }
                ImGui::SameLine();
                ImGui::Text("%s  [%s | %s]", p.displayName.c_str(), p.category.c_str(), p.license.c_str());
                ImGui::SameLine();
                if (p.compiledIn) {
                    ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f), "(Compiled-In)");
                } else {
                    ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.30f, 1.0f), "(Fallback / Ready for SDK)");
                }
                ImGui::Indent(26.0f);
                ImGui::TextDisabled("%s", p.description.c_str());
                ImGui::Unindent(26.0f);
                ImGui::PopID();
            }
            ImGui::Separator();
        };

        renderGroup("Core Native Modules (Always Active)", true);
        renderGroup("Optional Plugins (Toggle Per Project)", false);

        ImGui::End();
    }
};

} // namespace StrataEngine
