#pragma once

#include "Core/Types.hpp"
#include <memory>
#include <string>

namespace StrataEngine::RHI { class SwapChain; }

namespace StrataEngine::Editor {

struct AppDesc {
    std::wstring title = L"Strata Engine Editor";
    u32 width = 1280;
    u32 height = 720;
    bool vsync = true;
};

class AppBase {
public:
    AppBase();
    virtual ~AppBase();

    bool Initialize(const AppDesc& desc);
    i32 Run() noexcept;
    void Shutdown() noexcept;

    long long HandleWindowMessage(void* hwnd, u32 msg, u64 wParam, i64 lParam) noexcept;

protected:
    virtual void OnUpdate() noexcept {}
    virtual void OnRender() noexcept;

private:
    void SetupImGuiStyle() noexcept;

    AppDesc desc_;
    void* hwnd_ = nullptr;
    bool isRunning_ = true;
    bool isMinimized_ = false;

    bool windowClassRegistered_ = false;
    bool imguiContextCreated_ = false;
    bool imguiWin32Init_ = false;
    bool imguiDx12Init_ = false;
    bool editorContextInit_ = false;

    std::unique_ptr<RHI::SwapChain> swapChain_;
};

} // namespace StrataEngine::Editor
