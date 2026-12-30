#include "Assets/AssetRegistry.hpp"
#include "Assets/StrataRetargeter.hpp"
#include "Gameplay/AnimationRuntimeSystem.hpp"
#include "Procedural/StrataOceanSystem.hpp"
#include "Editor/StrataMcpBridge.hpp"

#include "Animation/StrataAutoRigger.hpp"
#include "Animation/StrataRigGraph.hpp"
#include "Assets/AssetMeta.hpp"
#include "Assets/MaterialAssetManager.hpp"
#include "Assets/StrataPackager.hpp"
#include "Assets/StrataWebExporter.hpp"
#include "Core/Anim/Anim3DGraphAsset.hpp"
#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Core/PlatformTargets.hpp"
#include "Core/PluginSystem.hpp"
#include "Core/SpriteAsset.hpp"
#include "Renderer/OpenWorld/AtmosphereSettings.hpp"
#include "Renderer/PostProcessSettings.hpp"
#include "Procedural/GeoGraph.hpp"
#include "Procedural/ProceduralTerrainAndPCG.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "EditorUI/panels/ViewportPanel.hpp"
#include "EditorUI/panels/VfxStudioPanel.hpp"
#include "EditorUI/panels/nodecode/NodeCodeTypes.hpp"
#include "Gameplay/NavMeshSystem.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincodec.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#endif

#include <imgui.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <unordered_map>

namespace StrataEngine {

namespace {

std::string ToLowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

Vec3 ReadVec3(const nlohmann::json& j, const Vec3& def) {
    if (j.is_array() && j.size() == 3) {
        return Vec3(j[0].get<f32>(), j[1].get<f32>(), j[2].get<f32>());
    }
    return def;
}

nlohmann::json Vec3ToJson(const Vec3& v) {
    return nlohmann::json::array({ v.x, v.y, v.z });
}

entt::entity FindEntityByTarget(entt::registry* reg, const nlohmann::json& targetVal,
                                const std::unordered_map<std::string, entt::entity>& tempMap) {
    if (!reg || targetVal.is_null()) return entt::null;
    if (targetVal.is_number_unsigned() || targetVal.is_number_integer()) {
        auto e = static_cast<entt::entity>(targetVal.get<u32>());
        return reg->valid(e) ? e : entt::null;
    }
    if (targetVal.is_string()) {
        const std::string s = targetVal.get<std::string>();
        if (auto it = tempMap.find(s); it != tempMap.end() && reg->valid(it->second)) {
            return it->second;
        }
        // Try numeric string entity ID
        bool allDigits = !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
        if (allDigits) {
            auto e = static_cast<entt::entity>(std::stoul(s));
            if (reg->valid(e)) return e;
        }
        // Fallback: exact TagComponent name match
        for (auto [e, tag] : reg->view<TagComponent>().each()) {
            if (tag.name == s) return e;
        }
    }
    return entt::null;
}

void ApplyComponentsPatch(entt::registry* reg, entt::entity e, const nlohmann::json& comps) {
    if (!reg || !reg->valid(e) || !comps.is_object()) return;

    if (comps.contains("tag") && comps["tag"].is_object()) {
        const auto& jt = comps["tag"];
        auto& tag = reg->get_or_emplace<TagComponent>(e);
        if (jt.contains("name"))    tag.name    = jt["name"].get<std::string>();
        if (jt.contains("tag"))     tag.tag     = jt["tag"].get<std::string>();
        if (jt.contains("visible")) tag.visible = jt["visible"].get<bool>();
        if (jt.contains("locked"))  tag.locked  = jt["locked"].get<bool>();
    }

    if (comps.contains("transform") && comps["transform"].is_object()) {
        const auto& jtr = comps["transform"];
        auto& tr = reg->get_or_emplace<TransformComponent>(e);
        if (jtr.contains("position"))    tr.position = ReadVec3(jtr["position"], tr.position);
        if (jtr.contains("rotation"))    tr.rotation = ReadVec3(jtr["rotation"], tr.rotation);
        if (jtr.contains("rotationDeg")) {
            Vec3 d = ReadVec3(jtr["rotationDeg"], Vec3::Zero());
            tr.rotation = Vec3(DegToRad(d.x), DegToRad(d.y), DegToRad(d.z));
        }
        if (jtr.contains("scale"))       tr.scale    = ReadVec3(jtr["scale"], tr.scale);
        tr.shadowCacheDirty = true;
    }

    if (comps.contains("material") && comps["material"].is_object()) {
        const auto& jm = comps["material"];
        auto& mat = reg->get_or_emplace<MaterialComponent>(e);
        if (jm.contains("albedo"))            mat.albedo            = ReadVec3(jm["albedo"], mat.albedo);
        if (jm.contains("metallic"))          mat.metallic          = jm["metallic"].get<f32>();
        if (jm.contains("roughness"))         mat.roughness         = jm["roughness"].get<f32>();
        if (jm.contains("emissive"))          mat.emissive          = ReadVec3(jm["emissive"], mat.emissive);
        if (jm.contains("emissiveIntensity")) mat.emissiveIntensity = jm["emissiveIntensity"].get<f32>();
        if (jm.contains("albedoMapPath"))     mat.albedoMapPath     = jm["albedoMapPath"].get<std::string>();
        if (jm.contains("normalMapPath"))     mat.normalMapPath     = jm["normalMapPath"].get<std::string>();
        if (jm.contains("uvProjection"))      mat.uvProjection      = jm["uvProjection"].get<u32>();
    }

    if (comps.contains("light") && comps["light"].is_object()) {
        const auto& jl = comps["light"];
        auto& lt = reg->get_or_emplace<LightComponent>(e);
        if (jl.contains("type")) {
            if (jl["type"].is_string()) {
                std::string ts = ToLowerStr(jl["type"].get<std::string>());
                if (ts == "directional") lt.type = LightComponent::Type::Directional;
                else if (ts == "spot")   lt.type = LightComponent::Type::Spot;
                else                     lt.type = LightComponent::Type::Point;
            } else {
                lt.type = static_cast<LightComponent::Type>(jl["type"].get<u32>());
            }
        }
        if (jl.contains("color"))     lt.color     = ReadVec3(jl["color"], lt.color);
        if (jl.contains("intensity")) lt.intensity = jl["intensity"].get<f32>();
        if (jl.contains("radius"))    lt.radius    = jl["radius"].get<f32>();
        if (jl.contains("range"))     lt.radius    = jl["range"].get<f32>();
    }

    if (comps.contains("camera") && comps["camera"].is_object()) {
        const auto& jc = comps["camera"];
        auto& cam = reg->get_or_emplace<CameraComponent>(e);
        if (jc.contains("fov"))       cam.fov       = jc["fov"].get<f32>();
        if (jc.contains("nearPlane")) cam.nearPlane = jc["nearPlane"].get<f32>();
        if (jc.contains("farPlane"))  cam.farPlane  = jc["farPlane"].get<f32>();
    }

    if (comps.contains("collider") && comps["collider"].is_object()) {
        const auto& jcol = comps["collider"];
        auto& col = reg->get_or_emplace<ColliderComponent>(e);
        if (jcol.contains("type")) {
            std::string ts = ToLowerStr(jcol["type"].get<std::string>());
            if (ts == "sphere")       col.type = ColliderComponent::Type::Sphere;
            else if (ts == "capsule") col.type = ColliderComponent::Type::Capsule;
            else if (ts == "mesh")    col.type = ColliderComponent::Type::Mesh;
            else                      col.type = ColliderComponent::Type::Box;
        }
        if (jcol.contains("boxSize"))   col.boxSize   = ReadVec3(jcol["boxSize"], col.boxSize);
        if (jcol.contains("isTrigger")) col.isTrigger = jcol["isTrigger"].get<bool>();
    }

    if (comps.contains("rigidBody") && comps["rigidBody"].is_object()) {
        const auto& jrb = comps["rigidBody"];
        auto& rb = reg->get_or_emplace<RigidBodyComponent>(e);
        if (jrb.contains("isStatic"))    rb.isStatic    = jrb["isStatic"].get<bool>();
        if (jrb.contains("isKinematic")) rb.isKinematic = jrb["isKinematic"].get<bool>();
        if (jrb.contains("mass"))        rb.mass        = jrb["mass"].get<f32>();
    }

    if (comps.contains("health") && comps["health"].is_object()) {
        const auto& jh = comps["health"];
        auto& hp = reg->get_or_emplace<HealthComponent>(e);
        if (jh.contains("maxHealth"))     hp.maxHealth     = jh["maxHealth"].get<f32>();
        if (jh.contains("currentHealth")) hp.currentHealth = jh["currentHealth"].get<f32>();
    }

    if (comps.contains("aiAgent") && comps["aiAgent"].is_object()) {
        const auto& jai = comps["aiAgent"];
        auto& ai = reg->get_or_emplace<AIAgentComponent>(e);
        if (jai.contains("moveSpeed"))     ai.moveSpeed     = jai["moveSpeed"].get<f32>();
        if (jai.contains("patrolRadius"))  ai.patrolRadius  = jai["patrolRadius"].get<f32>();
        if (jai.contains("sightRange"))    ai.sightRange    = jai["sightRange"].get<f32>();
        if (jai.contains("attackRange"))   ai.attackRange   = jai["attackRange"].get<f32>();
        if (jai.contains("attackDamage"))  ai.attackDamage  = jai["attackDamage"].get<f32>();
    }
}

#ifdef _WIN32
bool SaveBgr24ToPngWic(const u8* topDownBgr24, u32 w, u32 h, u32 stride, const std::string& outPath) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) || !factory) {
        return false;
    }

    std::wstring wpath;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, outPath.c_str(), static_cast<int>(outPath.size()), nullptr, 0);
    if (wlen > 0) {
        wpath.resize(static_cast<size_t>(wlen));
        MultiByteToWideChar(CP_UTF8, 0, outPath.c_str(), static_cast<int>(outPath.size()), wpath.data(), wlen);
    }

    bool ok = false;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    if (!wpath.empty() &&
        SUCCEEDED(factory->CreateStream(&stream)) && stream &&
        SUCCEEDED(stream->InitializeFromFilename(wpath.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && encoder &&
        SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && frame &&
        SUCCEEDED(frame->Initialize(nullptr)) &&
        SUCCEEDED(frame->SetSize(w, h))) {
        WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
        if (SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
            SUCCEEDED(frame->WritePixels(h, stride, stride * h, const_cast<BYTE*>(topDownBgr24))) &&
            SUCCEEDED(frame->Commit()) &&
            SUCCEEDED(encoder->Commit())) {
            ok = true;
        }
    }
    if (frame)   frame->Release();
    if (encoder) encoder->Release();
    if (stream)  stream->Release();
    factory->Release();
    return ok;
}

// Saves the editor window client area as compressed PNG (default) or 24-bit BMP.
bool CaptureHwndToBmp(HWND hwnd, const std::string& outPath, u32& outW, u32& outH) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return false;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return false;

    HDC hdcWin = GetDC(hwnd);
    if (!hdcWin) return false;
    HDC hdcMem = CreateCompatibleDC(hdcWin);
    HBITMAP hbm = CreateCompatibleBitmap(hdcWin, w, h);
    HGDIOBJ oldObj = SelectObject(hdcMem, hbm);

    BOOL ok = PrintWindow(hwnd, hdcMem, PW_CLIENTONLY | PW_RENDERFULLCONTENT);
    if (!ok) {
        BitBlt(hdcMem, 0, 0, w, h, hdcWin, 0, 0, SRCCOPY);
    }

    const std::string lowerPath = ToLowerStr(outPath);
    const bool wantPng = (lowerPath.size() >= 4 && lowerPath.compare(lowerPath.size() - 4, 4, ".png") == 0);

    BITMAPINFOHEADER bih{};
    bih.biSize        = sizeof(BITMAPINFOHEADER);
    bih.biWidth       = w;
    bih.biHeight      = wantPng ? -h : h; // Top-down for WIC PNG, bottom-up for BMP
    bih.biPlanes      = 1;
    bih.biBitCount    = 24;
    bih.biCompression = BI_RGB;

    const u32 stride = static_cast<u32>(((w * 3 + 3) / 4) * 4);
    const u32 imgBytes = stride * static_cast<u32>(h);
    std::vector<u8> pixels(imgBytes);
    GetDIBits(hdcMem, hbm, 0, static_cast<UINT>(h), pixels.data(), reinterpret_cast<BITMAPINFO*>(&bih), DIB_RGB_COLORS);

    SelectObject(hdcMem, oldObj);
    DeleteObject(hbm);
    DeleteDC(hdcMem);
    ReleaseDC(hwnd, hdcWin);

    std::filesystem::path p(outPath);
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);

    outW = static_cast<u32>(w);
    outH = static_cast<u32>(h);
    if (wantPng) {
        return SaveBgr24ToPngWic(pixels.data(), outW, outH, stride, outPath);
    }

    std::ofstream f(outPath, std::ios::binary);
    if (!f.is_open()) return false;

    BITMAPFILEHEADER bfh{};
    bfh.bfType    = 0x4D42; // 'BM'
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    bfh.bfSize    = bfh.bfOffBits + imgBytes;

    f.write(reinterpret_cast<const char*>(&bfh), sizeof(bfh));
    f.write(reinterpret_cast<const char*>(&bih), sizeof(bih));
    f.write(reinterpret_cast<const char*>(pixels.data()), static_cast<std::streamsize>(imgBytes));
    return true;
}
#endif

} // namespace

