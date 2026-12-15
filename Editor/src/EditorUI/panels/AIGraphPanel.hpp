#pragma once

#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Core/Types.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "Gameplay/EnemyAISystem.hpp"
#include "Gameplay/NavMeshSystem.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>

namespace StrataEngine {

class AIGraphPanel {
public:
    void Render() noexcept {
        if (!ImGui::Begin("AI & NavMesh")) {
            ImGui::End();
            return;
        }

        const f32 leftW = 275.0f;
        if (ImGui::BeginChild("AINavMeshCol", ImVec2(leftW, 0.0f), true)) {
            DrawNavMeshControls();
        }
        ImGui::EndChild();

        ImGui::SameLine();

        if (ImGui::BeginChild("AIBehaviorCanvas", ImVec2(0.0f, 0.0f), true)) {
            DrawBehaviorTreeView();
        }
        ImGui::EndChild();

        ImGui::End();
    }

private:
    void SpawnEnemy(bool asSprite2D) {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;
        EditorContext::PushUndoSnapshot();
        auto e = reg->create();
        auto& tag = reg->emplace<TagComponent>(e);
        tag.name = asSprite2D ? "Enemy_HD2D" : "Enemy_AI";
        tag.tag  = "Enemy";
        auto& tr = reg->emplace<TransformComponent>(e);
        tr.position = Vec3(4.0f, 0.5f, -4.0f);
        reg->emplace<AIAgentComponent>(e);
        auto& hp = reg->emplace<HealthComponent>(e);
        hp.maxHealth      = 60.0f;
        hp.currentHealth  = 60.0f;
        hp.destroyOnDeath = true;
        if (asSprite2D) {
            auto& sp = reg->emplace<Sprite2DComponent>(e);
            sp.tint = Vec4(1.0f, 0.45f, 0.40f, 1.0f);
        } else {
            auto& mat = reg->emplace<MaterialComponent>(e);
            mat.albedo = Vec3(0.88f, 0.22f, 0.20f);
        }
        EditorContext::SetSelectedEntity(e);
        ConsolePanel::LogInfo("Enemigo IA spawneado: " + tag.name);
    }

    void DrawNavMeshControls() {
        auto& nav = Gameplay::NavMeshManager::Get().grid;
        auto& dbg = Gameplay::NavMeshDebugSettings::Get();

        ImGui::TextColored(ImVec4(0.40f, 0.90f, 1.0f, 1.0f), "1. NavMesh Baker (A* 3D)");
        ImGui::DragFloat3("Bounds Min", &nav.config.boundsMin.x, 0.5f, -500.0f, 500.0f);
        ImGui::DragFloat3("Bounds Max", &nav.config.boundsMax.x, 0.5f, -500.0f, 500.0f);
        StrataUI::SliderFloat("Cell Size (m)", &nav.config.cellSize, 0.25f, 3.0f, "%.2f");
        StrataUI::SliderFloat("Agent Radius (m)", &nav.config.agentRadius, 0.1f, 2.0f, "%.2f");
        StrataUI::SliderFloat("Step Height (m)", &nav.config.maxStepHeight, 0.1f, 2.5f, "%.2f");
        ImGui::DragFloat("Ground Y", &nav.config.groundY, 0.1f, -100.0f, 100.0f);

        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.52f, 0.36f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.65f, 0.46f, 1.0f));
        if (ImGui::Button("Bake NavMesh Now", ImVec2(-1.0f, 0.0f))) {
            nav.BakeFromRegistry(EditorContext::GetRegistry());
            dbg.showNavMesh = true;
            ConsolePanel::LogInfo("NavMesh horneado: " + std::to_string(nav.gridW) + "x" +
                std::to_string(nav.gridH) + " (" + std::to_string(nav.walkableCount) + " celdas caminables).");
        }
        ImGui::PopStyleColor(2);

