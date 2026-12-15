#pragma once

#include "Core/Types.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace StrataEngine::UI {

enum class WidgetKind : u32 {
    Panel       = 0,
    Text        = 1,
    ProgressBar = 2,
    Button      = 3
};

enum class WidgetAnchor : u32 {
    TopLeft      = 0,
    TopCenter    = 1,
    TopRight     = 2,
    Center       = 3,
    BottomLeft   = 4,
    BottomCenter = 5,
    BottomRight  = 6
};

struct UIWidget {
    std::string  name               = "Widget";
    WidgetKind   kind               = WidgetKind::Text;
    WidgetAnchor anchor             = WidgetAnchor::TopLeft;
    Vec2         offset             = Vec2(24.0f, 24.0f);
    Vec2         size               = Vec2(220.0f, 28.0f);
    Vec4         color              = Vec4(0.95f, 0.97f, 1.0f, 1.0f);
    Vec4         bgColor            = Vec4(0.08f, 0.10f, 0.14f, 0.78f);
    std::string  text               = "Label";
    std::string  binding;           // "", "PlayerHealth", "EnemyCount", "Objective"
    std::string  action;            // "", "Resume", "SaveGame", "LoadGame", "OpenLevel", "QuitGame", "EmitSignal"
    std::string  actionParam;
    bool         visible            = true;
    bool         showOnlyWhenPaused = false;
};

struct UIScreenAsset {
    std::string           name = "DefaultHUD";
    std::vector<UIWidget> widgets;

    static UIScreenAsset BuildDefaultHudPreset() {
        UIScreenAsset s{};
        s.name = "InGameHUD";

        UIWidget hpBg{};
        hpBg.name    = "HealthPanel";
        hpBg.kind    = WidgetKind::Panel;
        hpBg.anchor  = WidgetAnchor::TopLeft;
        hpBg.offset  = Vec2(18.0f, 18.0f);
        hpBg.size    = Vec2(250.0f, 58.0f);
        hpBg.bgColor = Vec4(0.06f, 0.08f, 0.12f, 0.72f);
        s.widgets.push_back(hpBg);

        UIWidget hpBar{};
        hpBar.name    = "PlayerHealthBar";
        hpBar.kind    = WidgetKind::ProgressBar;
        hpBar.anchor  = WidgetAnchor::TopLeft;
        hpBar.offset  = Vec2(28.0f, 44.0f);
        hpBar.size    = Vec2(230.0f, 20.0f);
        hpBar.color   = Vec4(0.22f, 0.85f, 0.42f, 1.0f);
        hpBar.bgColor = Vec4(0.18f, 0.08f, 0.08f, 0.90f);
        hpBar.text    = "HP";
        hpBar.binding = "PlayerHealth";
        s.widgets.push_back(hpBar);

        UIWidget objTxt{};
        objTxt.name    = "ObjectiveText";
        objTxt.kind    = WidgetKind::Text;
        objTxt.anchor  = WidgetAnchor::TopLeft;
        objTxt.offset  = Vec2(28.0f, 24.0f);
        objTxt.size    = Vec2(230.0f, 18.0f);
        objTxt.color   = Vec4(0.95f, 0.86f, 0.42f, 1.0f);
        objTxt.text    = "Objective: Explore & Survive";
        objTxt.binding = "Objective";
        s.widgets.push_back(objTxt);

        UIWidget enemyTxt{};
        enemyTxt.name    = "EnemyCounter";
        enemyTxt.kind    = WidgetKind::Text;
        enemyTxt.anchor  = WidgetAnchor::TopRight;
        enemyTxt.offset  = Vec2(-180.0f, 24.0f);
        enemyTxt.size    = Vec2(160.0f, 22.0f);
        enemyTxt.color   = Vec4(1.0f, 0.55f, 0.48f, 1.0f);
        enemyTxt.text    = "Enemies: 0";
        enemyTxt.binding = "EnemyCount";
        s.widgets.push_back(enemyTxt);

        // Pause Menu Overlay (toggled with ESC / Start)
        UIWidget pauseBg{};
        pauseBg.name               = "PausePanel";
        pauseBg.kind               = WidgetKind::Panel;
        pauseBg.anchor             = WidgetAnchor::Center;
        pauseBg.offset             = Vec2(-135.0f, -130.0f);
        pauseBg.size               = Vec2(270.0f, 260.0f);
        pauseBg.bgColor            = Vec4(0.07f, 0.09f, 0.13f, 0.92f);
        pauseBg.showOnlyWhenPaused = true;
        s.widgets.push_back(pauseBg);

        UIWidget pauseTitle{};
        pauseTitle.name               = "PauseTitle";
        pauseTitle.kind               = WidgetKind::Text;
        pauseTitle.anchor             = WidgetAnchor::Center;
        pauseTitle.offset             = Vec2(-50.0f, -110.0f);
        pauseTitle.size               = Vec2(120.0f, 24.0f);
        pauseTitle.color              = Vec4(0.98f, 0.85f, 0.35f, 1.0f);
        pauseTitle.text               = "PAUSED";
        pauseTitle.showOnlyWhenPaused = true;
        s.widgets.push_back(pauseTitle);

        auto addPauseBtn = [&](const char* nm, const char* label, f32 yOff, const char* act, const char* param) {
            UIWidget b{};
            b.name               = nm;
            b.kind               = WidgetKind::Button;
            b.anchor             = WidgetAnchor::Center;
            b.offset             = Vec2(-105.0f, yOff);
            b.size               = Vec2(210.0f, 34.0f);
            b.color              = Vec4(0.95f, 0.97f, 1.0f, 1.0f);
            b.bgColor            = Vec4(0.18f, 0.38f, 0.56f, 1.0f);
            b.text               = label;
            b.action             = act;
            b.actionParam        = param;
            b.showOnlyWhenPaused = true;
            s.widgets.push_back(b);
        };
        addPauseBtn("BtnResume", "Resume Game",  -68.0f, "Resume",   "");
        addPauseBtn("BtnSave",   "Save Game",    -24.0f, "SaveGame", "slot1");
        addPauseBtn("BtnLoad",   "Load Game",     20.0f, "LoadGame", "slot1");
        addPauseBtn("BtnQuit",   "Quit Game",     68.0f, "QuitGame", "");

        return s;
    }

