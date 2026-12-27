#include "Editor/StrataMcpBridge.hpp"

#include "Assets/StrataWebExporter.hpp"
#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Procedural/ProceduralTerrainAndPCG.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "EditorUI/panels/ViewportPanel.hpp"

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
#pragma comment(lib, "ws2_32.lib")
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
// Saves the editor window client area as an uncompressed 24-bit BMP (zero external libs, zero DX12 hazard).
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

    BITMAPINFOHEADER bih{};
    bih.biSize        = sizeof(BITMAPINFOHEADER);
    bih.biWidth       = w;
    bih.biHeight      = h;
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

    std::ofstream f(outPath, std::ios::binary);
    if (!f.is_open()) return false;

    BITMAPFILEHEADER bfh{};
    bfh.bfType    = 0x4D42; // 'BM'
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    bfh.bfSize    = bfh.bfOffBits + imgBytes;

    f.write(reinterpret_cast<const char*>(&bfh), sizeof(bfh));
    f.write(reinterpret_cast<const char*>(&bih), sizeof(bih));
    f.write(reinterpret_cast<const char*>(pixels.data()), static_cast<std::streamsize>(imgBytes));
    outW = static_cast<u32>(w);
    outH = static_cast<u32>(h);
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
            (Core::PathResolver::GetEngineRoot() / "Dist" / "mcp_capture.bmp").generic_string());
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
        return { { "ok", false }, { "error", "Unsupported target. Currently supported via MCP: webgpu." } };
    }

    return { { "ok", false }, { "error", "Unknown StrataMCP tool: " + tool } };
}

} // namespace StrataEngine
