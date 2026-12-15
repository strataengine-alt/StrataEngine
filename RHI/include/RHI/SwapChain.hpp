#pragma once

#include "Core/Types.hpp"
#include "RHI/Resources.hpp"

struct IDXGISwapChain4;
struct ID3D12Resource;
struct D3D12_CPU_DESCRIPTOR_HANDLE;

namespace StrataEngine::RHI {

class SwapChain {
public:
    static constexpr u32 BUFFER_COUNT = 2;

    SwapChain() = default;
    ~SwapChain();

    bool Initialize(void* hwnd, u32 width, u32 height, bool vsync = true);
    void Shutdown() noexcept;

    bool Resize(u32 width, u32 height);
    void Present() noexcept;

    ID3D12Resource* GetCurrentBackBuffer() const noexcept;
    D3D12_CPU_DESCRIPTOR_HANDLE GetCurrentRTV() const noexcept;
    u32 GetCurrentBackBufferIndex() const noexcept { return currentBackBuffer_; }

private:
    void CreateRenderTargetViews();
    void ReleaseBackBuffers() noexcept;

    IDXGISwapChain4* swapChain_ = nullptr;
    ID3D12Resource* backBuffers_[BUFFER_COUNT] = {};
    DescriptorHandle rtvHandles_[BUFFER_COUNT] = {};
    u32 currentBackBuffer_ = 0;
    u32 width_ = 0;
    u32 height_ = 0;
    bool vsync_ = true;
    bool allowTearing_ = false;
};

} // namespace StrataEngine::RHI
