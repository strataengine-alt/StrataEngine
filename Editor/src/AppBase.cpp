#include "Editor/AppBase.hpp"
#include "Assets/StaticMeshCache.hpp"
#include "Editor/EditorContext.hpp"
#include "Editor/StrataMcpBridge.hpp"
#include "EditorUI/panels/ViewportPanel.hpp"
#include "EditorUI/panels/construct/ConstructViewportHost.hpp"
#include "EditorUI/panels/material/MaterialPsoCache.hpp"
#include "Core/Input.hpp"
#include "Core/JobSystem.hpp"
#include "RHI/Device.hpp"
#include "RHI/SwapChain.hpp"
#include "RHI/TextureLoader.hpp"
#include "Renderer/Baking/StrataBake.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <imgui.h>
#include <imgui_impl_dx12.h>
#include <imgui_impl_win32.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace StrataEngine::Editor {

namespace {

LRESULT CALLBACK StrataEditorWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }

    auto* app = reinterpret_cast<AppBase*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (app) {
        return static_cast<LRESULT>(app->HandleWindowMessage(hwnd, msg, static_cast<u64>(wParam), static_cast<i64>(lParam)));
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

#if IMGUI_VERSION_NUM >= 19140
void ImGuiSrvAlloc(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* outCpu, D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
    auto slot = RHI::GpuDevice::Get().AllocateCbvSrvUav();
    outCpu->ptr = static_cast<SIZE_T>(slot.cpuPtr);
    outGpu->ptr = slot.gpuPtr;
}

void ImGuiSrvFree(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
    RHI::GpuDevice::Get().FreeCbvSrvUav(static_cast<u64>(cpu.ptr));
}
#endif

} // namespace

AppBase::AppBase() = default;
AppBase::~AppBase() { Shutdown(); }

bool AppBase::Initialize(const AppDesc& desc) {
    desc_ = desc;

    JobSystem::Init();
    Input::Initialize();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = StrataEditorWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    HICON appIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(101));
    wc.hIcon   = appIcon ? appIcon : LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = appIcon ? appIcon : LoadIconW(nullptr, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"StrataEditorWindow";
    if (!RegisterClassExW(&wc)) {
        Shutdown();
        return false;
    }
    windowClassRegistered_ = true;

    const DWORD style = WS_OVERLAPPEDWINDOW;
    RECT rect = { 0, 0, static_cast<LONG>(desc.width), static_cast<LONG>(desc.height) };
    AdjustWindowRect(&rect, style, FALSE);

    HWND hwnd = CreateWindowExW(
        0, L"StrataEditorWindow", desc.title.c_str(), style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rect.right - rect.left, rect.bottom - rect.top,
        nullptr, nullptr, GetModuleHandleW(nullptr), this
    );
    if (!hwnd) {
        Shutdown();
        return false;
    }
    hwnd_ = hwnd;

    auto& device = RHI::GpuDevice::Get();
    if (!device.Initialize()) {
        Shutdown();
        return false;
    }

    swapChain_ = std::make_unique<RHI::SwapChain>();
    if (!swapChain_->Initialize(hwnd_, desc.width, desc.height, desc.vsync)) {
        Shutdown();
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    imguiContextCreated_ = true;

    ImGuiIO& io = ImGui::GetIO();
#ifdef IMGUI_HAS_DOCK
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
#else
    (void)io;
#endif

    SetupImGuiStyle();

    if (!ImGui_ImplWin32_Init(hwnd)) {
        Shutdown();
        return false;
    }
    imguiWin32Init_ = true;

#if IMGUI_VERSION_NUM >= 19140
    ImGui_ImplDX12_InitInfo initInfo{};
    initInfo.Device = device.GetDevice();
#if IMGUI_VERSION_NUM >= 19160
    initInfo.CommandQueue = device.GetCommandQueue();
#endif
    initInfo.NumFramesInFlight = static_cast<int>(RHI::GpuDevice::FRAME_COUNT);
    initInfo.RTVFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    initInfo.DSVFormat = DXGI_FORMAT_UNKNOWN;
    initInfo.SrvDescriptorHeap = device.GetCbvSrvUavHeap();
    initInfo.SrvDescriptorAllocFn = ImGuiSrvAlloc;
    initInfo.SrvDescriptorFreeFn = ImGuiSrvFree;
    if (!ImGui_ImplDX12_Init(&initInfo)) {
        Shutdown();
        return false;
    }
#else
    if (!ImGui_ImplDX12_Init(
        device.GetDevice(),
        static_cast<int>(RHI::GpuDevice::FRAME_COUNT),
        DXGI_FORMAT_R8G8B8A8_UNORM,
        device.GetCbvSrvUavHeap(),
        device.GetCbvSrvUavHeap()->GetCPUDescriptorHandleForHeapStart(),
        device.GetCbvSrvUavHeap()->GetGPUDescriptorHandleForHeapStart()
    )) {
        Shutdown();
        return false;
    }
#endif
    imguiDx12Init_ = true;

    EditorContext::Initialize(hwnd_);
    editorContextInit_ = true;
    StrataMcpBridge::Get().Start();

    if (auto* vp = EditorContext::GetViewportPanel()) {
        vp->Initialize(1280, 720);
    }

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);
    return true;
}