bool StrataMcpBridge::Start(u16 port) noexcept {
    if (running_.load()) return true;
    port_ = port;

#ifdef _WIN32
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        ConsolePanel::LogError("[StrataMCP] WSAStartup failed.");
        return false;
    }

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        ConsolePanel::LogError("[StrataMCP] Failed to create listen socket.");
        return false;
    }

    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port_);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(s, 8) == SOCKET_ERROR) {
        closesocket(s);
        ConsolePanel::LogWarning("[StrataMCP] Port " + std::to_string(port_) + " busy; MCP bridge inactive.");
        return false;
    }

    listenSocket_ = static_cast<uintptr_t>(s);
    running_.store(true);
    serverThread_ = std::thread(&StrataMcpBridge::ServerLoop, this);
    ConsolePanel::LogInfo("[StrataMCP] AI-First MCP Bridge listening on 127.0.0.1:" + std::to_string(port_));
    return true;
#else
    return false;
#endif
}

void StrataMcpBridge::Stop() noexcept {
    if (!running_.exchange(false)) return;

#ifdef _WIN32
    if (listenSocket_ != static_cast<uintptr_t>(~0ull)) {
        closesocket(static_cast<SOCKET>(listenSocket_));
        listenSocket_ = static_cast<uintptr_t>(~0ull);
    }
#endif
    if (serverThread_.joinable()) {
        serverThread_.join();
    }

    std::lock_guard<std::mutex> lk(queueMutex_);
    while (!pendingQueue_.empty()) {
        auto* call = pendingQueue_.front();
        pendingQueue_.pop();
        call->promise.set_value({ { "ok", false }, { "error", "StrataEditor shutting down." } });
    }
}

