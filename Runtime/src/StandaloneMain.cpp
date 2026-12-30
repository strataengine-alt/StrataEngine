#include "Assets/SceneCodec.hpp"
#include "Assets/StaticMeshCache.hpp"
#include "Assets/StrataPak.hpp"
#include "Audio/AudioEngine.hpp"
#include "Core/ECS.hpp"
#include "Core/Input.hpp"
#include "Core/InputMap.hpp"
#include "Core/JobSystem.hpp"
#include "Core/PathResolver.hpp"
#include "Core/RuntimeHudOverlay.hpp"
#include "Core/SpriteAsset.hpp"
#include "Core/Types.hpp"
#include "Gameplay/EnemyAISystem.hpp"
#include "Core/InputContextStack.hpp"
#include "Core/Subsystems.hpp"
#include "Gameplay/AnimationRuntimeSystem.hpp"
#include "Gameplay/GameplayFramework.hpp"
#include "Procedural/StrataOceanSystem.hpp"
#include "Gameplay/GameplayWorld.hpp"
#include "Gameplay/S2DAnimRuntime.hpp"
#include "Gameplay/SaveAndLevelSystem.hpp"
#include "Gameplay/StrataScriptRuntime.hpp"
#include "Physics/JoltPhysicsBackend.hpp"
#include "Physics/XPBDClothSystem.hpp"
#include "RHI/Device.hpp"
#include "RHI/SwapChain.hpp"
#include "RHI/TextureLoader.hpp"
#include "Renderer/SceneRenderer.hpp"
#include "Renderer/SceneSettingsCodec.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <imgui.h>
#include <imgui_impl_dx12.h>
#include <imgui_impl_win32.h>
#include <nlohmann/json.hpp>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace {

using namespace StrataEngine;

struct RuntimeConfig {
    std::wstring title = L"Strata Engine - Standalone";
    std::string  projectName = "StrataGame";
    std::string  scenePath;
    std::string  pakPath;
    u32          width = 1280;
    u32          height = 720;
    bool         fullscreen = false;
    bool         vsync = true;
};

#if IMGUI_VERSION_NUM >= 19140
void RuntimeImGuiSrvAlloc(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* outCpu, D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
    auto h = RHI::GpuDevice::Get().AllocateCbvSrvUav();
    outCpu->ptr = static_cast<SIZE_T>(h.cpuPtr);
    outGpu->ptr = h.gpuPtr;
}
void RuntimeImGuiSrvFree(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
    RHI::GpuDevice::Get().FreeCbvSrvUav(static_cast<u64>(cpu.ptr));
}
#endif

RuntimeConfig g_config;
HWND g_hwnd = nullptr;
bool g_running = true;
bool g_minimized = false;
std::unique_ptr<RHI::SwapChain> g_swapChain;
std::unique_ptr<Renderer::SceneRenderer> g_sceneRenderer;

// Fallback interactive camera if the scene does not specify a CameraComponent
Vec3 g_camPos   = Vec3(0.0f, 3.0f, 7.0f);
f32  g_camYaw   = 0.0f;
f32  g_camPitch = -0.35f;

f32 RandRange(f32 minVal, f32 maxVal) noexcept {
    const f32 r = static_cast<f32>(std::rand()) / static_cast<f32>(RAND_MAX);
    return minVal + r * (maxVal - minVal);
}

Vec3 LerpVec3(const Vec3& a, const Vec3& b, f32 t) noexcept {
    return Vec3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::string StripQuotes(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '"')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '"')) s.pop_back();
    return s;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) {
        return TRUE;
    }
    Input::ProcessWin32Message(msg, static_cast<u64>(wParam), static_cast<i64>(lParam));

    switch (msg) {
        case WM_SIZE:
            g_minimized = (wParam == SIZE_MINIMIZED);
            if (!g_minimized && g_swapChain) {
                const u32 w = LOWORD(lParam);
                const u32 h = HIWORD(lParam);
                if (w > 0 && h > 0) {
                    g_swapChain->Resize(w, h);
                    if (g_sceneRenderer) g_sceneRenderer->Resize(w, h);
                    g_config.width = w;
                    g_config.height = h;
                }
            }
            return 0;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                UI::RuntimeUIState::Get().isPaused = !UI::RuntimeUIState::Get().isPaused;
                return 0;
            }
            break;

        case WM_CLOSE:
            g_running = false;
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool CreateMainWindow() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"StrataStandaloneWindow";

    if (!RegisterClassExW(&wc)) return false;

    DWORD style = g_config.fullscreen ? WS_POPUP : WS_OVERLAPPEDWINDOW;
    int winW = static_cast<int>(g_config.width);
    int winH = static_cast<int>(g_config.height);
    int posX = CW_USEDEFAULT;
    int posY = CW_USEDEFAULT;

    if (g_config.fullscreen) {
        winW = GetSystemMetrics(SM_CXSCREEN);
        winH = GetSystemMetrics(SM_CYSCREEN);
        g_config.width = static_cast<u32>(std::max(winW, 64));
        g_config.height = static_cast<u32>(std::max(winH, 64));
        posX = 0;
        posY = 0;
    } else {
        RECT rect = { 0, 0, winW, winH };
        AdjustWindowRect(&rect, style, FALSE);
        winW = rect.right - rect.left;
        winH = rect.bottom - rect.top;
    }

    g_hwnd = CreateWindowExW(
        0, L"StrataStandaloneWindow", g_config.title.c_str(), style,
        posX, posY, winW, winH,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr
    );
    return g_hwnd != nullptr;
}