i32 AppBase::Run() noexcept {
    MSG msg{};
    while (isRunning_) {
        Input::BeginFrame();

        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                isRunning_ = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        if (!isRunning_) break;

        if (isMinimized_) {
            Sleep(16);
            Input::EndFrame();
            continue;
        }

        ImGui_ImplDX12_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        f32 dt = ImGui::GetIO().DeltaTime;
        if (dt <= 0.0f || dt > 0.1f) dt = 1.0f / 60.0f;

        if (auto* vp = EditorContext::GetViewportPanel()) {
            vp->UpdateCamera(dt);
        }
        Construct::ConstructViewportHost::Get().Update(dt);

        EditorContext::Render();
        OnUpdate();
        OnRender();

        Input::EndFrame();
    }
    return static_cast<i32>(msg.wParam);
}

void AppBase::OnRender() noexcept {
    auto& device = RHI::GpuDevice::Get();
    if (!swapChain_ || !device.GetCommandList()) return;

    ID3D12Resource* backBuffer = swapChain_->GetCurrentBackBuffer();
    if (!backBuffer) return;

    ImGui::Render();

    // Drain any AI-First MCP requests on the Main Thread BEFORE texture pre-upload & BeginFrame()
    StrataMcpBridge::Get().ProcessPendingOnMainThread(hwnd_);

    // Pre-upload any newly referenced Sprite2D / Material textures BEFORE BeginFrame()
    // so DX12 never executes an upload command list + WaitForGPU() while the frame command list is open!
    if (auto* reg = EditorContext::GetRegistry()) {
        auto& tl = RHI::TextureLoader::Get();
        for (auto [e, sp] : reg->view<Sprite2DComponent>().each()) {
            if (!sp.texturePath.empty() && !tl.IsCached(sp.texturePath)) {
                tl.GetOrLoadSrv(sp.texturePath, false);
            }
        }
        for (auto [e, mat] : reg->view<MaterialComponent>().each()) {
            if (!mat.albedoMapPath.empty() && !tl.IsCached(mat.albedoMapPath)) tl.GetOrLoadSrv(mat.albedoMapPath, false);
            if (!mat.normalMapPath.empty() && !tl.IsCached(mat.normalMapPath)) tl.GetOrLoadSrv(mat.normalMapPath, true);
            if (!mat.metallicRoughnessMapPath.empty() && !tl.IsCached(mat.metallicRoughnessMapPath)) tl.GetOrLoadSrv(mat.metallicRoughnessMapPath, false);
        }
    }

    // Pre-upload Editor viewport icons (Camera, Point/Spot/Directional Lights) once before BeginFrame()
    {
        static bool s_editorIconsWarmed = false;
        if (!s_editorIconsWarmed) {
            s_editorIconsWarmed = true;
            auto& tl = RHI::TextureLoader::Get();
            const std::string ib = (Core::PathResolver::GetEngineRoot() / "Content" / "EditorIcons").generic_string();
            (void)tl.GetOrLoadSrv(ib + "/icon_camera.png", false);
            (void)tl.GetOrLoadSrv(ib + "/icon_point_light.png", false);
            (void)tl.GetOrLoadSrv(ib + "/icon_spot_light.png", false);
            (void)tl.GetOrLoadSrv(ib + "/icon_directional_light.png", false);
        }
    }

    device.BeginFrame();
    ID3D12GraphicsCommandList* cmd = device.GetCommandList();

    // 1. Render main 3D Viewport
    if (auto* vp = EditorContext::GetViewportPanel()) {
        vp->RenderSceneToTexture(EditorContext::GetRegistry());
    }

    // 2. Render Construct Editor 3D Viewport (same DX12 PBR pipeline, isolated registry)
    Construct::ConstructViewportHost::Get().RenderScene();

    // 3. Render Dear ImGui to BackBuffer
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = swapChain_->GetCurrentRTV();

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = backBuffer;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmd->ResourceBarrier(1, &barrier);

    const f32 clearColor[] = { 0.10f, 0.10f, 0.14f, 1.0f };
    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    cmd->ClearRenderTargetView(rtv, clearColor, 0, nullptr);

    ID3D12DescriptorHeap* heaps[] = { device.GetCbvSrvUavHeap() };
    cmd->SetDescriptorHeaps(1, heaps);

    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), cmd);

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    cmd->ResourceBarrier(1, &barrier);

    device.EndFrame();
    swapChain_->Present();
}