void StrataMcpBridge::ServerLoop() noexcept {
#ifdef _WIN32
    SOCKET srv = static_cast<SOCKET>(listenSocket_);
    while (running_.load()) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(srv, &rfds);
        timeval tv{ 0, 200000 }; // 200ms poll so Stop() exits promptly
        int sel = select(0, &rfds, nullptr, nullptr, &tv);
        if (sel <= 0 || !running_.load()) continue;

        SOCKET client = accept(srv, nullptr, nullptr);
        if (client == INVALID_SOCKET) continue;

        std::string reqLine;
        char buf[4096];
        while (running_.load()) {
            int n = recv(client, buf, sizeof(buf), 0);
            if (n <= 0) break;
            reqLine.append(buf, static_cast<size_t>(n));
            if (reqLine.find('\n') != std::string::npos) break;
        }

        nlohmann::json resp;
        try {
            nlohmann::json req = nlohmann::json::parse(reqLine);
            PendingCall call;
            call.toolName = req.value("tool", "");
            call.args     = req.value("args", nlohmann::json::object());
            auto fut = call.promise.get_future();

            {
                std::lock_guard<std::mutex> lk(queueMutex_);
                pendingQueue_.push(&call);
            }

            if (fut.wait_for(std::chrono::seconds(15)) == std::future_status::ready) {
                resp = fut.get();
            } else {
                resp = { { "ok", false }, { "error", "Timed out waiting for StrataEditor main thread." } };
            }
        } catch (const std::exception& ex) {
            resp = { { "ok", false }, { "error", std::string("Invalid JSON request: ") + ex.what() } };
        }

        std::string out = resp.dump() + "\n";
        send(client, out.data(), static_cast<int>(out.size()), 0);
        closesocket(client);
    }
#endif
}

void StrataMcpBridge::ProcessPendingOnMainThread(void* hwnd) noexcept {
    if (!running_.load()) return;

    std::queue<PendingCall*> local;
    {
        std::lock_guard<std::mutex> lk(queueMutex_);
        local.swap(pendingQueue_);
    }

    while (!local.empty()) {
        PendingCall* call = local.front();
        local.pop();
        nlohmann::json result;
        try {
            result = DispatchToolOnMainThread(call->toolName, call->args, hwnd);
        } catch (const std::exception& ex) {
            result = { { "ok", false }, { "error", ex.what() } };
        } catch (...) {
            result = { { "ok", false }, { "error", "Unknown exception executing MCP tool." } };
        }
        call->promise.set_value(std::move(result));
    }
}