    bool SaveToFile(const std::string& path) const {
        if (path.empty()) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path p(path);
        if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);

        nlohmann::json j;
        j["name"] = name;
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& w : widgets) {
            arr.push_back({
                {"name",               w.name},
                {"kind",               static_cast<u32>(w.kind)},
                {"anchor",             static_cast<u32>(w.anchor)},
                {"offset",             { w.offset.x, w.offset.y }},
                {"size",               { w.size.x, w.size.y }},
                {"color",              { w.color.x, w.color.y, w.color.z, w.color.w }},
                {"bgColor",            { w.bgColor.x, w.bgColor.y, w.bgColor.z, w.bgColor.w }},
                {"text",               w.text},
                {"binding",            w.binding},
                {"action",             w.action},
                {"actionParam",        w.actionParam},
                {"visible",            w.visible},
                {"showOnlyWhenPaused", w.showOnlyWhenPaused}
            });
        }
        j["widgets"] = std::move(arr);

        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << j.dump(2);
        return true;
    }

    bool LoadFromFile(const std::string& path) {
        std::ifstream in(path);
        if (!in.is_open()) return false;
        try {
            nlohmann::json j;
            in >> j;
            UIScreenAsset s{};
            s.name = j.value("name", "HUD");
            if (j.contains("widgets") && j["widgets"].is_array()) {
                for (const auto& wj : j["widgets"]) {
                    UIWidget w{};
                    w.name   = wj.value("name", "Widget");
                    w.kind   = static_cast<WidgetKind>(wj.value("kind", 1u));
                    w.anchor = static_cast<WidgetAnchor>(wj.value("anchor", 0u));
                    if (wj.contains("offset") && wj["offset"].size() == 2) w.offset = Vec2(wj["offset"][0], wj["offset"][1]);
                    if (wj.contains("size") && wj["size"].size() == 2)     w.size   = Vec2(wj["size"][0], wj["size"][1]);
                    if (wj.contains("color") && wj["color"].size() == 4)   w.color  = Vec4(wj["color"][0], wj["color"][1], wj["color"][2], wj["color"][3]);
                    if (wj.contains("bgColor") && wj["bgColor"].size() == 4) w.bgColor = Vec4(wj["bgColor"][0], wj["bgColor"][1], wj["bgColor"][2], wj["bgColor"][3]);
                    w.text               = wj.value("text", "");
                    w.binding            = wj.value("binding", "");
                    w.action             = wj.value("action", "");
                    w.actionParam        = wj.value("actionParam", "");
                    w.visible            = wj.value("visible", true);
                    w.showOnlyWhenPaused = wj.value("showOnlyWhenPaused", false);
                    s.widgets.push_back(std::move(w));
                }
            }
            *this = std::move(s);
            return true;
        } catch (...) {
            return false;
        }
    }
};

struct RuntimeUIState {
    UIScreenAsset activeHud     = UIScreenAsset::BuildDefaultHudPreset();
    bool          enabled       = true;
    bool          isPaused      = false;
    bool          isGameOver    = false;
    u32           currentLevel  = 1u;
    u32           totalKills    = 0u;
    f32           levelClearTimer = 0.0f;
    f32           attackFlashTimer = 0.0f;
    std::string   objectiveText = "Level 1 - Eliminate Enemies (Click / F to Attack)";
    std::string   statusToast;
    f32           toastTimer    = 0.0f;

    static RuntimeUIState& Get() noexcept {
        static RuntimeUIState inst;
        return inst;
    }

    void ResetRun() {
        isPaused         = false;
        isGameOver       = false;
        currentLevel     = 1u;
        totalKills       = 0u;
        levelClearTimer  = 0.0f;
        attackFlashTimer = 0.0f;
        objectiveText    = "Level 1 - Eliminate Enemies (Click / F to Attack)";
        ShowToast("Level 1 Started!", 2.0f);
    }

    void ShowToast(const std::string& msg, f32 sec = 2.5f) {
        statusToast = msg;
        toastTimer  = sec;
    }
};

} // namespace StrataEngine::UI
