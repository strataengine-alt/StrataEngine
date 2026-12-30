#pragma once

#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace StrataEngine::EditorDetail {

class IEditorPanel {
public:
    virtual ~IEditorPanel() = default;
    virtual void Render() noexcept = 0;
};

template <typename TPanel>
class PanelAdapter final : public IEditorPanel {
public:
    template <typename... Args>
    explicit PanelAdapter(Args&&... args) : panel_(std::forward<Args>(args)...) {}

    void Render() noexcept override {
        panel_.Render();
    }

    TPanel& Get() noexcept { return panel_; }

private:
    TPanel panel_;
};

struct PanelWindowState {
    std::string id;
    std::string menuLabel;
    bool        visible   = true;
    bool        minimized = false;
};

class PanelRegistry {
public:
    struct Entry {
        PanelWindowState              state;
        std::unique_ptr<IEditorPanel> panel;
        std::function<void()>         customRender;
        bool                          isCore           = false;
        ImGuiID                       savedDockId      = 0;
        ImVec2                        savedPos         = ImVec2(120.0f, 120.0f);
        ImVec2                        savedSize        = ImVec2(640.0f, 420.0f);
        bool                          hasSavedGeometry = false;
        bool                          pendingRestore   = false;
    };

    template <typename TPanel, typename... Args>
    TPanel* Register(std::string menuLabel, bool initiallyVisible = true, Args&&... args) {
        auto adapter = std::make_unique<PanelAdapter<TPanel>>(std::forward<Args>(args)...);
        TPanel* rawPtr = &adapter->Get();
        Entry e{};
        e.state.id        = menuLabel;
        e.state.menuLabel = std::move(menuLabel);
        e.state.visible   = initiallyVisible;
        e.state.minimized = false;
        e.panel           = std::move(adapter);
        e.isCore          = false;
        entries_.push_back(std::move(e));
        return rawPtr;
    }

    void RegisterCore(std::string windowId, std::string menuLabel, std::function<void()> renderFn, bool initiallyVisible = true) {
        Entry e{};
        e.state.id        = std::move(windowId);
        e.state.menuLabel = std::move(menuLabel);
        e.state.visible   = initiallyVisible;
        e.state.minimized = false;
        e.customRender    = std::move(renderFn);
        e.isCore          = true;
        entries_.push_back(std::move(e));
    }

    void SetActivePanel(const std::string& id) noexcept {
        if (!id.empty()) activePanelId_ = id;
    }

    const std::string& GetActivePanelId() const noexcept { return activePanelId_; }
    const std::string& GetMaximizedPanelId() const noexcept { return maximizedPanelId_; }
    bool HasMaximizedPanel() const noexcept { return !maximizedPanelId_.empty(); }
    const std::vector<Entry>& Entries() const noexcept { return entries_; }

    bool IsPanelOpen(const std::string& id) const noexcept {
        for (const auto& e : entries_) {
            if (e.state.id == id) return e.state.visible && !e.state.minimized;
        }
        return false;
    }

    void ApplyCleanLevelEditorLayout() noexcept {
        maximizedPanelId_.clear();
        for (auto& e : entries_) {
            const bool keepOpen = e.isCore || (e.state.id == "Sky & Streaming");
            e.state.visible   = keepOpen;
            e.state.minimized = false;
        }
    }

    void ToggleMaximize(const std::string& id) noexcept {
        if (id.empty()) return;
        Entry* target = FindEntry(id);
        if (!target) return;

        if (maximizedPanelId_ == id) {
            maximizedPanelId_.clear();
            target->pendingRestore = true;
        } else {
            if (!maximizedPanelId_.empty()) {
                if (Entry* prev = FindEntry(maximizedPanelId_)) {
                    prev->pendingRestore = true;
                }
            }
            if (ImGuiWindow* win = ImGui::FindWindowByName(target->state.id.c_str())) {
#ifdef IMGUI_HAS_DOCK
                target->savedDockId = win->DockId;
#endif
                target->savedPos         = win->Pos;
                target->savedSize        = win->Size;
                target->hasSavedGeometry = true;
            }
            target->state.visible   = true;
            target->state.minimized = false;
            target->pendingRestore  = false;
            maximizedPanelId_       = id;
            activePanelId_          = id;
        }
    }

