#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "Core/UIWidgetAsset.hpp"

#include <imgui.h>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>

namespace StrataEngine::UI {

struct HudActionResult {
    std::string action;
    std::string param;
};

inline ImVec2 ComputeAnchoredPos(WidgetAnchor anchor, const Vec2& offset, ImVec2 vpMin, ImVec2 vpMax) noexcept {
    const f32 w = vpMax.x - vpMin.x;
    const f32 h = vpMax.y - vpMin.y;
    ImVec2 base = vpMin;
    switch (anchor) {
        case WidgetAnchor::TopLeft:      base = ImVec2(vpMin.x,           vpMin.y);           break;
        case WidgetAnchor::TopCenter:    base = ImVec2(vpMin.x + w * 0.5f, vpMin.y);           break;
        case WidgetAnchor::TopRight:     base = ImVec2(vpMax.x,           vpMin.y);           break;
        case WidgetAnchor::Center:       base = ImVec2(vpMin.x + w * 0.5f, vpMin.y + h * 0.5f); break;
        case WidgetAnchor::BottomLeft:   base = ImVec2(vpMin.x,           vpMax.y);           break;
        case WidgetAnchor::BottomCenter: base = ImVec2(vpMin.x + w * 0.5f, vpMax.y);           break;
        case WidgetAnchor::BottomRight:  base = ImVec2(vpMax.x,           vpMax.y);           break;
    }
    return ImVec2(base.x + offset.x, base.y + offset.y);
}

inline HudActionResult DrawRuntimeHudOverlay(
    entt::registry* reg,
    ImVec2 vpMin,
    ImVec2 vpMax,
    f32 dt,
    bool interactiveButtons = true) noexcept
{
    HudActionResult res{};
    auto& state = RuntimeUIState::Get();
    if (!state.enabled) return res;

    if (state.toastTimer > 0.0f) state.toastTimer = std::max(0.0f, state.toastTimer - dt);
    if (state.attackFlashTimer > 0.0f) state.attackFlashTimer = std::max(0.0f, state.attackFlashTimer - dt);

    // Gather live telemetry from ECS
    f32 playerHp = 100.0f, playerMaxHp = 100.0f;
    bool hasPlayerHp = false;
    bool hasEnemies  = false;
    bool playerDead  = false;
    u32 enemyCount = 0u;
    if (reg) {
        for (auto [e, cc] : reg->view<CharacterControllerComponent>().each()) {
            if (!cc.isPlayer) continue;
            if (const auto* hp = reg->try_get<HealthComponent>(e)) {
                playerHp    = hp->currentHealth;
                playerMaxHp = std::max(hp->maxHealth, 1.0f);
                hasPlayerHp = true;
                playerDead  = hp->isDead || (hp->currentHealth <= 0.0f);
            }
            break;
        }
        for (auto [e, ai] : reg->view<AIAgentComponent>().each()) {
            if (!ai.enabled) continue;
            hasEnemies = true;
            if (const auto* hp = reg->try_get<HealthComponent>(e); hp && hp->isDead) continue;
            enemyCount++;
        }
    }
    if (playerDead) {
        state.isGameOver = true;
        state.isPaused   = false;
    }

    // Do not render default minigame HUD residues on clean/empty scenes without player health or enemies
    const bool isDefaultHud = (state.activeHud.name == "InGameHUD" || state.activeHud.name == "DefaultHUD" || state.activeHud.name == "Default Gameplay HUD");
    if (isDefaultHud && !hasPlayerHp && !hasEnemies && !state.isPaused && !state.isGameOver) {
        return res;
    }

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->PushClipRect(vpMin, vpMax, true);

    if (state.attackFlashTimer > 0.0f) {
        const f32 alpha = std::clamp(state.attackFlashTimer * 3.0f, 0.0f, 1.0f);
        const f32 cx = (vpMin.x + vpMax.x) * 0.5f;
        const f32 cy = (vpMin.y + vpMax.y) * 0.5f;
        dl->AddCircle(ImVec2(cx, cy), 22.0f + (1.0f - alpha) * 28.0f, IM_COL32(255, 225, 95, static_cast<int>(alpha * 220)), 24, 3.0f);
    }

    if (state.isPaused || state.isGameOver) {
        dl->AddRectFilled(vpMin, vpMax, state.isGameOver ? IM_COL32(28, 6, 8, 175) : IM_COL32(8, 10, 14, 135));
    }

    const ImVec2 mouse = ImGui::GetMousePos();
    const bool clicked = interactiveButtons && ImGui::IsMouseClicked(ImGuiMouseButton_Left);

    for (const auto& w : state.activeHud.widgets) {
        if (!w.visible) continue;
        if (w.showOnlyWhenPaused && !state.isPaused) continue;
        if (w.binding == "PlayerHealth" && !hasPlayerHp) continue;
        if ((w.binding == "EnemyCount" || w.binding == "Objective") && !hasEnemies) continue;

        const ImVec2 p0 = ComputeAnchoredPos(w.anchor, w.offset, vpMin, vpMax);
        const ImVec2 p1(p0.x + w.size.x, p0.y + w.size.y);
        const ImU32 fgCol = ImGui::ColorConvertFloat4ToU32(ImVec4(w.color.x, w.color.y, w.color.z, w.color.w));
        const ImU32 bgCol = ImGui::ColorConvertFloat4ToU32(ImVec4(w.bgColor.x, w.bgColor.y, w.bgColor.z, w.bgColor.w));

        if (w.kind == WidgetKind::Panel) {
            dl->AddRectFilled(p0, p1, bgCol, 6.0f);
            dl->AddRect(p0, p1, IM_COL32(100, 118, 145, 160), 6.0f, 0, 1.2f);
        } else if (w.kind == WidgetKind::Text) {
            std::string label = w.text;
            if (w.binding == "Objective" && !state.objectiveText.empty()) {
                label = state.objectiveText;
            } else if (w.binding == "EnemyCount") {
                label = "Enemies: " + std::to_string(enemyCount);
            } else if (w.binding == "PlayerHealth") {
                char buf[48];
                std::snprintf(buf, sizeof(buf), "HP: %.0f / %.0f", playerHp, playerMaxHp);
                label = buf;
            }
            dl->AddText(p0, fgCol, label.c_str());
        } else if (w.kind == WidgetKind::ProgressBar) {
            const f32 frac = (w.binding == "PlayerHealth" && hasPlayerHp)
                ? std::clamp(playerHp / playerMaxHp, 0.0f, 1.0f) : 1.0f;
            dl->AddRectFilled(p0, p1, bgCol, 4.0f);
            if (frac > 0.001f) {
                dl->AddRectFilled(p0, ImVec2(p0.x + w.size.x * frac, p1.y), fgCol, 4.0f);
            }
            dl->AddRect(p0, p1, IM_COL32(220, 230, 245, 140), 4.0f, 0, 1.0f);
            char buf[64];
            if (w.binding == "PlayerHealth") std::snprintf(buf, sizeof(buf), "%s %.0f / %.0f", w.text.c_str(), playerHp, playerMaxHp);
            else std::snprintf(buf, sizeof(buf), "%s", w.text.c_str());
            const ImVec2 ts = ImGui::CalcTextSize(buf);
            dl->AddText(ImVec2(p0.x + (w.size.x - ts.x) * 0.5f, p0.y + (w.size.y - ts.y) * 0.5f), IM_COL32(255, 255, 255, 255), buf);
        } else if (w.kind == WidgetKind::Button) {
            const bool hov = interactiveButtons && mouse.x >= p0.x && mouse.x <= p1.x && mouse.y >= p0.y && mouse.y <= p1.y;
            const ImU32 fill = hov ? IM_COL32(72, 138, 198, 255) : bgCol;
            dl->AddRectFilled(p0, p1, fill, 5.0f);
            dl->AddRect(p0, p1, hov ? IM_COL32(255, 235, 140, 255) : IM_COL32(130, 165, 205, 190), 5.0f, 0, 1.4f);
            const ImVec2 ts = ImGui::CalcTextSize(w.text.c_str());
            dl->AddText(ImVec2(p0.x + (w.size.x - ts.x) * 0.5f, p0.y + (w.size.y - ts.y) * 0.5f), fgCol, w.text.c_str());
            if (hov && clicked && !w.action.empty()) {
                res.action = w.action;
                res.param  = w.actionParam;
            }
        }
    }

    if (state.isGameOver) {
        const f32 cx = (vpMin.x + vpMax.x) * 0.5f;
        const f32 cy = (vpMin.y + vpMax.y) * 0.5f;
        const ImVec2 p0(cx - 170.0f, cy - 125.0f);
        const ImVec2 p1(cx + 170.0f, cy + 125.0f);
        dl->AddRectFilled(p0, p1, IM_COL32(22, 14, 16, 240), 8.0f);
        dl->AddRect(p0, p1, IM_COL32(225, 65, 65, 230), 8.0f, 0, 2.0f);

        const char* title = "GAME OVER";
        const ImVec2 tsz = ImGui::CalcTextSize(title);
        dl->AddText(ImVec2(cx - tsz.x * 0.5f, p0.y + 22.0f), IM_COL32(255, 85, 85, 255), title);

        char statsBuf[96];
        std::snprintf(statsBuf, sizeof(statsBuf), "Level Reached: %u  |  Enemies Eliminated: %u", state.currentLevel, state.totalKills);
        const ImVec2 ssz = ImGui::CalcTextSize(statsBuf);
        dl->AddText(ImVec2(cx - ssz.x * 0.5f, p0.y + 56.0f), IM_COL32(235, 235, 240, 240), statsBuf);

        auto drawBtn = [&](const char* lbl, f32 yOff, ImU32 baseCol, const char* actName) {
            ImVec2 b0(cx - 115.0f, p0.y + yOff);
            ImVec2 b1(cx + 115.0f, p0.y + yOff + 38.0f);
            bool hov = interactiveButtons && mouse.x >= b0.x && mouse.x <= b1.x && mouse.y >= b0.y && mouse.y <= b1.y;
            dl->AddRectFilled(b0, b1, hov ? IM_COL32(85, 165, 235, 255) : baseCol, 5.0f);
            dl->AddRect(b0, b1, hov ? IM_COL32(255, 235, 140, 255) : IM_COL32(180, 195, 215, 180), 5.0f, 0, 1.5f);
            ImVec2 lsz = ImGui::CalcTextSize(lbl);
            dl->AddText(ImVec2(cx - lsz.x * 0.5f, b0.y + (38.0f - lsz.y) * 0.5f), IM_COL32(255, 255, 255, 255), lbl);
            if (hov && clicked) {
                res.action = actName;
            }
        };
        drawBtn("Reiniciar Partida", 104.0f, IM_COL32(42, 138, 78, 255), "RestartGame");
        drawBtn("Salir del Juego",   156.0f, IM_COL32(148, 45, 48, 255), "QuitGame");
    }

    if (state.toastTimer > 0.0f && !state.statusToast.empty()) {
        const ImVec2 ts = ImGui::CalcTextSize(state.statusToast.c_str());
        const f32 cx = (vpMin.x + vpMax.x) * 0.5f;
        const f32 ty = vpMax.y - 46.0f;
        dl->AddRectFilled(ImVec2(cx - ts.x * 0.5f - 12, ty - 6), ImVec2(cx + ts.x * 0.5f + 12, ty + ts.y + 6), IM_COL32(16, 22, 32, 225), 5.0f);
        dl->AddRect(ImVec2(cx - ts.x * 0.5f - 12, ty - 6), ImVec2(cx + ts.x * 0.5f + 12, ty + ts.y + 6), IM_COL32(90, 210, 150, 220), 5.0f);
        dl->AddText(ImVec2(cx - ts.x * 0.5f, ty), IM_COL32(235, 250, 240, 255), state.statusToast.c_str());
    }

    dl->PopClipRect();
    return res;
}

} // namespace StrataEngine::UI
