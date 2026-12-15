#pragma once

#include <functional>
#include <string>

namespace StrataEngine {

// Routes Ctrl+Z / Ctrl+Y to the currently focused editor panel's own history stack.
// When Viewport / Scene Tree / Inspector is focused, routes to the active Scene history.
class EditorHistoryRouter {
public:
    struct ContextHandlers {
        std::string          name = "Scene";
        std::function<void()> undo;
        std::function<void()> redo;
        std::function<bool()> canUndo;
        std::function<bool()> canRedo;
    };

    static EditorHistoryRouter& Get() noexcept {
        static EditorHistoryRouter instance;
        return instance;
    }

    // Called by any panel when ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) is true.
    void SetActivePanel(std::string name,
                        std::function<void()> undo,
                        std::function<void()> redo,
                        std::function<bool()> canUndo,
                        std::function<bool()> canRedo) {
        active_.name    = std::move(name);
        active_.undo    = std::move(undo);
        active_.redo    = std::move(redo);
        active_.canUndo = std::move(canUndo);
        active_.canRedo = std::move(canRedo);
        isCustomPanel_  = true;
    }

    // Called when Viewport, Scene Tree, or Inspector gains focus.
    void SetSceneContextActive() noexcept {
        active_ = ContextHandlers{};
        isCustomPanel_ = false;
    }

    bool IsCustomPanelActive() const noexcept { return isCustomPanel_; }
    const std::string& GetActiveContextName() const noexcept { return active_.name; }

    bool CanUndo() const noexcept {
        return isCustomPanel_ && active_.canUndo ? active_.canUndo() : false;
    }

    bool CanRedo() const noexcept {
        return isCustomPanel_ && active_.canRedo ? active_.canRedo() : false;
    }

    bool TryUndo() {
        if (!isCustomPanel_ || !active_.undo) return false;
        if (active_.canUndo && !active_.canUndo()) return true; // Handled by panel (stack empty)
        active_.undo();
        return true;
    }

    bool TryRedo() {
        if (!isCustomPanel_ || !active_.redo) return false;
        if (active_.canRedo && !active_.canRedo()) return true;
        active_.redo();
        return true;
    }

private:
    ContextHandlers active_{};
    bool            isCustomPanel_ = false;
};

} // namespace StrataEngine