void UpdateRuntimeAnimations(entt::registry* reg, f32 dt) noexcept {
    if (!reg) return;
    for (auto [entity, tr, anim] : reg->view<TransformComponent, AnimationComponent>().each()) {
        if (!anim.playing || anim.keyframes.empty()) continue;
        anim.currentTime += dt;
        if (anim.currentTime > anim.duration) {
            if (anim.loop) anim.currentTime = std::fmod(anim.currentTime, std::max(anim.duration, 0.01f));
            else { anim.currentTime = anim.duration; anim.playing = false; }
        }
        if (anim.keyframes.size() == 1 || anim.currentTime <= anim.keyframes.front().time) {
            tr.position = anim.keyframes.front().position;
            tr.rotation = anim.keyframes.front().rotation;
            tr.scale    = anim.keyframes.front().scale;
        } else if (anim.currentTime >= anim.keyframes.back().time) {
            tr.position = anim.keyframes.back().position;
            tr.rotation = anim.keyframes.back().rotation;
            tr.scale    = anim.keyframes.back().scale;
        } else {
            for (size_t i = 0; i + 1 < anim.keyframes.size(); ++i) {
                const auto& k0 = anim.keyframes[i];
                const auto& k1 = anim.keyframes[i + 1];
                if (anim.currentTime >= k0.time && anim.currentTime <= k1.time) {
                    const f32 span = k1.time - k0.time;
                    const f32 t = (span > 1e-5f) ? ((anim.currentTime - k0.time) / span) : 0.0f;
                    tr.position = LerpVec3(k0.position, k1.position, t);
                    tr.rotation = LerpVec3(k0.rotation, k1.rotation, t);
                    tr.scale    = LerpVec3(k0.scale,    k1.scale,    t);
                    break;
                }
            }
        }
        tr.shadowCacheDirty = true;
    }
}

void UpdateRuntimeParticles(entt::registry* reg, f32 dt) noexcept {
    if (!reg) return;
    for (auto [entity, tr, em] : reg->view<TransformComponent, ParticleEmitterComponent>().each()) {
        if (!em.enabled) continue;
        const Mat4 world = ComputeEntityWorldMatrix(*reg, entity);
        const Vec3 origin(world.m[12], world.m[13], world.m[14]);

        em.spawnAccumulator += em.emissionRate * dt;
        while (em.spawnAccumulator >= 1.0f && em.particles.size() < em.maxParticles) {
            em.spawnAccumulator -= 1.0f;
            ParticleInstance p{};
            p.position = em.localSpace ? Vec3::Zero() : origin;
            p.velocity = Vec3(
                em.initialVelocity.x + RandRange(-em.spread, em.spread),
                em.initialVelocity.y + RandRange(-em.spread * 0.5f, em.spread),
                em.initialVelocity.z + RandRange(-em.spread, em.spread)
            );
            p.age = 0.0f;
            p.lifetime = std::max(0.1f, em.particleLifetime * RandRange(0.75f, 1.25f));
            em.particles.push_back(p);
        }

        for (size_t i = 0; i < em.particles.size(); ) {
            auto& p = em.particles[i];
            p.age += dt;
            if (p.age >= p.lifetime) {
                em.particles[i] = em.particles.back();
                em.particles.pop_back();
                continue;
            }
            p.velocity.y += em.gravity * dt;
            p.position += p.velocity * dt;
            ++i;
        }
    }
}