nlohmann::json StrataMcpBridge::DispatchToolOnMainThread(const std::string& tool, const nlohmann::json& args, void* hwnd) {
    auto* reg = EditorContext::GetRegistry();
    if (!reg) {
        return { { "ok", false }, { "error", "Editor registry is not initialized." } };
    }

    // 1. engine_status_and_schema
    if (tool == "engine_status_and_schema") {
        size_t entityCount = 0;
        for (auto e : reg->view<TagComponent>()) { (void)e; ++entityCount; }
        const auto& stats = EditorContext::GetRenderStats();
        return {
            { "ok", true },
            { "engine", "StrataEngine" },
            { "api", "DirectX 12" },
            { "projectRoot", Core::PathResolver::GetProjectRoot().generic_string() },
            { "contentDir", Core::PathResolver::GetContentDir().generic_string() },
            { "isPlaying", EditorContext::IsPlaying() },
            { "isPaused", EditorContext::IsPaused() },
            { "entityCount", entityCount },
            { "fps", ImGui::GetIO().Framerate },
            { "drawCalls", stats.drawCalls },
            { "triangles", stats.triangles },
            { "canUndo", EditorContext::CanUndo() },
            { "canRedo", EditorContext::CanRedo() },
            { "supportedComponents", { "tag", "transform", "material", "mesh", "light", "camera", "collider", "rigidBody", "sprite2d", "characterController", "aiAgent", "health", "skeletalAnimation" } }
        };
    }

    // 2. scene_query
    if (tool == "scene_query") {
        const std::string tagFilter  = args.value("tag", "");
        const std::string nameFilter = ToLowerStr(args.value("nameContains", ""));
        const size_t limit           = static_cast<size_t>(std::clamp(args.value("limit", 100), 1, 500));

        bool wantTransform = true, wantMaterial = false, wantLight = false, wantCamera = false, wantCollider = false, wantHealth = false;
        if (args.contains("fields") && args["fields"].is_array()) {
            wantTransform = false;
            for (const auto& f : args["fields"]) {
                const std::string fs = f.get<std::string>();
                if (fs == "transform") wantTransform = true;
                else if (fs == "material") wantMaterial = true;
                else if (fs == "light")    wantLight    = true;
                else if (fs == "camera")   wantCamera   = true;
                else if (fs == "collider") wantCollider = true;
                else if (fs == "health")   wantHealth   = true;
                else if (fs == "all")      wantTransform = wantMaterial = wantLight = wantCamera = wantCollider = wantHealth = true;
            }
        }

        nlohmann::json items = nlohmann::json::array();
        for (auto [e, tag] : reg->view<TagComponent>().each()) {
            if (!tagFilter.empty() && tag.tag != tagFilter) continue;
            if (!nameFilter.empty() && ToLowerStr(tag.name).find(nameFilter) == std::string::npos) continue;

            nlohmann::json row = {
                { "id", static_cast<u32>(e) },
                { "name", tag.name },
                { "tag", tag.tag },
                { "visible", tag.visible }
            };
            if (wantTransform) {
                if (const auto* tr = reg->try_get<TransformComponent>(e)) {
                    row["transform"] = {
                        { "position", Vec3ToJson(tr->position) },
                        { "rotation", Vec3ToJson(tr->rotation) },
                        { "scale",    Vec3ToJson(tr->scale) }
                    };
                }
            }
            if (wantMaterial) {
                if (const auto* m = reg->try_get<MaterialComponent>(e)) {
                    row["material"] = {
                        { "albedo", Vec3ToJson(m->albedo) },
                        { "metallic", m->metallic },
                        { "roughness", m->roughness },
                        { "albedoMapPath", m->albedoMapPath }
                    };
                }
            }
            if (wantLight) {
                if (const auto* l = reg->try_get<LightComponent>(e)) {
                    row["light"] = { { "type", static_cast<u32>(l->type) }, { "color", Vec3ToJson(l->color) }, { "intensity", l->intensity }, { "radius", l->radius } };
                }
            }
            if (wantCamera) {
                if (const auto* c = reg->try_get<CameraComponent>(e)) {
                    row["camera"] = { { "fov", c->fov }, { "nearPlane", c->nearPlane }, { "farPlane", c->farPlane } };
                }
            }
            if (wantCollider) {
                if (const auto* col = reg->try_get<ColliderComponent>(e)) {
                    row["collider"] = { { "type", static_cast<u32>(col->type) }, { "boxSize", Vec3ToJson(col->boxSize) }, { "isTrigger", col->isTrigger } };
                }
            }
            if (wantHealth) {
                if (const auto* hp = reg->try_get<HealthComponent>(e)) {
                    row["health"] = { { "current", hp->currentHealth }, { "max", hp->maxHealth }, { "isDead", hp->isDead } };
                }
            }

            items.push_back(std::move(row));
            if (items.size() >= limit) break;
        }
        return { { "ok", true }, { "count", items.size() }, { "entities", items } };
    }

    // 3. entity_batch_mutate (1 transactional Undo snapshot for the entire batch!)
    if (tool == "entity_batch_mutate") {
        if (!args.contains("operations") || !args["operations"].is_array()) {
            return { { "ok", false }, { "error", "Missing 'operations' array." } };
        }

        EditorContext::PushUndoSnapshot();
        std::unordered_map<std::string, entt::entity> tempIds;
        nlohmann::json createdIds = nlohmann::json::object();
        u32 created = 0, updated = 0, deleted = 0;

        for (const auto& opObj : args["operations"]) {
            const std::string op = ToLowerStr(opObj.value("op", ""));
            if (op == "create") {
                entt::entity e = reg->create();
                auto& tag = reg->emplace<TagComponent>(e);
                tag.name = opObj.value("name", "MCP_Entity");
                reg->emplace<TransformComponent>(e);

                if (opObj.contains("components")) {
                    ApplyComponentsPatch(reg, e, opObj["components"]);
                }
                if (opObj.contains("parent")) {
                    entt::entity p = FindEntityByTarget(reg, opObj["parent"], tempIds);
                    if (p != entt::null) EditorContext::SetParent(e, p);
                }
                if (opObj.contains("tempId") && opObj["tempId"].is_string()) {
                    const std::string tid = opObj["tempId"].get<std::string>();
                    tempIds[tid] = e;
                    createdIds[tid] = static_cast<u32>(e);
                }
                ++created;
            } else if (op == "update") {
                entt::entity e = FindEntityByTarget(reg, opObj.value("target", nlohmann::json(nullptr)), tempIds);
                if (e != entt::null) {
                    if (opObj.contains("components")) ApplyComponentsPatch(reg, e, opObj["components"]);
                    if (opObj.contains("parent")) {
                        entt::entity p = FindEntityByTarget(reg, opObj["parent"], tempIds);
                        if (p != entt::null) EditorContext::SetParent(e, p);
                    }
                    ++updated;
                }
            } else if (op == "delete") {
                entt::entity e = FindEntityByTarget(reg, opObj.value("target", nlohmann::json(nullptr)), tempIds);
                if (e != entt::null && reg->valid(e)) {
                    reg->destroy(e);
                    ++deleted;
                }
            }
        }

        ConsolePanel::LogInfo("[StrataMCP] Batch mutate: +" + std::to_string(created) +
                              " ~" + std::to_string(updated) + " -" + std::to_string(deleted));
        return {
            { "ok", true },
            { "created", created },
            { "updated", updated },
            { "deleted", deleted },
            { "createdIds", createdIds }
        };
    }

    // 4. console_read_logs
    if (tool == "console_read_logs") {
        const size_t maxCount = static_cast<size_t>(std::clamp(args.value("maxCount", 40), 1, 200));
        const std::string levelFilter = ToLowerStr(args.value("level", "all"));
        auto records = ConsolePanel::GetRecentLogs(maxCount);
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& r : records) {
            const char* lv = (r.level == ConsolePanel::LogLevel::Error) ? "error"
                           : (r.level == ConsolePanel::LogLevel::Warning) ? "warning" : "info";
            if (levelFilter != "all" && levelFilter != lv) continue;
            arr.push_back({ { "level", lv }, { "text", r.text } });
        }
        return { { "ok", true }, { "logs", arr } };
    }

    // 5. terrain_and_scatter
    if (tool == "terrain_and_scatter") {
        EditorContext::PushUndoSnapshot();
        Procedural::TerrainConfig tcfg{};
        tcfg.gridResolution = static_cast<u32>(std::clamp(args.value("resolution", 48), 8, 128));
        tcfg.worldSize      = args.value("worldSize", 24.0f);
        tcfg.heightScale    = args.value("heightScale", 3.2f);
        tcfg.noiseFrequency = args.value("noiseFrequency", 0.16f);
        tcfg.seed           = static_cast<u32>(args.value("seed", 1337));

        entt::entity terrainEnt = Procedural::BuildProceduralTerrainEntity(*reg, tcfg);
        u32 scattered = 0;
        if (args.value("runScatter", false)) {
            Procedural::PCGConfig pcfg{};
            pcfg.candidateSamples = static_cast<u32>(std::clamp(args.value("scatterSamples", 120), 10, 500));
            pcfg.minSpacing       = args.value("minSpacing", 1.5f);
            scattered = Procedural::ScatterPCGBiome(*reg, tcfg, pcfg);
        }
        return {
            { "ok", terrainEnt != entt::null },
            { "terrainEntityId", static_cast<u32>(terrainEnt) },
            { "scatteredProps", scattered }
        };
    }

    // 6. playtest_run_and_assert
    if (tool == "playtest_run_and_assert") {
        const std::string action = ToLowerStr(args.value("action", "status"));
        if (action == "start")     EditorContext::SetPlaying(true);
        else if (action == "stop") EditorContext::SetPlaying(false);

        nlohmann::json playerInfo = nullptr;
        u32 aliveEnemies = 0;
        for (auto [e, tag, tr] : reg->view<TagComponent, TransformComponent>().each()) {
            if (tag.name == "Player" || reg->all_of<CharacterControllerComponent>(e)) {
                playerInfo = {
                    { "id", static_cast<u32>(e) },
                    { "position", Vec3ToJson(tr.position) }
                };
                if (const auto* cc = reg->try_get<CharacterControllerComponent>(e)) {
                    playerInfo["isGrounded"] = cc->isGrounded;
                }
                if (const auto* hp = reg->try_get<HealthComponent>(e)) {
                    playerInfo["hp"] = hp->currentHealth;
                    playerInfo["isDead"] = hp->isDead;
                }
            }
            if (reg->all_of<AIAgentComponent>(e)) {
                const auto* hp = reg->try_get<HealthComponent>(e);
                if (!hp || !hp->isDead) ++aliveEnemies;
            }
        }
        return {
            { "ok", true },
            { "isPlaying", EditorContext::IsPlaying() },
            { "fps", ImGui::GetIO().Framerate },
            { "player", playerInfo },
            { "aliveEnemies", aliveEnemies }
        };
    }

    // 7. viewport_capture
    if (tool == "viewport_capture") {
#ifdef _WIN32
        std::string outPath = args.value("outputPath",
            (Core::PathResolver::GetEngineRoot() / "Dist" / "mcp_capture.png").generic_string());
        u32 w = 0, h = 0;
        bool captured = CaptureHwndToBmp(static_cast<HWND>(hwnd), outPath, w, h);
        return {
            { "ok", captured },
            { "path", outPath },
            { "width", w },
            { "height", h }
        };
#else
        return { { "ok", false }, { "error", "Window capture only supported on Windows." } };
#endif
    }

    // 8. project_and_scene_io
    if (tool == "project_and_scene_io") {
        const std::string action = ToLowerStr(args.value("action", ""));
        const std::string path   = args.value("path", "");
        if (action == "load_scene") {
            return { { "ok", EditorContext::LoadScene(path) }, { "path", path } };
        } else if (action == "save_scene") {
            return { { "ok", EditorContext::SaveScene(path) }, { "path", path } };
        } else if (action == "new_scene") {
            EditorContext::NewEmptyScene();
            return { { "ok", true } };
        } else if (action == "undo") {
            EditorContext::Undo();
            return { { "ok", true }, { "canUndo", EditorContext::CanUndo() } };
        } else if (action == "redo") {
            EditorContext::Redo();
            return { { "ok", true }, { "canRedo", EditorContext::CanRedo() } };
        }
        return { { "ok", false }, { "error", "Unknown action. Use: load_scene, save_scene, new_scene, undo, redo." } };
    }

    // 9. package_export
    if (tool == "package_export") {
        const std::string target = ToLowerStr(args.value("target", "webgpu"));
        const std::string outDir = args.value("outputDir",
            (Core::PathResolver::GetEngineRoot() / "Dist" / "StrataWebMCP").generic_string());
        const std::string title  = args.value("title", "StrataGame");
        if (target == "webgpu") {
            auto r = Assets::StrataWebExporter::ExportSceneToWebGPU(reg, outDir, title);
            return { { "ok", r.success }, { "outputDir", r.outputDir }, { "message", r.message } };
        }
        if (target == "windows_exe" || target == "exe" || target == "windows") {
            Assets::PackageConfig cfg{};
            cfg.projectName = title;
            cfg.outputDir   = outDir;
            cfg.windowWidth  = args.value("width", 1280u);
            cfg.windowHeight = args.value("height", 720u);
            cfg.fullscreen   = args.value("fullscreen", false);
            auto rep = Assets::StrataPackager::PackageRegistry(reg, cfg, nullptr);
            return {
                { "ok", rep.success },
                { "outputExePath", rep.outputExePath },
                { "packedAssets", rep.packedAssets },
                { "error", rep.errorMessage }
            };
        }
        return { { "ok", false }, { "error", "Unsupported target. Use 'webgpu' or 'windows_exe'." } };
    }

    // 10. shader_graph_build (create/save PBR .smat.json and apply to target entities in 1 call)
    if (tool == "shader_graph_build") {
        MaterialComponent mc{};
        mc.albedo            = ReadVec3(args.value("albedo", nlohmann::json::array({ 0.8f, 0.8f, 0.8f })), mc.albedo);
        mc.metallic          = args.value("metallic", 0.0f);
        mc.roughness         = args.value("roughness", 0.5f);
        mc.emissive          = ReadVec3(args.value("emissive", nlohmann::json::array({ 0.0f, 0.0f, 0.0f })), mc.emissive);
        mc.emissiveIntensity = args.value("emissiveIntensity", 0.0f);
        mc.albedoMapPath     = args.value("albedoMapPath", "");
        mc.normalMapPath     = args.value("normalMapPath", "");
        mc.uvProjection      = args.value("uvProjection", 0u);
        if (args.contains("uvTiling") && args["uvTiling"].is_array() && args["uvTiling"].size() == 2) {
            mc.uvTiling = Vec2(args["uvTiling"][0].get<f32>(), args["uvTiling"][1].get<f32>());
        }

        const std::string matName = args.value("name", "MCP_Material");
        std::filesystem::path savePath = args.contains("savePath") && !args["savePath"].get<std::string>().empty()
            ? std::filesystem::path(args["savePath"].get<std::string>())
            : (Core::PathResolver::GetContentDir() / "Materials" / (matName + ".smat.json"));
        std::error_code ec;
        if (savePath.has_parent_path()) std::filesystem::create_directories(savePath.parent_path(), ec);
        const bool saved = Assets::MaterialAssetManager::SaveMaterialToFile(mc, savePath.string());

        u32 appliedCount = 0;
        if (args.contains("applyTo") && args["applyTo"].is_array()) {
            EditorContext::PushUndoSnapshot();
            std::unordered_map<std::string, entt::entity> emptyTmp;
            for (const auto& t : args["applyTo"]) {
                entt::entity e = FindEntityByTarget(reg, t, emptyTmp);
                if (e != entt::null && reg->valid(e)) {
                    auto& dst = reg->get_or_emplace<MaterialComponent>(e);
                    dst = mc;
                    ++appliedCount;
                }
            }
        }
        return { { "ok", saved }, { "path", savePath.generic_string() }, { "appliedCount", appliedCount } };
    }

    // 11. geo_graph_build (build/evaluate procedural GeoGraph and spawn instances in 1 call)
    if (tool == "geo_graph_build") {
        EditorContext::PushUndoSnapshot();
        Procedural::GeoGraphAsset g = Procedural::GeoGraphAsset::CreateDefaultStarterGraph();
        g.name = args.value("name", "MCP_GeoGraph");
        for (auto& n : g.nodes) {
            if (n.type == Procedural::GeoNodeType::MeshGrid) {
                n.sizeX   = args.value("sizeX", n.sizeX);
                n.sizeZ   = args.value("sizeZ", n.sizeZ);
                n.subdivX = args.value("subdivX", n.subdivX);
                n.subdivZ = args.value("subdivZ", n.subdivZ);
            } else if (n.type == Procedural::GeoNodeType::SetPositionNoise) {
                n.noiseScale    = args.value("noiseScale", n.noiseScale);
                n.noiseStrength = args.value("noiseStrength", n.noiseStrength);
                n.noiseSeed     = args.value("seed", n.noiseSeed);
            } else if (n.type == Procedural::GeoNodeType::DistributePointsOnFaces) {
                n.pointCount = args.value("pointCount", n.pointCount);
                n.noiseSeed  = args.value("seed", n.noiseSeed);
            } else if (n.type == Procedural::GeoNodeType::InstanceOnPoints) {
                n.minScale = args.value("minScale", n.minScale);
                n.maxScale = args.value("maxScale", n.maxScale);
                if (args.contains("instanceColor")) n.instanceColor = ReadVec3(args["instanceColor"], n.instanceColor);
            }
        }

        const auto geo = g.Evaluate();
        const Vec3 originOffset = ReadVec3(args.value("origin", nlohmann::json::array({ 0.0f, 0.0f, 0.0f })), Vec3::Zero());
        u32 spawned = 0;
        for (size_t i = 0; i < geo.instances.size(); ++i) {
            const auto& inst = geo.instances[i];
            entt::entity e = reg->create();
            auto& tag = reg->emplace<TagComponent>(e);
            tag.name = g.name + "_Inst_" + std::to_string(i);
            tag.tag  = "GeoGraph";
            auto& tr = reg->emplace<TransformComponent>(e);
            tr.position = inst.position + originOffset;
            tr.rotation = inst.rotation;
            tr.scale    = inst.scale;
            auto& mat = reg->emplace<MaterialComponent>(e);
            mat.albedo = inst.color;
            mat.roughness = 0.65f;
            ++spawned;
        }

        std::filesystem::path savePath = Core::PathResolver::GetContentDir() / "GeoGraphs" / (g.name + ".sgeo.json");
        std::error_code ec;
        std::filesystem::create_directories(savePath.parent_path(), ec);
        g.SaveToFile(savePath.string());
        return {
            { "ok", true },
            { "path", savePath.generic_string() },
            { "vertices", geo.vertices.size() },
            { "spawnedInstances", spawned }
        };
    }

    // 12. anim3d_graph_build (create/save .sanim3d.json State Machine + BlendSpace1D + Notifies)
    if (tool == "anim3d_graph_build") {
        Anim::Anim3DGraphAsset g = Anim::Anim3DGraphAsset::CreateDefaultLocomotionGraph();
        g.name = args.value("name", "MCP_3D_Locomotion");
        if (args.contains("notifies") && args["notifies"].is_array()) {
            for (const auto& jn : args["notifies"]) {
                g.notifies.push_back({
                    jn.value("stateId", g.entryStateId),
                    jn.value("timeRatio", 0.5f),
                    jn.value("eventName", "MCP_Notify")
                });
            }
        }
        std::filesystem::path savePath = Core::PathResolver::GetContentDir() / "Animations" / (g.name + ".sanim3d.json");
        std::error_code ec;
        std::filesystem::create_directories(savePath.parent_path(), ec);
        const bool saved = g.SaveToFile(savePath.string());
        return {
            { "ok", saved },
            { "path", savePath.generic_string() },
            { "stateCount", g.states.size() },
            { "transitionCount", g.transitions.size() },
            { "notifyCount", g.notifies.size() }
        };
    }

    // 13. rig_graph_build (create/save StrataHumanoid .sskel.json + procedural .srig.json)
    if (tool == "rig_graph_build") {
        Animation::SkeletonAsset skel = Animation::SkeletonAsset::CreateDefaultStrataHumanoid();
        Animation::RigGraphAsset rig  = Animation::RigGraphAsset::CreateDefaultHumanoidRigGraph();
        rig.name  = args.value("name", "MCP_ProceduralRig");
        skel.name = rig.name + "_Skeleton";

        std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Rigs";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const std::string skelPath = (dir / (skel.name + ".sskel.json")).generic_string();
        const std::string rigPath  = (dir / (rig.name + ".srig.json")).generic_string();
        const bool ok1 = skel.SaveToFile(skelPath);
        const bool ok2 = rig.SaveToFile(rigPath);
        return {
            { "ok", ok1 && ok2 },
            { "skeletonPath", skelPath },
            { "rigGraphPath", rigPath },
            { "boneCount", skel.bones.size() },
            { "nodeCount", rig.nodes.size() }
        };
    }

    // 14. logic_graph_build (declaratively build & save .snc.json Logic Graph and attach to an entity)
    if (tool == "logic_graph_build") {
        LogicGraph::BpGraphData g{};
        const std::string graphName = args.value("name", "MCP_LogicGraph");
        std::unordered_map<std::string, u32> symMap;

        if (args.contains("nodes") && args["nodes"].is_array()) {
            f32 autoX = 40.0f;
            for (const auto& jn : args["nodes"]) {
                const std::string kindStr = ToLowerStr(jn.value("kind", "printstring"));
                LogicGraph::BpNodeKind k = LogicGraph::BpNodeKind::PrintString;
                if (kindStr == "eventbeginplay")             k = LogicGraph::BpNodeKind::EventBeginPlay;
                else if (kindStr == "eventtick")             k = LogicGraph::BpNodeKind::EventTick;
                else if (kindStr == "onsignal")              k = LogicGraph::BpNodeKind::OnSignal;
                else if (kindStr == "emitsignal")            k = LogicGraph::BpNodeKind::EmitSignal;
                else if (kindStr == "delay")                 k = LogicGraph::BpNodeKind::Delay;
                else if (kindStr == "branch")                k = LogicGraph::BpNodeKind::Branch;
                else if (kindStr == "setposition" || kindStr == "setactorlocation") k = LogicGraph::BpNodeKind::SetActorLocation;
                else if (kindStr == "addrotation" || kindStr == "addactorlocalrotation") k = LogicGraph::BpNodeKind::AddActorLocalRotation;
                else if (kindStr == "destroyentity" || kindStr == "destroyactor") k = LogicGraph::BpNodeKind::DestroyActor;
                else if (kindStr == "findentitybyname")      k = LogicGraph::BpNodeKind::FindEntityByName;

                const f32 px = jn.value("x", autoX);
                const f32 py = jn.value("y", 100.0f);
                autoX += 240.0f;
                const u32 nid = LogicGraph::CreateNode(g, k, ImVec2(px, py), jn.value("title", ""));
                if (auto* node = g.FindNode(nid)) {
                    if (jn.contains("strVal"))   node->strVal   = jn["strVal"].get<std::string>();
                    if (jn.contains("floatVal")) node->floatVal = jn["floatVal"].get<f32>();
                    if (jn.contains("vecVal"))   node->vecVal   = ReadVec3(jn["vecVal"], node->vecVal);
                }
                if (jn.contains("id") && jn["id"].is_string()) {
                    symMap[jn["id"].get<std::string>()] = nid;
                }
            }
        }
        if (args.contains("links") && args["links"].is_array()) {
            for (const auto& jl : args["links"]) {
                const std::string fn = jl.value("fromNode", "");
                const std::string tn = jl.value("toNode", "");
                if (symMap.count(fn) && symMap.count(tn)) {
                    LogicGraph::ConnectNodes(g, symMap[fn], jl.value("fromPin", 0u), symMap[tn], jl.value("toPin", 0u));
                }
            }
        }

        std::filesystem::path savePath = Core::PathResolver::GetContentDir() / "Scripts" / (graphName + ".snc.json");
        std::error_code ec;
        std::filesystem::create_directories(savePath.parent_path(), ec);
        const bool saved = LogicGraph::SaveLogicGraphToFile(g, savePath.string());

        bool attached = false;
        if (args.contains("attachTo")) {
            EditorContext::PushUndoSnapshot();
            std::unordered_map<std::string, entt::entity> emptyTmp;
            entt::entity e = FindEntityByTarget(reg, args["attachTo"], emptyTmp);
            if (e != entt::null && reg->valid(e)) {
                auto& nc = reg->get_or_emplace<NodeCodeComponent>(e);
                nc.graphPath = savePath.generic_string();
                nc.enabled   = true;
                attached     = true;
            }
        }
        return {
            { "ok", saved },
            { "path", savePath.generic_string() },
            { "nodeCount", g.nodes.size() },
            { "linkCount", g.links.size() },
            { "attached", attached }
        };
    }

    // 15. vfx_spawn_preset (spawn a real-time 3D/HD-2D StrataFX particle emitter in 1 call)
    if (tool == "vfx_spawn_preset") {
        const std::string preset = args.value("preset", "Campfire");
        const Vec3 pos = ReadVec3(args.value("position", nlohmann::json::array({ 0.0f, 0.5f, 0.0f })), Vec3(0.0f, 0.5f, 0.0f));
        entt::entity e = VfxStudioPanel::SpawnVfxPreset(reg, preset, pos);
        return {
            { "ok", e != entt::null },
            { "entityId", static_cast<u32>(e) },
            { "preset", preset }
        };
    }

    // 16. navmesh_bake (bake 3D terrain & obstacle-aware NavMesh for AI pathfinding)
    if (tool == "navmesh_bake") {
        auto& nav = Gameplay::NavMeshManager::Get().grid;
        if (args.contains("cellSize"))      nav.config.cellSize      = args["cellSize"].get<f32>();
        if (args.contains("maxStepHeight")) nav.config.maxStepHeight = args["maxStepHeight"].get<f32>();
        if (args.contains("agentRadius"))   nav.config.agentRadius   = args["agentRadius"].get<f32>();
        nav.BakeFromRegistry(reg);
        ConsolePanel::LogInfo("[StrataMCP] 3D NavMesh baked: " + std::to_string(nav.walkableCount) + " walkable cells.");
        return {
            { "ok", nav.IsBaked() },
            { "gridW", nav.gridW },
            { "gridH", nav.gridH },
            { "walkableCells", nav.walkableCount }
        };
    }

    // 17. platform_audit_export (validate scene GPU/draw-call/texture budgets for DX12, WebGPU, Meta Quest, Android, iOS)
    if (tool == "platform_audit_export") {
        const auto target = Core::ParsePlatformTarget(args.value("target", "webgpu"));
        const auto report = Core::AuditSceneForPlatform(reg, target);
        nlohmann::json out = report.ToJson();
        out["ok"] = true;
        return out;
    }

    // 18. asset_catalog (list project assets with Piccolo .smeta.json GUIDs & types)
    if (tool == "asset_catalog") {
        namespace fs = std::filesystem;
        const std::string typeFilter = ToLowerStr(args.value("assetType", "all"));
        const size_t limit = static_cast<size_t>(std::clamp(args.value("limit", 120), 1, 500));
        const fs::path root = Core::PathResolver::GetContentDir();
        nlohmann::json items = nlohmann::json::array();
        std::error_code ec;
        if (fs::exists(root, ec)) {
            for (const auto& entry : fs::recursive_directory_iterator(root, ec)) {
                if (!entry.is_regular_file()) continue;
                const std::string fn = entry.path().filename().string();
                if (fn.ends_with(".smeta.json")) continue;
                const std::string atype = Assets::AssetMeta::DetectAssetType(entry.path());
                if (typeFilter != "all" && ToLowerStr(atype) != typeFilter) continue;
                const std::string rel = fs::relative(entry.path(), root, ec).generic_string();
                items.push_back({
                    { "path", entry.path().generic_string() },
                    { "relativePath", rel },
                    { "assetType", atype },
                    { "bytes", entry.file_size(ec) },
                    { "guid", Assets::AssetMeta::HashPathToGuid(rel) }
                });
                if (items.size() >= limit) break;
            }
        }
        return { { "ok", true }, { "contentDir", root.generic_string() }, { "count", items.size() }, { "assets", items } };
    }

    // 19. asset_import_pipeline (zero-dialog import of .fbx/.glb/.vrm/.obj + .smeta.json + spawn)
    if (tool == "asset_import_pipeline") {
        const std::string srcPath = args.value("path", "");
        if (srcPath.empty() || !std::filesystem::exists(srcPath)) {
            return { { "ok", false }, { "error", "Source asset file not found: " + srcPath } };
        }
        auto meta = Assets::AssetMeta::LoadOrCreate(std::filesystem::path(srcPath));
        const bool spawn = args.value("spawnInScene", true);
        bool spawned = false;
        if (spawn) spawned = EditorContext::SpawnGltfModel(srcPath);
        return {
            { "ok", true },
            { "guid", meta.guid },
            { "assetType", meta.assetType },
            { "isVrmHumanoid", meta.isVrmHumanoid },
            { "spawned", spawned }
        };
    }

    // 20. lighting_and_sky_configure (physical sky, sun azimuth, fog, exposure, bloom)
    if (tool == "lighting_and_sky_configure") {
        auto& atmo = Renderer::GetGlobalAtmosphereSettings();
        auto& pp   = Renderer::GetGlobalPostProcessSettings();
        if (args.contains("physicalSky"))     atmo.physicalSkyEnabled = args["physicalSky"].get<bool>();
        if (args.contains("enableFog"))       atmo.fogEnabled         = args["enableFog"].get<bool>();
        if (args.contains("fogDensity"))      atmo.fogDensity         = args["fogDensity"].get<f32>();
        if (args.contains("sunAzimuthDeg"))   atmo.sunAzimuthDeg      = args["sunAzimuthDeg"].get<f32>();
        if (args.contains("exposure"))        pp.exposure             = args["exposure"].get<f32>();
        if (args.contains("bloomIntensity"))  pp.bloomIntensity       = args["bloomIntensity"].get<f32>();
        return {
            { "ok", true },
            { "physicalSky", atmo.physicalSkyEnabled },
            { "fogEnabled", atmo.fogEnabled },
            { "exposure", pp.exposure },
            { "bloomIntensity", pp.bloomIntensity }
        };
    }

    // 21. sprite2d_and_anim_build (create/save .sflip.json with Pixel Scale Lock & Pixel-Perfect)
    if (tool == "sprite2d_and_anim_build") {
        Sprites::FlipbookAsset fb{};
        fb.name          = args.value("name", "MCP_Sprite2D");
        fb.texturePath   = args.value("texturePath", "");
        fb.gridCols      = args.value("gridCols", 4u);
        fb.gridRows      = args.value("gridRows", 1u);
        fb.pixelsPerUnit = args.value("pixelsPerUnit", 16.0f);

        Sprites::FlipbookClip idle{};
        idle.name           = "Idle";
        idle.fps            = args.value("fps", 8.0f);
        idle.loop           = true;
        idle.autoPixelScale = args.value("autoPixelScale", true);
        idle.frames         = Sprites::SliceGridFrames(fb.gridCols, fb.gridRows, 0u, fb.gridCols * fb.gridRows, idle.fps);
        fb.clips.push_back(std::move(idle));

        std::filesystem::path savePath = Core::PathResolver::GetContentDir() / "Sprites" / (fb.name + ".sflip.json");
        std::error_code ec;
        std::filesystem::create_directories(savePath.parent_path(), ec);
        const bool saved = Sprites::SaveFlipbookToFile(fb, savePath.string());
        return { { "ok", saved }, { "path", savePath.generic_string() }, { "clipCount", fb.clips.size() } };
    }

    // 22. gi_bake_control (toggle Strata-GI Cascades vs CWBVH Software RT GI + intensity/radius)
    if (tool == "gi_bake_control") {
        if (auto* vp = EditorContext::GetViewportPanel()) {
            auto& sr = vp->GetSceneRenderer();
            if (args.contains("enabled"))   sr.strataGiEnabled   = args["enabled"].get<bool>();
            if (args.contains("mode"))      sr.strataGiMode      = args["mode"].get<int>(); // 0=Cascades, 1=CWBVH
            if (args.contains("intensity")) sr.strataGiIntensity = args["intensity"].get<f32>();
            if (args.contains("radius"))    sr.strataGiRadius    = args["radius"].get<f32>();
            return {
                { "ok", true },
                { "enabled", sr.strataGiEnabled },
                { "mode", sr.strataGiMode },
                { "intensity", sr.strataGiIntensity },
                { "radius", sr.strataGiRadius }
            };
        }
        return { { "ok", false }, { "error", "ViewportPanel not initialized." } };
    }

    // 24. asset_registry_query (Phase 6: query GUID-indexed Content/ assets by kind)
    if (tool == "asset_registry_query") {
        auto& ar = Assets::AssetRegistry::Get();
        if (args.value("refresh", false)) ar.ScanDirectory(Core::PathResolver::GetContentDir());
        const std::string kindFilter = args.value("kind", "");
        nlohmann::json items = nlohmann::json::array();
        auto addList = [&](const std::vector<Assets::AssetRecord>& list) {
            for (const auto& r : list) {
                items.push_back({ { "guid", r.guid }, { "name", r.name }, { "kind", Assets::AssetKindName(r.kind) }, { "path", r.absolutePath } });
            }
        };
        if (kindFilter == "AnimConstruct") addList(ar.GetByKind(Assets::AssetKind::AnimConstruct));
        else if (kindFilter == "AnimClip") addList(ar.GetByKind(Assets::AssetKind::AnimClip));
        else if (kindFilter == "Material") addList(ar.GetByKind(Assets::AssetKind::Material));
        else addList(ar.GetAnimationSources());
        return { { "ok", true }, { "totalIndexed", ar.Count() }, { "count", items.size() }, { "assets", items } };
    }

    // 25. ocean_configure_and_spawn (Phase 6: spawn/configure Mathematical JONSWAP/Gerstner Ocean + Buoyancy)
    if (tool == "ocean_configure_and_spawn") {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return { { "ok", false }, { "error", "No active registry." } };
        auto& ocean = Procedural::StrataOceanSystem::Get();
        if (args.contains("preset"))      ocean.ApplyPreset(args["preset"].get<int>());
        if (args.contains("windSpeed"))   ocean.config.windSpeed = args["windSpeed"].get<f32>();
        if (args.contains("choppiness"))  ocean.config.choppiness = args["choppiness"].get<f32>();
        if (args.contains("waterLevelY")) ocean.config.waterLevelY = args["waterLevelY"].get<f32>();
        ocean.RebuildSpectrum();
        auto e = ocean.SpawnOrRebuildOcean(*reg);
        if (args.value("spawnBuoyantCrate", false)) ocean.SpawnBuoyantProp(*reg, 0.0f, 0.0f);
        return { { "ok", e != entt::null }, { "entityId", static_cast<u32>(entt::to_integral(e)) }, { "windSpeed", ocean.config.windSpeed } };
    }

    // 26. anim_construct_attach (Phase 6: attach AnimConstruct + .glb/.fbx/.bvh/.sanim.json to entity by name)
    if (tool == "anim_construct_attach") {
        auto* reg = EditorContext::GetRegistry();
        const std::string targetName = args.value("entityName", "");
        const std::string animPath   = args.value("path", "");
        if (!reg || targetName.empty()) return { { "ok", false }, { "error", "Missing entityName or registry." } };
        entt::entity found = entt::null;
        for (auto [e, tag] : reg->view<TagComponent>().each()) {
            if (tag.name == targetName) { found = e; break; }
        }
        if (found == entt::null) return { { "ok", false }, { "error", "Entity not found: " + targetName } };
        auto& ac = reg->get_or_emplace<AnimConstructComponent>(found);
        ac.enabled             = true;
        ac.playInEditor        = args.value("playInEditor", true);
        ac.enableFootLockIK    = args.value("footLockIK", true);
        ac.enableSpringInertia = args.value("springInertia", true);
        if (!animPath.empty()) {
            std::string low = animPath;
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (low.size() >= 20 && low.compare(low.size() - 20, 20, ".sanimconstruct.json") == 0) {
                ac.constructPath = animPath;
            } else if (low.size() >= 11 && low.compare(low.size() - 11, 11, ".sanim.json") == 0) {
                ac.directClipPath = animPath;
            } else {
                const auto skel = Gameplay::AnimationRuntimeSystem::Get().ResolveCharacterSkeleton(reg, found);
                Animation::StrataAnimClip retargeted{};
                auto rep = Assets::StrataRetargeter::RetargetFile(animPath, skel, retargeted, 30.0f);
                if (!rep.success) return { { "ok", false }, { "error", rep.message } };
                Assets::StrataRetargeter::ApplyOneEuroFilterToClip(retargeted, 1.4f, 0.08f);
                std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                const std::string saved = (dir / (retargeted.name + ".sanim.json")).generic_string();
                retargeted.SaveToFile(saved);
                ac.directClipPath = saved;
            }
        }
        Gameplay::AnimationRuntimeSystem::Get().InvalidateEntity(found);
        return { { "ok", true }, { "entity", targetName }, { "constructPath", ac.constructPath }, { "directClipPath", ac.directClipPath } };
    }

    // 27. shader_hot_reload (Phase 6: force live HLSL shader reload via MCP)
    if (tool == "shader_hot_reload") {
        Renderer::SceneRenderer::RequestForceShaderReload();
        return { { "ok", true }, { "message", "Triggered live HLSL shader reload." } };
    }

    // 23. plugins_manage (list all native modules & toggle optional plugins per project)
    if (tool == "plugins_manage") {
        auto& pm = Core::PluginManager::Get();
        const std::string action = ToLowerStr(args.value("action", "list"));
        if (action == "enable" || action == "disable") {
            const std::string pid = args.value("pluginId", "");
            const bool ok = pm.SetEnabled(pid, action == "enable");
            if (ok) pm.SaveProjectPluginState((Core::PathResolver::GetProjectRoot() / "strata_plugins.json").string());
            return { { "ok", ok }, { "pluginId", pid }, { "enabled", pm.IsEnabled(pid) } };
        }
        return { { "ok", true }, { "plugins", pm.ToJson() } };
    }

    // 24. auto_rig_mesh (Mixamo-style Geodesic Voxel Binding 22-bone StrataHumanoid auto-rigger)
    if (tool == "auto_rig_mesh") {
        const std::string entName = args.value("entity", "");
        std::unordered_map<std::string, entt::entity> emptyTmp;
        entt::entity target = FindEntityByTarget(reg, args.value("entity", nlohmann::json(nullptr)), emptyTmp);
        if (target == entt::null) {
            return { { "ok", false }, { "error", "Entity not found: " + entName } };
        }

        const Mat4 world = ComputeEntityWorldMatrix(*reg, target);
        auto xform = [&](const Vec3& p) {
            return Vec3(
                world.m[0] * p.x + world.m[4] * p.y + world.m[8]  * p.z + world.m[12],
                world.m[1] * p.x + world.m[5] * p.y + world.m[9]  * p.z + world.m[13],
                world.m[2] * p.x + world.m[6] * p.y + world.m[10] * p.z + world.m[14]);
        };

        std::vector<Vec3> verts;
        std::vector<u32>  inds;
        Vec3 bmin(-0.5f, 0.0f, -0.3f), bmax(0.5f, 1.8f, 0.3f);
        if (const auto* mc = reg->try_get<MeshComponent>(target)) {
            Vec3 w0 = xform(mc->hasBounds ? mc->boundsMin : Vec3(-0.5f, 0.0f, -0.3f));
            Vec3 w1 = xform(mc->hasBounds ? mc->boundsMax : Vec3( 0.5f, 1.8f,  0.3f));
            bmin = Vec3(std::min(w0.x, w1.x), std::min(w0.y, w1.y), std::min(w0.z, w1.z));
            bmax = Vec3(std::max(w0.x, w1.x), std::max(w0.y, w1.y), std::max(w0.z, w1.z));
            verts.reserve(mc->cpuVertices.size());
            for (const auto& v : mc->cpuVertices) verts.push_back(xform(v));
            inds = mc->cpuIndices;
        }

        auto lm = Animation::AutoRigLandmarks::AutoDetectFromBounds(bmin, bmax);
        if (args.contains("landmarks") && args["landmarks"].is_object()) {
            const auto& jlm = args["landmarks"];
            if (jlm.contains("chin"))       lm.chin       = ReadVec3(jlm["chin"], lm.chin);
            if (jlm.contains("groin"))      lm.groin      = ReadVec3(jlm["groin"], lm.groin);
            if (jlm.contains("leftWrist"))  lm.leftWrist  = ReadVec3(jlm["leftWrist"], lm.leftWrist);
            if (jlm.contains("leftElbow"))  lm.leftElbow  = ReadVec3(jlm["leftElbow"], lm.leftElbow);
            if (jlm.contains("leftKnee"))   lm.leftKnee   = ReadVec3(jlm["leftKnee"], lm.leftKnee);
            if (jlm.contains("leftAnkle"))  lm.leftAnkle  = ReadVec3(jlm["leftAnkle"], lm.leftAnkle);
            lm.mirrorX = jlm.value("mirrorX", true);
            lm.EnforceSymmetryFromLeft();
        }

        Animation::AutoRigSettings cfg{};
        cfg.voxelResolution  = args.value("voxelResolution", 48u);
        cfg.smoothIterations = args.value("smoothIterations", 4u);
        cfg.falloffPower     = args.value("falloffPower", 3.5f);

        const std::string rigName = entName + "_AutoRig";
        if (verts.empty()) {
            verts = Animation::StrataAutoRigger::BuildHumanoidSkeleton(lm, rigName).ComputeWorldPositions(Vec3::Zero());
        }

        auto res = Animation::StrataAutoRigger::AutoRigMesh(verts, inds, lm, cfg, rigName);
        std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Rigs";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const std::string skelPath = (dir / (rigName + ".sskel.json")).generic_string();
        const std::string skinPath = (dir / (rigName + ".sskin.json")).generic_string();
        if (res.success) {
            res.skeleton.SaveToFile(skelPath);
            res.SaveSkinWeightsJson(skinPath);
        }
        return {
            { "ok", res.success },
            { "skeletonPath", skelPath },
            { "skinWeightsPath", skinPath },
            { "boneCount", res.skeleton.bones.size() },
            { "vertexCount", res.vertexWeights.size() },
            { "occupiedVoxels", res.occupiedVoxels },
            { "durationMs", res.durationMs }
        };
    }

    return { { "ok", false }, { "error", "Unknown StrataMCP tool: " + tool } };
}

} // namespace StrataEngine