void AppBase::Shutdown() noexcept {
    StrataMcpBridge::Get().Stop();
    RHI::GpuDevice::Get().WaitForGPU();

    if (editorContextInit_) {
        Construct::ConstructViewportHost::Get().Shutdown();
        if (auto* vp = EditorContext::GetViewportPanel()) {
            vp->Shutdown();
        }
        EditorContext::Shutdown();
        editorContextInit_ = false;
    }

    // Explicit teardown of global GPU caches before destroying GpuDevice (prevents static destruction UB)
    Assets::StaticMeshCache::Get().Clear();
    Renderer::StrataBakeSystem::Get().ReleaseGpuResources();
    MaterialGraph::MaterialPsoCache::Get().Shutdown();
    RHI::TextureLoader::Get().Shutdown();
    RHI::GpuDevice::Get().WaitForGPU();
    if (imguiDx12Init_) {
        ImGui_ImplDX12_Shutdown();
        imguiDx12Init_ = false;
    }
    if (imguiWin32Init_) {
        ImGui_ImplWin32_Shutdown();
        imguiWin32Init_ = false;
    }
    if (imguiContextCreated_) {
        ImGui::DestroyContext();
        imguiContextCreated_ = false;
    }

    swapChain_.reset();
    RHI::GpuDevice::Get().Shutdown();

    Input::Shutdown();
    JobSystem::Shutdown();

    if (hwnd_) {
        DestroyWindow(static_cast<HWND>(hwnd_));
        hwnd_ = nullptr;
    }
    if (windowClassRegistered_) {
        UnregisterClassW(L"StrataEditorWindow", GetModuleHandleW(nullptr));
        windowClassRegistered_ = false;
    }
}

void AppBase::SetupImGuiStyle() noexcept {
    ImGuiStyle& style = ImGui::GetStyle();
    ImVec4* colors = style.Colors;

    style.WindowRounding = 4.0f;
    style.FrameRounding = 2.0f;
    style.TabRounding = 4.0f;

    ImGui::StyleColorsDark();
    colors[ImGuiCol_WindowBg] = ImVec4(0.13f, 0.14f, 0.15f, 1.00f);
    colors[ImGuiCol_Tab] = ImVec4(0.10f, 0.22f, 0.42f, 0.86f);
    colors[ImGuiCol_TabHovered] = ImVec4(0.16f, 0.34f, 0.66f, 0.80f);

#if IMGUI_VERSION_NUM >= 19090
    colors[ImGuiCol_TabSelected] = ImVec4(0.13f, 0.27f, 0.53f, 1.00f);
    colors[ImGuiCol_TabDimmed] = ImVec4(0.07f, 0.15f, 0.29f, 0.97f);
    colors[ImGuiCol_TabDimmedSelected] = ImVec4(0.09f, 0.19f, 0.37f, 1.00f);
#else
    colors[ImGuiCol_TabActive] = ImVec4(0.13f, 0.27f, 0.53f, 1.00f);
    colors[ImGuiCol_TabUnfocused] = ImVec4(0.07f, 0.15f, 0.29f, 0.97f);
    colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.09f, 0.19f, 0.37f, 1.00f);
#endif
}

long long AppBase::HandleWindowMessage(void* hwndPtr, u32 msg, u64 wParam, i64 lParam) noexcept {
    HWND hwnd = static_cast<HWND>(hwndPtr);
    const bool isReleaseMsg = (msg == WM_KEYUP || msg == WM_SYSKEYUP ||
                               msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP);
    if (imguiWin32Init_ && ImGui_ImplWin32_WndProcHandler(hwnd, msg, static_cast<WPARAM>(wParam), static_cast<LPARAM>(lParam))) {
        if (isReleaseMsg) {
            Input::ProcessWin32Message(msg, wParam, lParam);
        }
        return 1;
    }

    Input::ProcessWin32Message(msg, wParam, lParam);

    switch (msg) {
        case WM_SIZE:
            isMinimized_ = (wParam == SIZE_MINIMIZED);
            if (!isMinimized_ && swapChain_) {
                u32 width = LOWORD(lParam);
                u32 height = HIWORD(lParam);
                if (width > 0 && height > 0) {
                    swapChain_->Resize(width, height);
                    desc_.width = width;
                    desc_.height = height;
                }
            }
            return 0;

        case WM_CLOSE:
            isRunning_ = false;
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd, msg, static_cast<WPARAM>(wParam), static_cast<LPARAM>(lParam));
}

} // namespace StrataEngine::Editor