Renderer::SceneCameraView ResolveActiveCamera(entt::registry* reg, f32 dt) noexcept {
    Renderer::SceneCameraView view{};
    if (reg) {
        entt::entity chosen = entt::null;
        for (auto [e, tr, cam] : reg->view<TransformComponent, CameraComponent>().each()) {
            if (cam.isMain) { chosen = e; break; }
            if (chosen == entt::null) chosen = e;
        }
        if (chosen != entt::null) {
            const Mat4 w = ComputeEntityWorldMatrix(*reg, chosen);
            const auto& cam = reg->get<CameraComponent>(chosen);
            view.position = Vec3(w.m[12], w.m[13], w.m[14]);
            Vec3 fwd(-w.m[8], -w.m[9], -w.m[10]);
            view.forward = (fwd.Length() > 1e-5f) ? fwd.Normalized() : Vec3(0.0f, 0.0f, -1.0f);
            view.fovDeg = cam.fov;
            view.zNear  = cam.nearPlane;
            view.zFar   = cam.farPlane;
            view.useCinematicFov = false;
            return view;
        }
    }

    // Fallback free-fly runtime camera (WASD + Right Mouse Look)
    if (Input::IsMouseButtonHeld(Input::KeyCode::MouseRight)) {
        Vec2 d = Input::GetMouseDelta();
        g_camYaw   -= Clamp(d.x, -60.0f, 60.0f) * 0.004f;
        g_camPitch  = Clamp(g_camPitch - Clamp(d.y, -60.0f, 60.0f) * 0.004f, -1.5f, 1.5f);
    }
    const Vec3 fwd(-std::sin(g_camYaw) * std::cos(g_camPitch), std::sin(g_camPitch), -std::cos(g_camYaw) * std::cos(g_camPitch));
    const Vec3 right = fwd.Cross(Vec3::Up()).Normalized();
    const f32 step = 6.0f * dt;
    if (Input::IsKeyHeld(Input::KeyCode::W)) g_camPos += fwd * step;
    if (Input::IsKeyHeld(Input::KeyCode::S)) g_camPos -= fwd * step;
    if (Input::IsKeyHeld(Input::KeyCode::D)) g_camPos += right * step;
    if (Input::IsKeyHeld(Input::KeyCode::A)) g_camPos -= right * step;
    if (Input::IsKeyHeld(Input::KeyCode::E)) g_camPos += Vec3::Up() * step;
    if (Input::IsKeyHeld(Input::KeyCode::Q)) g_camPos -= Vec3::Up() * step;

    view.position = g_camPos;
    view.forward  = fwd.Normalized();
    view.useCinematicFov = true;
    return view;
}

void BuildFallbackDemoScene(Gameplay::GameplayWorld& world) {
    auto floor = world.CreateEntity("Floor");
    auto& ftr = world.GetComponent<TransformComponent>(floor);
    ftr.position = Vec3(0.0f, -0.25f, 0.0f);
    ftr.scale    = Vec3(10.0f, 0.5f, 10.0f);
    auto& frb = world.AddComponent<RigidBodyComponent>(floor);
    frb.isStatic = true;
    auto& fcol = world.AddComponent<ColliderComponent>(floor);
    fcol.boxSize = Vec3::One();

    auto cube = world.CreateEntity("Runtime Cube");
    auto& ctr = world.GetComponent<TransformComponent>(cube);
    ctr.position = Vec3(0.0f, 3.5f, 0.0f);
    ctr.rotation = Vec3(0.2f, 0.4f, 0.1f);
    auto& crb = world.AddComponent<RigidBodyComponent>(cube);
    crb.mass = 1.0f;
    crb.restitution = 0.35f;
    auto& ccol = world.AddComponent<ColliderComponent>(cube);
    ccol.boxSize = Vec3::One();
}

void LoadRuntimeConfig(LPSTR lpCmdLine) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path exeDir = Core::PathResolver::GetExecutableDir();

    // 1. Check for packaged game.manifest alongside executable
    const fs::path manifestPath = exeDir / "game.manifest";
    if (fs::exists(manifestPath, ec)) {
        std::ifstream in(manifestPath);
        if (in.is_open()) {
            try {
                nlohmann::json m;
                in >> m;
                const std::string projName = m.value("projectName", std::string("Strata Game"));
                g_config.projectName = projName;
                g_config.title       = Utf8ToWide(projName);
                g_config.scenePath  = m.value("startupScene", std::string("Scenes/main.strata.json"));
                g_config.pakPath    = (exeDir / m.value("pakFile", std::string("Game.spak"))).string();
                g_config.width      = std::clamp(m.value("width", 1280u), 320u, 7680u);
                g_config.height     = std::clamp(m.value("height", 720u), 240u, 4320u);
                g_config.fullscreen = m.value("fullscreen", false);
                g_config.vsync      = m.value("vsync", true);
            } catch (...) {}
        }
    }

    // 2. CLI scene path override (e.g., launched from EditorContext::LaunchRuntime)
    if (lpCmdLine && lpCmdLine[0] != '\0') {
        const std::string cliArg = StripQuotes(lpCmdLine);
        if (!cliArg.empty() && fs::exists(cliArg, ec)) {
            g_config.scenePath = cliArg;
            g_config.pakPath.clear();
        }
    }
}

} // namespace

const char* g_lastStage = "Init";

