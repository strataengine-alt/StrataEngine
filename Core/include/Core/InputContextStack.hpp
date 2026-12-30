#pragma once

#include "Core/Types.hpp"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Core {

// -----------------------------------------------------------------------------
// Phase 4: Enhanced Input Context Stack (Priority-Based Input & UI Routing)
//   Higher-priority active contexts (e.g. UIMenu = 100) can automatically
//   consume lower-priority contexts (e.g. Gameplay = 10, Vehicle = 50) so
//   opening a pause/inventory menu routes input cleanly without hacks.
// -----------------------------------------------------------------------------
struct InputMappingContext {
    std::string name;
    i32         priority             = 10;
    bool        active               = true;
    bool        consumeLowerContexts = false;
};

class InputContextStack {
public:
    static InputContextStack& Get() noexcept {
        static InputContextStack s_inst;
        return s_inst;
    }

    void ResetToDefaults() {
        contexts_.clear();
        PushContext({ "Editor",   1,   true,  false });
        PushContext({ "Gameplay", 10,  false, false });
        PushContext({ "Vehicle",  50,  false, true  });
        PushContext({ "UIMenu",   100, false, true  });
    }

    void PushContext(const InputMappingContext& ctx) {
        for (auto& existing : contexts_) {
            if (existing.name == ctx.name) {
                existing = ctx;
                SortByPriority();
                return;
            }
        }
        contexts_.push_back(ctx);
        SortByPriority();
    }

    void SetContextActive(const std::string& name, bool active) noexcept {
        for (auto& c : contexts_) {
            if (c.name == name) {
                c.active = active;
                return;
            }
        }
    }

    bool IsContextActive(const std::string& name) const noexcept {
        for (const auto& c : contexts_) {
            if (c.name == name) return c.active;
        }
        return false;
    }

    // Returns true if the named context is active AND not blocked by a higher-priority consuming context
    bool IsContextAllowed(const std::string& name) const noexcept {
        if (contexts_.empty()) return true;
        for (const auto& c : contexts_) {
            if (!c.active) continue;
            if (c.name == name) return true;
            if (c.consumeLowerContexts) return false;
        }
        return false;
    }

    std::string TopActiveContextName() const {
        for (const auto& c : contexts_) {
            if (c.active) return c.name;
        }
        return "None";
    }

private:
    InputContextStack() { ResetToDefaults(); }

    void SortByPriority() {
        std::sort(contexts_.begin(), contexts_.end(), [](const InputMappingContext& a, const InputMappingContext& b) {
            return a.priority > b.priority; // Descending priority
        });
    }

    std::vector<InputMappingContext> contexts_;
};

} // namespace StrataEngine::Core