        if (nav.IsBaked()) {
            ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.65f, 1.0f), "Grid: %ux%u | Walkable: %u",
                nav.gridW, nav.gridH, nav.walkableCount);
        } else {
            ImGui::TextDisabled("NavMesh sin hornear (usa ruta directa).");
        }

        if (ImGui::SmallButton("Save .snav")) {
            const std::string p = (Core::PathResolver::GetContentDir() / "Scenes" / "NavMesh.snav.json").string();
            if (nav.SaveToFile(p)) ConsolePanel::LogInfo("NavMesh guardado en " + p);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Load .snav")) {
            const std::string p = (Core::PathResolver::GetContentDir() / "Scenes" / "NavMesh.snav.json").string();
            if (nav.LoadFromFile(p)) ConsolePanel::LogInfo("NavMesh cargado desde " + p);
        }

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.98f, 0.80f, 0.35f, 1.0f), "2. Live AI Viewport Debugger");
        ImGui::Checkbox("Show NavMesh Grid", &dbg.showNavMesh);
        ImGui::Checkbox("Show Vision Cones", &dbg.showVisionCones);
        ImGui::Checkbox("Show A* Paths",     &dbg.showPaths);
        ImGui::Checkbox("Show State Labels", &dbg.showStateLabels);

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.50f, 1.0f), "3. Quick Spawn AI Enemies");
        if (ImGui::Button("+ Spawn Enemy (3D)", ImVec2(-1.0f, 0.0f)))    SpawnEnemy(false);
        if (ImGui::Button("+ Spawn Enemy (HD-2D)", ImVec2(-1.0f, 0.0f))) SpawnEnemy(true);
    }

    void DrawBehaviorTreeView() {
        auto* reg = EditorContext::GetRegistry();
        entt::entity sel = EditorContext::GetSelectedEntity();
        const AIAgentComponent* activeAi = (reg && sel != entt::null && reg->valid(sel))
            ? reg->try_get<AIAgentComponent>(sel) : nullptr;

        if (!activeAi && reg) {
            for (auto [e, ai] : reg->view<AIAgentComponent>().each()) {
                activeAi = &ai;
                sel = e;
                break;
            }
        }

        ImGui::TextColored(ImVec4(0.55f, 0.88f, 1.0f, 1.0f), "Behavior Tree & Blackboard Inspector");
        if (activeAi) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.45f, 0.98f, 0.55f, 1.0f), " | Active State: [%s] Alert: %.0f%% | Waypoints: %zu",
                Gameplay::EnemyAISystem::StateName(activeAi->state), activeAi->alertLevel * 100.0f, activeAi->currentPath.size());
        } else {
            ImGui::SameLine();
            ImGui::TextDisabled(" (Selecciona o spawnea un Enemigo IA para ver estado en vivo)");
        }
        ImGui::Separator();

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 avail  = ImGui::GetContentRegionAvail();
        dl->AddRectFilled(origin, ImVec2(origin.x + avail.x, origin.y + avail.y), IM_COL32(22, 24, 30, 255), 4.0f);

        const u32 st = activeAi ? activeAi->state : 99u;
        const f32 cx = origin.x + avail.x * 0.5f;
        const f32 y0 = origin.y + 24.0f;

        auto drawNode = [&](ImVec2 center, ImVec2 sz, const char* title, const char* sub, ImU32 hdrCol, bool active) {
            ImVec2 a(center.x - sz.x * 0.5f, center.y - sz.y * 0.5f);
            ImVec2 b(center.x + sz.x * 0.5f, center.y + sz.y * 0.5f);
            dl->AddRectFilled(a, b, IM_COL32(34, 38, 46, 255), 6.0f);
            dl->AddRectFilled(a, ImVec2(b.x, a.y + 22.0f), hdrCol, 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(a, b, active ? IM_COL32(85, 255, 130, 255) : IM_COL32(80, 90, 108, 220), 6.0f, 0, active ? 3.0f : 1.2f);
            dl->AddText(ImVec2(a.x + 8.0f, a.y + 4.0f), IM_COL32(255, 255, 255, 255), title);
            dl->AddText(ImVec2(a.x + 8.0f, a.y + 27.0f), IM_COL32(195, 205, 220, 230), sub);
        };
        auto wire = [&](ImVec2 p0, ImVec2 p1, bool active) {
            ImVec2 c0(p0.x, (p0.y + p1.y) * 0.5f);
            ImVec2 c1(p1.x, (p0.y + p1.y) * 0.5f);
            dl->AddBezierCubic(p0, c0, c1, p1, active ? IM_COL32(85, 255, 130, 255) : IM_COL32(120, 132, 152, 190), active ? 2.8f : 1.5f);
        };

        const ImVec2 rootP(cx, y0 + 26.0f);
        const ImVec2 selP(cx, y0 + 106.0f);
        const f32 span = std::min(avail.x * 0.22f, 175.0f);
        const ImVec2 b0(cx - span * 1.5f, y0 + 206.0f);
        const ImVec2 b1(cx - span * 0.5f, y0 + 206.0f);
        const ImVec2 b2(cx + span * 0.5f, y0 + 206.0f);
        const ImVec2 b3(cx + span * 1.5f, y0 + 206.0f);

        wire(ImVec2(rootP.x, rootP.y + 24), ImVec2(selP.x, selP.y - 24), activeAi != nullptr);
        wire(ImVec2(selP.x, selP.y + 24), ImVec2(b0.x, b0.y - 26), st == 4u);
        wire(ImVec2(selP.x, selP.y + 24), ImVec2(b1.x, b1.y - 26), st == 3u || st == 5u);
        wire(ImVec2(selP.x, selP.y + 24), ImVec2(b2.x, b2.y - 26), st == 2u);
        wire(ImVec2(selP.x, selP.y + 24), ImVec2(b3.x, b3.y - 26), st == 0u || st == 1u);

        drawNode(rootP, ImVec2(160, 48), "ROOT (AI Tick)",      "Perception: Sight + Ear", IM_COL32(70, 95, 145, 255), activeAi != nullptr);
        drawNode(selP,  ImVec2(180, 48), "Selector (Priority)", "Evaluates Left -> Right", IM_COL32(130, 85, 45, 255), activeAi != nullptr);
        drawNode(b0,    ImVec2(142, 54), "Attack Sequence",     "InRange -> DealDamage",   IM_COL32(165, 52, 52, 255), st == 4u);
        drawNode(b1,    ImVec2(142, 54), "Chase / Flee",        "NavMesh A* -> Target",    IM_COL32(165, 105, 40, 255), st == 3u || st == 5u);
        drawNode(b2,    ImVec2(142, 54), "Investigate",         "MoveTo LastKnownPos",     IM_COL32(135, 125, 45, 255), st == 2u);
        drawNode(b3,    ImVec2(142, 54), "Patrol / Guard",      "Random Waypoints + Wait", IM_COL32(45, 125, 85, 255), st == 0u || st == 1u);
    }
};

} // namespace StrataEngine