    void MinimizePanel(const std::string& id) noexcept {
        if (auto* e = FindEntry(id)) {
            e->state.minimized = true;
            if (maximizedPanelId_ == id) {
                maximizedPanelId_.clear();
                e->pendingRestore = true;
            }
        }
    }

    void ClosePanel(const std::string& id) noexcept {
        if (auto* e = FindEntry(id)) {
            e->state.visible   = false;
            e->state.minimized = false;
            if (maximizedPanelId_ == id) {
                maximizedPanelId_.clear();
                e->pendingRestore = true;
            }
        }
    }

    void RestorePanel(const std::string& id) noexcept {
        if (auto* e = FindEntry(id)) {
            e->state.visible   = true;
            e->state.minimized = false;
            activePanelId_     = id;
        }
    }

    void RestoreAll() noexcept {
        if (!maximizedPanelId_.empty()) {
            if (Entry* prev = FindEntry(maximizedPanelId_)) {
                prev->pendingRestore = true;
            }
            maximizedPanelId_.clear();
        }
        for (auto& e : entries_) {
            e.state.visible   = true;
            e.state.minimized = false;
        }
    }

    void HandleGlobalShortcuts() noexcept {
        ImGuiIO& io = ImGui::GetIO();
        if (io.WantTextInput) return;

        // Shift + Space: Maximize / Restore active panel
        if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
            if (!maximizedPanelId_.empty()) {
                ToggleMaximize(maximizedPanelId_);
            } else if (!activePanelId_.empty()) {
                ToggleMaximize(activePanelId_);
            }
        }
        // Escape: Exit maximize mode
        if (!maximizedPanelId_.empty() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ToggleMaximize(maximizedPanelId_);
        }
    }

    void RenderWindowMenuItems() noexcept {
        if (ImGui::MenuItem("Clean Level Editor Layout (Focus Viewport)")) {
            ApplyCleanLevelEditorLayout();
        }
        if (ImGui::MenuItem("Show All Panels & Restore Layout")) {
            RestoreAll();
        }
        if (HasMaximizedPanel()) {
            if (ImGui::MenuItem("Exit Maximize Mode", "Shift+Space")) {
                ToggleMaximize(maximizedPanelId_);
            }
        }
        ImGui::Separator();
        ImGui::TextDisabled("Core Panels");
        for (auto& entry : entries_) {
            if (!entry.isCore) continue;
            bool open = entry.state.visible && !entry.state.minimized;
            if (ImGui::MenuItem(entry.state.menuLabel.c_str(), nullptr, open)) {
                if (open) {
                    ClosePanel(entry.state.id);
                } else {
                    RestorePanel(entry.state.id);
                }
            }
        }
        ImGui::Separator();
        ImGui::TextDisabled("Tool Panels");
        for (auto& entry : entries_) {
            if (entry.isCore) continue;
            bool open = entry.state.visible && !entry.state.minimized;
            if (ImGui::MenuItem(entry.state.menuLabel.c_str(), nullptr, open)) {
                if (open) {
                    ClosePanel(entry.state.id);
                } else {
                    RestorePanel(entry.state.id);
                }
            }
        }
    }

    // Only shows restore chips in the main menu bar when a panel is minimized
    void RenderMainMenuWindowControls() noexcept {
        bool anyMinimized = false;
        for (const auto& e : entries_) {
            if (e.state.visible && e.state.minimized) {
                if (!anyMinimized) {
                    ImGui::Separator();
                    ImGui::TextDisabled("Minimized:");
                    anyMinimized = true;
                }
                ImGui::SameLine();
                std::string btn = e.state.menuLabel + "##RestoreMin_" + e.state.id;
                if (ImGui::SmallButton(btn.c_str())) {
                    RestorePanel(e.state.id);
                }
            }
        }
    }

    void RenderVisiblePanels() noexcept {
        HandleGlobalShortcuts();
        UpdateActivePanelFromFocus();

        const ImGuiViewport* mainVp = ImGui::GetMainViewport();

        for (auto& entry : entries_) {
            if (!entry.state.visible || entry.state.minimized) continue;

            const bool isMaximized = (!maximizedPanelId_.empty() && maximizedPanelId_ == entry.state.id);
            if (!maximizedPanelId_.empty() && !isMaximized) {
                continue;
            }

            if (isMaximized && mainVp) {
#ifdef IMGUI_HAS_DOCK
                ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
#endif
                ImGui::SetNextWindowPos(ImVec2(mainVp->WorkPos.x, mainVp->WorkPos.y), ImGuiCond_Always);
                ImGui::SetNextWindowSize(ImVec2(mainVp->WorkSize.x, std::max(100.0f, mainVp->WorkSize.y)), ImGuiCond_Always);
            } else if (entry.pendingRestore) {
#ifdef IMGUI_HAS_DOCK
                if (entry.savedDockId != 0) {
                    ImGui::SetNextWindowDockID(entry.savedDockId, ImGuiCond_Always);
                } else if (entry.hasSavedGeometry) {
                    ImGui::SetNextWindowPos(entry.savedPos, ImGuiCond_Always);
                    ImGui::SetNextWindowSize(entry.savedSize, ImGuiCond_Always);
                }
#else
                if (entry.hasSavedGeometry) {
                    ImGui::SetNextWindowPos(entry.savedPos, ImGuiCond_Always);
                    ImGui::SetNextWindowSize(entry.savedSize, ImGuiCond_Always);
                }
#endif
                entry.pendingRestore = false;
            }

            if (entry.customRender) {
                entry.customRender();
            } else if (entry.panel) {
                entry.panel->Render();
            }
        }

        RenderPerPanelCornerControls();
    }

    void Clear() noexcept {
        entries_.clear();
        activePanelId_.clear();
        maximizedPanelId_.clear();
    }

