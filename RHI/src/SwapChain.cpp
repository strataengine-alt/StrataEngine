#include "RHI/SwapChain.hpp"
#include "RHI/Device.hpp"
#include "Core/StrataCompat.hpp"
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>

namespace StrataEngine::RHI {

SwapChain::~SwapChain() { Shutdown(); }

bool SwapChain::Initialize(void* hwnd, u32 width, u32 height, bool vsync) {
    if (!hwnd || width == 0 || height == 0) return false;
    auto& gpu = GpuDevice::Get();
    if (!gpu.GetDevice() || !gpu.GetCommandQueue()) return false;

    width_ = width;
    height_ = height;
    vsync_ = vsync;

    UINT dxgiFlags = 0;
#if STRATA_DEBUG
    dxgiFlags |= DXGI_CREATE_FACTORY_DEBUG;
#endif

    IDXGIFactory4* factory = nullptr;
    if (FAILED(CreateDXGIFactory2(dxgiFlags, IID_PPV_ARGS(&factory)))) return false;

    allowTearing_ = false;
    IDXGIFactory5* factory5 = nullptr;
    if (SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&factory5))) && factory5) {
        BOOL tearingSupport = FALSE;
        if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearingSupport, sizeof(tearingSupport)))) {
            allowTearing_ = (tearingSupport == TRUE);
        }
        factory5->Release();
    }

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = BUFFER_COUNT;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.Flags = allowTearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;

    IDXGISwapChain1* sc1 = nullptr;
    HRESULT hr = factory->CreateSwapChainForHwnd(
        gpu.GetCommandQueue(),
        static_cast<HWND>(hwnd),
        &desc,
        nullptr,
        nullptr,
        &sc1
    );
    factory->MakeWindowAssociation(static_cast<HWND>(hwnd), DXGI_MWA_NO_ALT_ENTER);
    factory->Release();
    if (FAILED(hr)) return false;

    hr = sc1->QueryInterface(IID_PPV_ARGS(&swapChain_));
    sc1->Release();
    if (FAILED(hr)) return false;

    for (u32 i = 0; i < BUFFER_COUNT; ++i) {
        rtvHandles_[i] = gpu.AllocateRtv();
        if (!rtvHandles_[i].Valid()) {
            Shutdown();
            return false;
        }
    }

    CreateRenderTargetViews();
    currentBackBuffer_ = swapChain_->GetCurrentBackBufferIndex();
    return true;
}

void SwapChain::Shutdown() noexcept {
    auto& gpu = GpuDevice::Get();
    gpu.WaitForGPU();
    ReleaseBackBuffers();
    for (u32 i = 0; i < BUFFER_COUNT; ++i) {
        if (rtvHandles_[i].Valid()) {
            gpu.FreeRtv(rtvHandles_[i].cpuPtr);
            rtvHandles_[i] = {};
        }
    }
    if (swapChain_) {
        swapChain_->Release();
        swapChain_ = nullptr;
    }
    allowTearing_ = false;
}

void SwapChain::CreateRenderTargetViews() {
    auto* device = GpuDevice::Get().GetDevice();
    for (u32 i = 0; i < BUFFER_COUNT; ++i) {
        if (SUCCEEDED(swapChain_->GetBuffer(i, IID_PPV_ARGS(&backBuffers_[i])))) {
            D3D12_CPU_DESCRIPTOR_HANDLE rtv{ static_cast<SIZE_T>(rtvHandles_[i].cpuPtr) };
            device->CreateRenderTargetView(backBuffers_[i], nullptr, rtv);
        }
    }
}

void SwapChain::ReleaseBackBuffers() noexcept {
    for (u32 i = 0; i < BUFFER_COUNT; ++i) {
        if (backBuffers_[i]) {
            backBuffers_[i]->Release();
            backBuffers_[i] = nullptr;
        }
    }
}

bool SwapChain::Resize(u32 width, u32 height) {
    if (!swapChain_ || width == 0 || height == 0) return false;
    GpuDevice::Get().WaitForGPU();
    ReleaseBackBuffers();

    const UINT flags = allowTearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;
    HRESULT hr = swapChain_->ResizeBuffers(BUFFER_COUNT, width, height, DXGI_FORMAT_R8G8B8A8_UNORM, flags);
    if (FAILED(hr)) return false;

    width_ = width;
    height_ = height;
    CreateRenderTargetViews();
    currentBackBuffer_ = swapChain_->GetCurrentBackBufferIndex();
    return true;
}

void SwapChain::Present() noexcept {
    if (!swapChain_) return;
    const UINT syncInterval = vsync_ ? 1u : 0u;
    const UINT presentFlags = (!vsync_ && allowTearing_) ? DXGI_PRESENT_ALLOW_TEARING : 0u;
    swapChain_->Present(syncInterval, presentFlags);
    currentBackBuffer_ = swapChain_->GetCurrentBackBufferIndex();
}

ID3D12Resource* SwapChain::GetCurrentBackBuffer() const noexcept {
    return backBuffers_[currentBackBuffer_];
}

D3D12_CPU_DESCRIPTOR_HANDLE SwapChain::GetCurrentRTV() const noexcept {
    return D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(rtvHandles_[currentBackBuffer_].cpuPtr) };
}

} // namespace StrataEngine::RHI