LONG WINAPI StrataUnhandledExceptionHandler(EXCEPTION_POINTERS* ep) {
    const auto logPath = Core::PathResolver::GetExecutableDir() / "strata_crash.log";
    std::ofstream out(logPath, std::ios::app);
    if (out.is_open() && ep && ep->ExceptionRecord) {
        out << "[StrataRuntime Crash] Stage=" << (g_lastStage ? g_lastStage : "?")
            << " Pass=" << (RHI::FrameGraph::s_lastExecutedPass ? RHI::FrameGraph::s_lastExecutedPass : "?")
            << " Code=0x" << std::hex << ep->ExceptionRecord->ExceptionCode
            << " Addr=0x" << reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress) << std::dec << "\n";
        if (auto* d3d = RHI::GpuDevice::Get().GetDevice()) {
            ID3D12InfoQueue* iq = nullptr;
            if (SUCCEEDED(d3d->QueryInterface(IID_PPV_ARGS(&iq))) && iq) {
                const UINT64 n = iq->GetNumStoredMessages();
                const UINT64 start = (n > 8) ? (n - 8) : 0;
                for (UINT64 i = start; i < n; ++i) {
                    SIZE_T len = 0;
                    iq->GetMessage(i, nullptr, &len);
                    if (len > 0) {
                        std::vector<u8> buf(len);
                        auto* msg = reinterpret_cast<D3D12_MESSAGE*>(buf.data());
                        if (SUCCEEDED(iq->GetMessage(i, msg, &len)) && msg->pDescription) {
                            out << "  [D3D12] " << msg->pDescription << "\n";
                        }
                    }
                }
                iq->Release();
            }
        }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

void PrewarmSceneSpriteTextures(entt::registry* reg) noexcept {
    auto& tl = RHI::TextureLoader::Get();
    (void)tl.GetDefaultWhiteSrv();
    (void)tl.GetDefaultNormalSrv();
    (void)tl.GetDefaultBlackHdrSrv();
    if (!reg) return;
    auto warmAsset = [&](const std::string& p) {
        if (p.empty()) return;
        if (p.size() >= 11 && p.rfind(".sflip.json") == p.size() - 11) {
            if (const auto* fb = Sprites::FlipbookCache::Get().GetOrLoad(p)) {
                if (!fb->texturePath.empty()) tl.GetOrLoadSrv(fb->texturePath, false);
                for (const auto& c : fb->clips) {
                    if (!c.texturePath.empty()) tl.GetOrLoadSrv(c.texturePath, false);
                }
            }
        } else {
            tl.GetOrLoadSrv(p, false);
        }
    };
    for (auto [e, sp] : reg->view<Sprite2DComponent>().each()) {
        warmAsset(sp.texturePath);
        warmAsset(sp.flipbookPath);
        warmAsset(sp.animIdle);
        warmAsset(sp.animUp);
        warmAsset(sp.animDown);
        warmAsset(sp.animLeft);
        warmAsset(sp.animRight);
        warmAsset(sp.animAttack);
        warmAsset(sp.animJump);
    }
    for (auto [e, zd] : reg->view<S2DAnimAnimComponent>().each()) {
        std::string srcPath = zd.animSourcePath;
        if (!zd.animLogicGraphPath.empty()) {
            if (const auto* bp = S2DAnim::S2DAnimAssetCache::Get().GetLogicGraph(zd.animLogicGraphPath)) {
                if (srcPath.empty()) srcPath = bp->animSourcePath;
            }
        }
        if (!srcPath.empty()) {
            if (const auto* src = S2DAnim::S2DAnimAssetCache::Get().GetSource(srcPath)) {
                for (const auto& seq : src->sequences) {
                    for (const auto& d : seq.directions) warmAsset(d.assetPath);
                }
            }
        }
    }
    for (auto [e, ai] : reg->view<AIAgentComponent>().each()) {
        for (const auto& vp : ai.spriteVariantPool) {
            if (vp.size() >= 13 && vp.rfind(".schar2d.json") == vp.size() - 13) {
                S2DAnim::Character2DPresetAsset preset{};
                if (preset.LoadFromFile(vp)) {
                    warmAsset(preset.texturePath);
                    warmAsset(preset.flipbookPath);
                    if (!preset.animSourcePath.empty()) {
                        if (const auto* src = S2DAnim::S2DAnimAssetCache::Get().GetSource(preset.animSourcePath)) {
                            for (const auto& seq : src->sequences) for (const auto& d : seq.directions) warmAsset(d.assetPath);
                        }
                    }
                }
            } else if (vp.size() >= 13 && vp.rfind(".sanimbp.json") == vp.size() - 13) {
                if (const auto* bp = S2DAnim::S2DAnimAssetCache::Get().GetLogicGraph(vp)) {
                    if (const auto* src = S2DAnim::S2DAnimAssetCache::Get().GetSource(bp->animSourcePath)) {
                        for (const auto& seq : src->sequences) for (const auto& d : seq.directions) warmAsset(d.assetPath);
                    }
                }
            } else if (vp.size() >= 14 && vp.rfind(".sanimsrc.json") == vp.size() - 14) {
                if (const auto* src = S2DAnim::S2DAnimAssetCache::Get().GetSource(vp)) {
                    for (const auto& seq : src->sequences) for (const auto& d : seq.directions) warmAsset(d.assetPath);
                }
            } else {
                warmAsset(vp);
            }
        }
    }
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR lpCmdLine, int) {
    SetUnhandledExceptionFilter(StrataUnhandledExceptionHandler);
    LoadRuntimeConfig(lpCmdLine);

    JobSystem::Init();
    Input::Initialize();

    if (!CreateMainWindow()) {
        Input::Shutdown();
        JobSystem::Shutdown();
        return -1;
    }

    auto& device = RHI::GpuDevice::Get();
    if (!device.Initialize()) {
        DestroyWindow(g_hwnd);
        UnregisterClassW(L"StrataStandaloneWindow", GetModuleHandleW(nullptr));
        Input::Shutdown();
        JobSystem::Shutdown();
        return -1;
    }

    g_swapChain = std::make_unique<RHI::SwapChain>();
    if (!g_swapChain->Initialize(g_hwnd, g_config.width, g_config.height, g_config.vsync)) {
        g_swapChain.reset();
        device.Shutdown();
        DestroyWindow(g_hwnd);
        UnregisterClassW(L"StrataStandaloneWindow", GetModuleHandleW(nullptr));
        Input::Shutdown();
        JobSystem::Shutdown();
        return -1;
    }

    g_sceneRenderer = std::make_unique<Renderer::SceneRenderer>();
    if (!g_sceneRenderer->Initialize(g_config.width, g_config.height)) {
        g_sceneRenderer.reset();
        g_swapChain.reset();
        device.Shutdown();
        DestroyWindow(g_hwnd);
        UnregisterClassW(L"StrataStandaloneWindow", GetModuleHandleW(nullptr));
        Input::Shutdown();
        JobSystem::Shutdown();
        return -1;
    }

    Gameplay::GameplayWorld world;
    Physics::JoltPhysicsBackend physics;
    Audio::AudioEngine audio;
    Gameplay::StrataScriptRuntime scriptRuntime;
    Assets::StrataPakReader pakReader;

    world.Initialize();
    physics.Initialize();
    Audio::AudioConfig audioCfg{};
    audio.Initialize(audioCfg);

    bool sceneLoaded = false;
    std::filesystem::path pakExtractDir;

    auto applyRuntimeSceneJson = [&](const std::string& jsonText, const std::string& sceneOriginPath) -> bool {
        if (jsonText.empty()) return false;
        try {
            nlohmann::json root = nlohmann::json::parse(jsonText);
            Assets::SceneCodec::DeserializeJsonToRegistry(world.GetRegistry(), root, true);
            if (root.contains("sceneSettings") && root["sceneSettings"].is_object()) {
                const auto& settings = root["sceneSettings"];
                Renderer::DeserializeRendererSceneSettings(settings, g_sceneRenderer.get(), sceneOriginPath);
                if (settings.contains("editor") && settings["editor"].is_object() &&
                    settings["editor"].contains("viewport") && settings["editor"]["viewport"].is_object()) {
                    const auto& vj = settings["editor"]["viewport"];
                    if (vj.contains("cameraPosition") && vj["cameraPosition"].size() == 3) {
                        g_camPos = Vec3(vj["cameraPosition"][0], vj["cameraPosition"][1], vj["cameraPosition"][2]);
                    }
                    g_camYaw   = vj.value("cameraYaw",   g_camYaw);
                    g_camPitch = vj.value("cameraPitch", g_camPitch);
                }
            }
            return true;
        } catch (...) {
            return false;
        }
    };

    if (!g_config.pakPath.empty() && pakReader.Mount(g_config.pakPath)) {
        pakExtractDir = Core::PathResolver::GetExecutableDir() / "Cache";
        pakReader.ExtractAllToDirectory(pakExtractDir.string());
        std::error_code ec;
        std::filesystem::current_path(pakExtractDir, ec);

        scriptRuntime.SetBytecodeLoader([&](const std::string& vpath, std::vector<u8>& outBytes) {
            return pakReader.ReadBytes(vpath, outBytes);
        });

        std::string sceneJsonText;
        if (pakReader.ReadString(g_config.scenePath, sceneJsonText)) {
            sceneLoaded = applyRuntimeSceneJson(sceneJsonText, g_config.scenePath);
        }
        std::string hudJsonText;
        if (pakReader.ReadString("UI/HUD.sui.json", hudJsonText)) {
            const auto tmpHud = pakExtractDir / "UI" / "HUD.sui.json";
            if (std::filesystem::exists(tmpHud)) UI::RuntimeUIState::Get().activeHud.LoadFromFile(tmpHud.string());
        }
        const auto tmpNav = pakExtractDir / "Scenes" / "NavMesh.snav.json";
        if (std::filesystem::exists(tmpNav)) {
            Gameplay::NavMeshManager::Get().grid.LoadFromFile(tmpNav.string());
        }
    } else if (!g_config.scenePath.empty()) {
        std::ifstream in(g_config.scenePath);
        if (in.is_open()) {
            std::string sceneJsonText((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            sceneLoaded = applyRuntimeSceneJson(sceneJsonText, g_config.scenePath);
        }
    }

    if (!sceneLoaded) {
        BuildFallbackDemoScene(world);
    }
    if (!Gameplay::NavMeshManager::Get().grid.IsBaked() &&
        world.GetRegistry() && !world.GetRegistry()->view<AIAgentComponent>().empty()) {
        Gameplay::NavMeshManager::Get().grid.BakeFromRegistry(world.GetRegistry());
    }
    g_lastStage = "PrewarmSceneSpriteTextures";
    PrewarmSceneSpriteTextures(world.GetRegistry());
    g_lastStage = "PhysicsSync";
    physics.SyncFromRegistry(world.GetRegistry(), 1.0f / 60.0f);

    ShowWindow(g_hwnd, SW_SHOWDEFAULT);
    UpdateWindow(g_hwnd);

    // Initialize lightweight ImGui DX12 for Runtime HUD, Pause Menu & Dialogues
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplWin32_Init(g_hwnd);
    bool runtimeHudReady = false;
#if IMGUI_VERSION_NUM >= 19140
    ImGui_ImplDX12_InitInfo rtUiInfo{};
    rtUiInfo.Device            = device.GetDevice();
#if IMGUI_VERSION_NUM >= 19160
    rtUiInfo.CommandQueue      = device.GetCommandQueue();
#endif
    rtUiInfo.NumFramesInFlight = static_cast<int>(RHI::GpuDevice::FRAME_COUNT);
    rtUiInfo.RTVFormat         = DXGI_FORMAT_R8G8B8A8_UNORM;
    rtUiInfo.DSVFormat         = DXGI_FORMAT_UNKNOWN;
    rtUiInfo.SrvDescriptorHeap = device.GetCbvSrvUavHeap();
    rtUiInfo.SrvDescriptorAllocFn = RuntimeImGuiSrvAlloc;
    rtUiInfo.SrvDescriptorFreeFn  = RuntimeImGuiSrvFree;
    runtimeHudReady = ImGui_ImplDX12_Init(&rtUiInfo);
#else
    runtimeHudReady = ImGui_ImplDX12_Init(
        device.GetDevice(),
        static_cast<int>(RHI::GpuDevice::FRAME_COUNT),
        DXGI_FORMAT_R8G8B8A8_UNORM,
        device.GetCbvSrvUavHeap(),
        device.GetCbvSrvUavHeap()->GetCPUDescriptorHandleForHeapStart(),
        device.GetCbvSrvUavHeap()->GetGPUDescriptorHandleForHeapStart());
#endif

    auto loadLevelByPath = [&](const std::string& nextPath) -> bool {
        if (nextPath.empty()) return false;
        std::string txt;
        if (!g_config.pakPath.empty() && pakReader.ReadString(nextPath, txt)) {
            if (applyRuntimeSceneJson(txt, nextPath)) {
                g_config.scenePath = nextPath;
                physics.SyncFromRegistry(world.GetRegistry(), 1.0f / 60.0f);
                return true;
            }
        }
        std::ifstream fin(nextPath);
        if (fin.is_open()) {
            txt.assign((std::istreambuf_iterator<char>(fin)), std::istreambuf_iterator<char>());
            if (applyRuntimeSceneJson(txt, nextPath)) {
                g_config.scenePath = nextPath;
                physics.SyncFromRegistry(world.GetRegistry(), 1.0f / 60.0f);
                return true;
            }
        }
        return false;
    };

    auto lastTime = std::chrono::steady_clock::now();
    f32 fixedAccumulator = 0.0f;
    constexpr f32 kFixedDt = 1.0f / 60.0f;
    constexpr int kMaxSubSteps = 4;

    MSG msg{};
    while (g_running) {
        Input::BeginFrame();

        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                g_running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!g_running) break;

        if (g_minimized) {
            Sleep(16);
            Input::EndFrame();
            continue;
        }

        const auto now = std::chrono::steady_clock::now();
        f32 dt = std::chrono::duration<f32>(now - lastTime).count();
        lastTime = now;
        dt = std::clamp(dt, 0.001f, 0.05f);

        if (!Gameplay::LevelRequest::Get().pendingLevelPath.empty()) {
            const std::string nextLvl = Gameplay::LevelRequest::Get().pendingLevelPath;
            Gameplay::LevelRequest::Get().pendingLevelPath.clear();
            loadLevelByPath(nextLvl);
        }

        if (InputMap::Get().IsActionPressed("Pause") && !Input::IsKeyPressed(Input::KeyCode::Escape)) {
            UI::RuntimeUIState::Get().isPaused = !UI::RuntimeUIState::Get().isPaused;
        }

        // Fixed-timestep simulation (frozen while Pause Menu or Game Over is open)
        if (!UI::RuntimeUIState::Get().isPaused && !UI::RuntimeUIState::Get().isGameOver) {
            fixedAccumulator = std::min(fixedAccumulator + dt, kFixedDt * static_cast<f32>(kMaxSubSteps));
            int steps = 0;
            while (fixedAccumulator >= kFixedDt && steps < kMaxSubSteps) {
                UpdateRuntimeAnimations(world.GetRegistry(), kFixedDt);
                Gameplay::S2DAnimRuntime::Step(world.GetRegistry(), kFixedDt,
                    [&](entt::entity, const std::string& notifyName, const std::string&, f32) {
                        scriptRuntime.EmitSignal(notifyName);
                    });
                Sprites::UpdateSprite2DAnimations(world.GetRegistry(), kFixedDt);
                world.BeginFrame();
                world.Update(kFixedDt);

                physics.SyncFromRegistry(world.GetRegistry(), kFixedDt);
                physics.Step(kFixedDt);
                physics.SyncToRegistry(world.GetRegistry());

                auto sigCb = [&](const std::string& sig) { scriptRuntime.EmitSignal(sig); };
                Core::InputContextStack::Get().SetContextActive("Editor",   false);
                Core::InputContextStack::Get().SetContextActive("Gameplay", true);
                Core::InputContextStack::Get().SetContextActive("UIMenu",   UI::RuntimeUIState::Get().isPaused || UI::RuntimeUIState::Get().isGameOver);
                Core::SubsystemManager::Get().TickLifetime(Core::SubsystemLifetime::PlaySession, kFixedDt);
                Core::SubsystemManager::Get().TickLifetime(Core::SubsystemLifetime::World, kFixedDt);
                Gameplay::GameplayFramework::Step(world.GetRegistry(), kFixedDt, sigCb);
                Gameplay::EnemyAISystem::Step(world.GetRegistry(), kFixedDt, sigCb);
                Gameplay::AnimationRuntimeSystem::Get().Step(world.GetRegistry(), kFixedDt, true);
                Procedural::StrataOceanSystem::Get().Tick(world.GetRegistry(), kFixedDt);
                scriptRuntime.Tick(world.GetRegistry(), kFixedDt, false);

                audio.Update(kFixedDt);
                world.EndFrame();

                UpdateRuntimeParticles(world.GetRegistry(), kFixedDt);
                Physics::XPBDClothSystem::StepAll(world.GetRegistry(), kFixedDt, true);

                fixedAccumulator -= kFixedDt;
                ++steps;
            }
        }

        const Renderer::SceneCameraView camView = ResolveActiveCamera(world.GetRegistry(), UI::RuntimeUIState::Get().isPaused ? 0.0f : dt);
        Renderer::SceneRenderOptions renderOpts{};
        renderOpts.viewMode       = 0;
        renderOpts.displayAspect  = (g_config.height > 0) ? (static_cast<f32>(g_config.width) / static_cast<f32>(g_config.height)) : (16.0f / 9.0f);
        renderOpts.drawEditorGrid = false;

        if (runtimeHudReady) {
            ImGui_ImplDX12_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();
            const auto hudAct = UI::DrawRuntimeHudOverlay(
                world.GetRegistry(),
                ImVec2(0.0f, 0.0f),
                ImVec2(static_cast<f32>(g_config.width), static_cast<f32>(g_config.height)),
                dt, true);
            if (hudAct.action == "Resume") {
                UI::RuntimeUIState::Get().isPaused = false;
            } else if (hudAct.action == "SaveGame") {
                Gameplay::SaveGameSystem::SaveSlot(world.GetRegistry(), g_config.projectName, hudAct.param.empty() ? "slot1" : hudAct.param, g_config.scenePath);
            } else if (hudAct.action == "LoadGame") {
                std::string savedScene;
                if (Gameplay::SaveGameSystem::LoadSlot(world.GetRegistry(), g_config.projectName, hudAct.param.empty() ? "slot1" : hudAct.param, &savedScene)) {
                    UI::RuntimeUIState::Get().isPaused = false;
                }
            } else if (hudAct.action == "OpenLevel" && !hudAct.param.empty()) {
                Gameplay::LevelRequest::Get().OpenLevel(hudAct.param);
                UI::RuntimeUIState::Get().isPaused = false;
            } else if (hudAct.action == "RestartGame") {
                UI::RuntimeUIState::Get().ResetRun();
                if (!loadLevelByPath(g_config.scenePath)) {
                    // Fallback: restore player health in place
                    if (auto* r = world.GetRegistry()) {
                        for (auto [e, cc, hp] : r->view<CharacterControllerComponent, HealthComponent>().each()) {
                            if (cc.isPlayer) { hp.currentHealth = hp.maxHealth; hp.isDead = false; }
                        }
                    }
                }
                if (world.GetRegistry() && !world.GetRegistry()->view<AIAgentComponent>().empty()) {
                    Gameplay::NavMeshManager::Get().grid.BakeFromRegistry(world.GetRegistry());
                }
            } else if (hudAct.action == "QuitGame") {
                g_running = false;
            }
            ImGui::Render();
        }

        // Upload any newly referenced sprite/material textures BEFORE BeginFrame() so DX12 never uploads mid-command-list!
        if (auto* r = world.GetRegistry()) {
            auto& tl = RHI::TextureLoader::Get();
            for (auto [e, sp] : r->view<Sprite2DComponent>().each()) {
                if (!sp.texturePath.empty() && !tl.IsCached(sp.texturePath)) {
                    tl.GetOrLoadSrv(sp.texturePath, false);
                }
            }
            for (auto [e, mat] : r->view<MaterialComponent>().each()) {
                if (!mat.albedoMapPath.empty() && !tl.IsCached(mat.albedoMapPath)) tl.GetOrLoadSrv(mat.albedoMapPath, false);
                if (!mat.normalMapPath.empty() && !tl.IsCached(mat.normalMapPath)) tl.GetOrLoadSrv(mat.normalMapPath, true);
                if (!mat.metallicRoughnessMapPath.empty() && !tl.IsCached(mat.metallicRoughnessMapPath)) tl.GetOrLoadSrv(mat.metallicRoughnessMapPath, false);
            }
        }

        g_lastStage = "BeginFrame";
        device.BeginFrame();
        ID3D12GraphicsCommandList* cmd = device.GetCommandList();
        ID3D12Resource* backBuffer = g_swapChain->GetCurrentBackBuffer();

        g_lastStage = "RenderScene";
        Mat4 lastViewProj = Mat4::Identity();
        g_sceneRenderer->RenderScene(world.GetRegistry(), camView, renderOpts, lastViewProj);
        g_lastStage = "CopyFinalToBackBuffer";
        g_sceneRenderer->CopyFinalToBackBuffer(cmd, backBuffer);

        if (runtimeHudReady) {
            g_lastStage = "ImGuiRenderDrawData";
            D3D12_RESOURCE_BARRIER toRt{};
            toRt.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toRt.Transition.pResource   = backBuffer;
            toRt.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
            toRt.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
            toRt.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            cmd->ResourceBarrier(1, &toRt);

            D3D12_CPU_DESCRIPTOR_HANDLE rtv = g_swapChain->GetCurrentRTV();
            cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            ID3D12DescriptorHeap* heaps[] = { device.GetCbvSrvUavHeap() };
            cmd->SetDescriptorHeaps(1, heaps);
            ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), cmd);

            std::swap(toRt.Transition.StateBefore, toRt.Transition.StateAfter);
            cmd->ResourceBarrier(1, &toRt);
        }

        g_lastStage = "EndFrame";
        device.EndFrame();
        g_lastStage = "Present";
        g_swapChain->Present();

        Input::EndFrame();
    }

    device.WaitForGPU();
    if (runtimeHudReady) {
        ImGui_ImplDX12_Shutdown();
    }
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    if (auto* reg = world.GetRegistry()) {
        for (auto [entity, cloth] : reg->view<ClothComponent>().each()) {
            Physics::XPBDClothSystem::DestroyClothBuffers(cloth);
        }
    }
    scriptRuntime.Reset();
    audio.Shutdown();
    physics.Shutdown();
    world.Shutdown();

    g_sceneRenderer->Shutdown();
    g_sceneRenderer.reset();
    Renderer::StrataBakeSystem::Get().ReleaseGpuResources();
    Assets::StaticMeshCache::Get().Clear();
    RHI::TextureLoader::Get().Shutdown();
    device.WaitForGPU();

    g_swapChain.reset();
    device.Shutdown();
    DestroyWindow(g_hwnd);
    UnregisterClassW(L"StrataStandaloneWindow", GetModuleHandleW(nullptr));
    Input::Shutdown();
    JobSystem::Shutdown();
    return 0;
}