private:
    void UpdateActivePanelFromFocus() noexcept {
        ImGuiContext* ctx = ImGui::GetCurrentContext();
        if (!ctx || !ctx->NavWindow) return;

        ImGuiWindow* root = ctx->NavWindow->RootWindow ? ctx->NavWindow->RootWindow : ctx->NavWindow;
        if (!root || !root->Name) return;

        const std::string rootName(root->Name);
        if (rootName.rfind("##MainMenuBar", 0) == 0 || rootName.rfind("##PanelCtrl_", 0) == 0) {
            return;
        }

        for (const auto& entry : entries_) {
            if (rootName == entry.state.id || rootName.rfind(entry.state.id, 0) == 0) {
                activePanelId_ = entry.state.id;
                return;
            }
        }
    }

    static bool DrawWinControlButton(const char* id, ImVec2 size, int kind, bool isFloating, bool isMaximized) noexcept {
        // kind: 0 = Minimize, 1 = Maximize/Restore, 2 = Close
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 p1(p0.x + size.x, p0.y + size.y);

        const bool clicked = ImGui::InvisibleButton(id, size);
        const bool hovered = ImGui::IsItemHovered();
        const bool held    = ImGui::IsItemActive();

        ImDrawList* dl = ImGui::GetWindowDrawList();

        // Background fill (Windows 10/11 style)
        ImU32 bgCol = 0;
        if (kind == 2) {
            if (held)           bgCol = IM_COL32(190, 20, 35, 255);
            else if (hovered)   bgCol = IM_COL32(232, 17, 35, 255);
            else if (isFloating) bgCol = IM_COL32(215, 28, 42, 235);
        } else {
            if (held)           bgCol = IM_COL32(255, 255, 255, 60);
            else if (hovered)   bgCol = IM_COL32(255, 255, 255, 36);
        }

        if (bgCol != 0) {
            dl->AddRectFilled(p0, p1, bgCol, 0.0f);
        }

        const ImU32 iconCol = (kind == 2 && (hovered || held || isFloating))
            ? IM_COL32(255, 255, 255, 255)
            : IM_COL32(225, 232, 242, 240);

        const float cx = std::floor(p0.x + size.x * 0.5f);
        const float cy = std::floor(p0.y + size.y * 0.5f);

        if (kind == 0) {
            // Minimize: crisp horizontal bar
            dl->AddLine(ImVec2(cx - 4.5f, cy + 2.0f), ImVec2(cx + 4.5f, cy + 2.0f), iconCol, 1.2f);
        } else if (kind == 1) {
            if (isMaximized) {
                // Restore: two overlapping squares
                dl->AddRect(ImVec2(cx - 4.5f, cy - 2.5f), ImVec2(cx + 2.5f, cy + 4.5f), iconCol, 0.0f, 0, 1.15f);
                dl->AddLine(ImVec2(cx - 2.5f, cy - 4.5f), ImVec2(cx + 4.5f, cy - 4.5f), iconCol, 1.15f);
                dl->AddLine(ImVec2(cx + 4.5f, cy - 4.5f), ImVec2(cx + 4.5f, cy + 2.5f), iconCol, 1.15f);
            } else {
                // Maximize: crisp square
                dl->AddRect(ImVec2(cx - 4.5f, cy - 4.5f), ImVec2(cx + 4.5f, cy + 4.5f), iconCol, 0.0f, 0, 1.15f);
            }
        } else {
            // Close: crisp X
            dl->AddLine(ImVec2(cx - 4.0f, cy - 4.0f), ImVec2(cx + 4.0f, cy + 4.0f), iconCol, 1.3f);
            dl->AddLine(ImVec2(cx + 4.0f, cy - 4.0f), ImVec2(cx - 4.0f, cy + 4.0f), iconCol, 1.3f);
        }

        return clicked;
    }

    void RenderPerPanelCornerControls() noexcept {
        ImGuiWindowFlags ctrlFlags =
            ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse |
            ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoFocusOnAppearing |
            ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoNav |
            ImGuiWindowFlags_NoBackground;
#ifdef IMGUI_HAS_DOCK
        ctrlFlags |= ImGuiWindowFlags_NoDocking;
#endif

        std::string pendingMin;
        std::string pendingMax;
        std::string pendingClose;

        for (const auto& entry : entries_) {
            if (!entry.state.visible || entry.state.minimized) continue;
            if (!maximizedPanelId_.empty() && maximizedPanelId_ != entry.state.id) continue;

            ImGuiWindow* win = ImGui::FindWindowByName(entry.state.id.c_str());
            if (!win || win->Hidden || win->Collapsed || !win->WasActive) continue;
            if (win->Size.x < 120.0f || win->Size.y < 40.0f) continue;

            bool isFloating = true;
#ifdef IMGUI_HAS_DOCK
            isFloating = !win->DockIsActive;
#endif

            const float titleH = std::max(18.0f, win->TitleBarHeight);
            const float btnW   = isFloating ? 28.0f : 22.0f;
            const float btnH   = isFloating ? titleH : std::max(16.0f, titleH - 2.0f);
            const ImVec2 ctrlSize(btnW * 3.0f, btnH);
            const ImVec2 ctrlPos(
                win->Pos.x + win->Size.x - ctrlSize.x - (isFloating ? 0.0f : 2.0f),
                win->Pos.y + (isFloating ? 0.0f : 1.0f)
            );

            ImGui::SetNextWindowPos(ctrlPos, ImGuiCond_Always);
            ImGui::SetNextWindowSize(ctrlSize, ImGuiCond_Always);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0.0f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));

            const std::string overlayId = "##PanelCtrl_" + entry.state.id;
            if (ImGui::Begin(overlayId.c_str(), nullptr, ctrlFlags)) {
                // Keep floating window controls above their parent floating window
                if (isFloating) {
                    if (ImGuiWindow* ctrlWin = ImGui::GetCurrentWindow()) {
                        ImGui::BringWindowToDisplayFront(ctrlWin);
                    }
                }

                const bool isMax = (maximizedPanelId_ == entry.state.id);
                if (DrawWinControlButton("##Min", ImVec2(btnW, btnH), 0, isFloating, isMax)) {
                    pendingMin = entry.state.id;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Minimize");

                ImGui::SameLine(0.0f, 0.0f);
                if (DrawWinControlButton("##Max", ImVec2(btnW, btnH), 1, isFloating, isMax)) {
                    pendingMax = entry.state.id;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip(isMax ? "Restore (Shift+Space)" : "Maximize (Shift+Space)");

                ImGui::SameLine(0.0f, 0.0f);
                if (DrawWinControlButton("##Close", ImVec2(btnW, btnH), 2, isFloating, isMax)) {
                    pendingClose = entry.state.id;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Close");
            }
            ImGui::End();

            ImGui::PopStyleVar(3);
        }

        if (!pendingMin.empty())   MinimizePanel(pendingMin);
        if (!pendingMax.empty())   ToggleMaximize(pendingMax);
        if (!pendingClose.empty()) ClosePanel(pendingClose);
    }

    Entry* FindEntry(const std::string& id) noexcept {
        for (auto& e : entries_) {
            if (e.state.id == id) return &e;
        }
        return nullptr;
    }

    std::vector<Entry> entries_;
    std::string        activePanelId_ = "Viewport";
    std::string        maximizedPanelId_;
};

} // namespace StrataEngine::EditorDetail
