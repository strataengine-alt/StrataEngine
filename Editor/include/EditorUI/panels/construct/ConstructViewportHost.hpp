#pragma once

#include "Core/Types.hpp"
#include "EditorUI/panels/ViewportPanel.hpp"
#include <entt/entt.hpp>

namespace StrataEngine::Construct {

class ConstructViewportHost {
public:
    static ConstructViewportHost& Get() noexcept {
        static ConstructViewportHost instance;
        return instance;
    }

    void MarkActive(ViewportPanel* vp, entt::registry* reg) noexcept {
        activeViewport_     = vp;
        activeRegistry_     = reg;
        activeThisFrame_    = (vp != nullptr && reg != nullptr);
        wasActiveLastFrame_ = activeThisFrame_;
    }

    void Unregister(ViewportPanel* vp) noexcept {
        if (activeViewport_ == vp) {
            activeViewport_     = nullptr;
            activeRegistry_     = nullptr;
            activeThisFrame_    = false;
            wasActiveLastFrame_ = false;
        }
    }

    void Update(f32 deltaTime) noexcept {
        if (activeViewport_ && wasActiveLastFrame_) {
            activeViewport_->UpdateCameraEmbedded(deltaTime);
            wasActiveLastFrame_ = false;
        }
    }

    void RenderScene() noexcept {
        if (activeViewport_ && activeRegistry_ && activeThisFrame_) {
            activeViewport_->RenderSceneToTexture(activeRegistry_);
        }
        activeThisFrame_ = false;
    }

    void Shutdown() noexcept {
        if (activeViewport_) {
            activeViewport_->Shutdown();
        }
        activeViewport_     = nullptr;
        activeRegistry_     = nullptr;
        activeThisFrame_    = false;
        wasActiveLastFrame_ = false;
    }

private:
    ConstructViewportHost() = default;

    ViewportPanel*  activeViewport_     = nullptr;
    entt::registry* activeRegistry_     = nullptr;
    bool            activeThisFrame_    = false;
    bool            wasActiveLastFrame_ = false;
};

} // namespace StrataEngine::Construct
