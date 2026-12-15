#pragma once

#include "Core/PathResolver.hpp"
#include "Core/Types.hpp"
#include "Core/UIWidgetAsset.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <imgui.h>
#include <cstring>
#include <filesystem>
#include <string>

namespace StrataEngine {

class UIEditorPanel {
public:
    void Render() noexcept {
        if (!ImGui::Begin("UI & HUD Designer")) {
            ImGui::End();
            return;
        }

        auto& st  = UI::RuntimeUIState::Get();
        auto& hud = st.activeHud;

        ImGui::Checkbox("Enable HUD in Play/Runtime", &st.enabled);
        ImGui::SameLine();
        ImGui::Checkbox("Preview Pause Menu", &st.isPaused);
        ImGui::SameLine();
        if (ImGui::SmallButton("Reset Default HUD")) {
            hud = UI::UIScreenAsset::BuildDefaultHudPreset();
            selectedIdx_ = 0;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Save .sui")) {
            const std::string p = (Core::PathResolver::GetContentDir() / "UI" / (hud.name + ".sui.json")).string();
            if (hud.SaveToFile(p)) ConsolePanel::LogInfo("HUD guardado en " + p);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Load .sui")) {
            const std::string p = (Core::PathResolver::GetContentDir() / "UI" / (hud.name + ".sui.json")).string();
            if (hud.LoadFromFile(p)) {
                selectedIdx_ = 0;
                ConsolePanel::LogInfo("HUD cargado desde " + p);
            }
        }

        char objBuf[128] = {};
        std::strncpy(objBuf, st.objectiveText.c_str(), sizeof(objBuf) - 1);
        if (ImGui::InputText("Objective Text", objBuf, sizeof(objBuf))) st.objectiveText = objBuf;

        ImGui::Separator();

        // Left: Widget Hierarchy
        if (ImGui::BeginChild("UIWidgetList", ImVec2(210.0f, 0.0f), true)) {
            ImGui::TextColored(ImVec4(0.45f, 0.88f, 1.0f, 1.0f), "Widgets (%zu)", hud.widgets.size());
            if (ImGui::SmallButton("+ Panel"))  { AddWidget(UI::WidgetKind::Panel,       "Panel"); }
            ImGui::SameLine();
            if (ImGui::SmallButton("+ Text"))   { AddWidget(UI::WidgetKind::Text,        "Text"); }
            if (ImGui::SmallButton("+ Bar"))    { AddWidget(UI::WidgetKind::ProgressBar, "ProgressBar"); }
            ImGui::SameLine();
            if (ImGui::SmallButton("+ Button")) { AddWidget(UI::WidgetKind::Button,      "Button"); }
            ImGui::Separator();

            for (size_t i = 0; i < hud.widgets.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(hud.widgets[i].name.c_str(), i == selectedIdx_)) {
                    selectedIdx_ = i;
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();

        ImGui::SameLine();

        // Right: Selected Widget Details
        if (ImGui::BeginChild("UIWidgetProps", ImVec2(0.0f, 0.0f), true)) {
            if (selectedIdx_ < hud.widgets.size()) {
                auto& w = hud.widgets[selectedIdx_];
                ImGui::TextColored(ImVec4(0.98f, 0.80f, 0.35f, 1.0f), "Widget Properties");

                char nBuf[64] = {}, tBuf[128] = {}, bBuf[64] = {}, aBuf[64] = {}, pBuf[128] = {};
                std::strncpy(nBuf, w.name.c_str(),        sizeof(nBuf) - 1);
                std::strncpy(tBuf, w.text.c_str(),        sizeof(tBuf) - 1);
                std::strncpy(bBuf, w.binding.c_str(),     sizeof(bBuf) - 1);
                std::strncpy(aBuf, w.action.c_str(),      sizeof(aBuf) - 1);
                std::strncpy(pBuf, w.actionParam.c_str(), sizeof(pBuf) - 1);

                if (ImGui::InputText("Name", nBuf, sizeof(nBuf))) w.name = nBuf;
                ImGui::Checkbox("Visible", &w.visible);
                ImGui::SameLine();
                ImGui::Checkbox("Only When Paused", &w.showOnlyWhenPaused);

                const char* anchors[] = { "TopLeft", "TopCenter", "TopRight", "Center", "BottomLeft", "BottomCenter", "BottomRight" };
                int anc = static_cast<int>(w.anchor);
                if (ImGui::Combo("Anchor", &anc, anchors, 7)) w.anchor = static_cast<UI::WidgetAnchor>(anc);

                ImGui::DragFloat2("Offset (px)", &w.offset.x, 1.0f, -1920.0f, 1920.0f);
                ImGui::DragFloat2("Size (px)",   &w.size.x,   1.0f, 10.0f,    1920.0f);
                ImGui::ColorEdit4("FG Color",    &w.color.x);
                ImGui::ColorEdit4("BG Color",    &w.bgColor.x);
                if (ImGui::InputText("Text",         tBuf, sizeof(tBuf))) w.text        = tBuf;
                if (ImGui::InputText("Binding",      bBuf, sizeof(bBuf))) w.binding     = bBuf;
                if (ImGui::InputText("Action",       aBuf, sizeof(aBuf))) w.action      = aBuf;
                if (ImGui::InputText("Action Param", pBuf, sizeof(pBuf))) w.actionParam = pBuf;
                ImGui::TextDisabled("Bindings: PlayerHealth | EnemyCount | Objective");
                ImGui::TextDisabled("Actions: Resume | SaveGame | LoadGame | OpenLevel | QuitGame");

                if (ImGui::SmallButton("Delete Widget")) {
                    hud.widgets.erase(hud.widgets.begin() + static_cast<ptrdiff_t>(selectedIdx_));
                    if (selectedIdx_ >= hud.widgets.size() && !hud.widgets.empty()) selectedIdx_ = hud.widgets.size() - 1;
                }
            } else {
                ImGui::TextDisabled("Selecciona un widget para editar.");
            }
        }
        ImGui::EndChild();

        ImGui::End();
    }

private:
    void AddWidget(UI::WidgetKind kind, const char* baseName) {
        auto& hud = UI::RuntimeUIState::Get().activeHud;
        UI::UIWidget w{};
        w.name = std::string(baseName) + "_" + std::to_string(hud.widgets.size() + 1);
        w.kind = kind;
        w.text = w.name;
        hud.widgets.push_back(std::move(w));
        selectedIdx_ = hud.widgets.size() - 1;
    }

    size_t selectedIdx_ = 0;
};

} // namespace StrataEngine
