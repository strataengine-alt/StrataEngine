// StrataMCP — Native C++20 Model Context Protocol (MCP) stdio server for StrataEngine
// Bridges any MCP client (Antigravity, Claude Desktop/Code, Cursor, Windsurf) directly
// to the embedded StrataMcpBridge TCP server (127.0.0.1:47712) inside StrataEditor.exe.

#include <nlohmann/json.hpp>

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
#include <io.h>
#include <fcntl.h>
#pragma comment(lib, "ws2_32.lib")
#endif

#include <cstdint>
#include <iostream>
#include <string>

using json = nlohmann::json;

namespace {

constexpr uint16_t kDefaultPort = 47712;

json BuildToolsList() {
    return json::array({
        {
            { "name", "engine_status_and_schema" },
            { "description", "Get active project, scene status, entity count, FPS, Play/Edit state, Undo/Redo state, and supported ECS component names in one call." },
            { "inputSchema", { { "type", "object" }, { "properties", json::object() } } }
        },
        {
            { "name", "scene_query" },
            { "description", "Query entities in the active StrataEngine scene with optional tag/name filters and compact field projection to save tokens." },
            { "inputSchema", {
                { "type", "object" },
                { "properties", {
                    { "tag", { { "type", "string" }, { "description", "Exact TagComponent.tag filter" } } },
                    { "nameContains", { { "type", "string" }, { "description", "Case-insensitive substring match on entity name" } } },
                    { "fields", { { "type", "array" }, { "items", { { "type", "string" } } }, { "description", "Subset of: transform, material, light, camera, collider, health, all" } } },
                    { "limit", { { "type", "integer" }, { "default", 100 } } }
                } }
            } }
        },
        {
            { "name", "entity_batch_mutate" },
            { "description", "Create, update, reparent, or delete multiple entities and components atomically in a single Undo transaction (zero UI clicking)." },
            { "inputSchema", {
                { "type", "object" },
                { "properties", {
                    { "operations", {
                        { "type", "array" },
                        { "items", {
                            { "type", "object" },
                            { "properties", {
                                { "op", { { "type", "string" }, { "enum", { "create", "update", "delete" } } } },
                                { "tempId", { { "type", "string" } } },
                                { "name", { { "type", "string" } } },
                                { "target", { { "description", "Entity ID (int) or exact name (string) or earlier tempId" } } },
                                { "parent", { { "description", "Optional parent entity ID, name, or tempId" } } },
                                { "components", { { "type", "object" }, { "description", "Component patches: tag, transform, material, light, camera, collider, rigidBody, health, aiAgent" } } }
                            } },
                            { "required", { "op" } }
                        } }
                    } }
                } },
                { "required", { "operations" } }
            } }
        },
        {
            { "name", "console_read_logs" },
            { "description", "Read recent StrataEngine ConsolePanel logs filtered by severity (all, info, warning, error)." },
            { "inputSchema", {
                { "type", "object" },
                { "properties", {
                    { "maxCount", { { "type", "integer" }, { "default", 40 } } },
                    { "level", { { "type", "string" }, { "enum", { "all", "info", "warning", "error" } }, { "default", "all" } } }
                } }
            } }
        },
        {
            { "name", "terrain_and_scatter" },
            { "description", "Generate or update a procedural FBM terrain with world-space UVs and optional PCG biome scatter in a single call." },
            { "inputSchema", {
                { "type", "object" },
                { "properties", {
                    { "resolution", { { "type", "integer" }, { "default", 48 } } },
                    { "worldSize", { { "type", "number" }, { "default", 24.0 } } },
                    { "heightScale", { { "type", "number" }, { "default", 3.2 } } },
                    { "noiseFrequency", { { "type", "number" }, { "default", 0.16 } } },
                    { "seed", { { "type", "integer" }, { "default", 1337 } } },
                    { "runScatter", { { "type", "boolean" }, { "default", false } } },
                    { "scatterSamples", { { "type", "integer" }, { "default", 120 } } },
                    { "minSpacing", { { "type", "number" }, { "default", 1.5 } } }
                } }
            } }
        },
        {
            { "name", "playtest_run_and_assert" },
            { "description", "Start/stop Play Mode or query live gameplay state (Player position/grounded/HP, alive enemy count, FPS)." },
            { "inputSchema", {
                { "type", "object" },
                { "properties", {
                    { "action", { { "type", "string" }, { "enum", { "status", "start", "stop" } }, { "default", "status" } } }
                } }
            } }
        },
        {
            { "name", "viewport_capture" },
            { "description", "Capture the live StrataEditor viewport window to a BMP image file on disk for visual inspection." },
            { "inputSchema", {
                { "type", "object" },
                { "properties", {
                    { "outputPath", { { "type", "string" }, { "description", "Optional absolute path for the captured image" } } }
                } }
            } }
        },
        {
            { "name", "project_and_scene_io" },
            { "description", "Load or save a .strata.json scene, create a new empty scene, or trigger transactional Undo/Redo." },
            { "inputSchema", {
                { "type", "object" },
                { "properties", {
                    { "action", { { "type", "string" }, { "enum", { "load_scene", "save_scene", "new_scene", "undo", "redo" } } } },
                    { "path", { { "type", "string" } } }
                } },
                { "required", { "action" } }
            } }
        },
        {
            { "name", "package_export" },
            { "description", "Export the current scene without UI modals (currently supports target='webgpu' browser bundle)." },
            { "inputSchema", {
                { "type", "object" },
                { "properties", {
                    { "target", { { "type", "string" }, { "enum", { "webgpu" } }, { "default", "webgpu" } } },
                    { "outputDir", { { "type", "string" } } },
                    { "title", { { "type", "string" }, { "default", "StrataGame" } } }
                } }
            } }
        }
    });
}

json ForwardToEditor(const std::string& toolName, const json& args, uint16_t port) {
#ifdef _WIN32
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        return { { "ok", false }, { "error", "Failed to create TCP client socket." } };
    }

    DWORD timeoutMs = 15000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s);
        return {
            { "ok", false },
            { "error", "Could not connect to StrataEditor on 127.0.0.1:" + std::to_string(port) +
                       ". Please open StrataEditor.exe first." }
        };
    }

    const std::string payload = json({ { "tool", toolName }, { "args", args } }).dump() + "\n";
    send(s, payload.data(), static_cast<int>(payload.size()), 0);

    std::string reply;
    char buf[4096];
    for (;;) {
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        reply.append(buf, static_cast<size_t>(n));
        if (reply.find('\n') != std::string::npos) break;
    }
    closesocket(s);

    try {
        return json::parse(reply);
    } catch (const std::exception& ex) {
        return { { "ok", false }, { "error", std::string("Invalid reply from StrataEditor: ") + ex.what() } };
    }
#else
    (void)toolName; (void)args; (void)port;
    return { { "ok", false }, { "error", "Windows TCP bridge required." } };
#endif
}

void WriteStdioMessage(const json& msg) {
    const std::string line = msg.dump();
    std::cout << line << "\n" << std::flush;
}

} // namespace

int main() {
#ifdef _WIN32
    _setmode(_fileno(stdin),  _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif

    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;

        json req;
        try {
            req = json::parse(line);
        } catch (...) {
            continue;
        }

        const std::string method = req.value("method", "");
        const bool hasId = req.contains("id") && !req["id"].is_null();
        const json id = hasId ? req["id"] : json(nullptr);

        if (method == "initialize") {
            WriteStdioMessage({
                { "jsonrpc", "2.0" },
                { "id", id },
                { "result", {
                    { "protocolVersion", "2024-11-05" },
                    { "capabilities", { { "tools", { { "listChanged", false } } } } },
                    { "serverInfo", { { "name", "strata-mcp" }, { "version", "0.1.0" } } }
                } }
            });
        } else if (method == "notifications/initialized") {
            // Notification: no response
        } else if (method == "ping") {
            if (hasId) WriteStdioMessage({ { "jsonrpc", "2.0" }, { "id", id }, { "result", json::object() } });
        } else if (method == "tools/list") {
            WriteStdioMessage({
                { "jsonrpc", "2.0" },
                { "id", id },
                { "result", { { "tools", BuildToolsList() } } }
            });
        } else if (method == "tools/call") {
            const auto params = req.value("params", json::object());
            const std::string toolName = params.value("name", "");
            const json toolArgs = params.value("arguments", json::object());

            json result = ForwardToEditor(toolName, toolArgs, kDefaultPort);
            const bool isError = !result.value("ok", false);

            WriteStdioMessage({
                { "jsonrpc", "2.0" },
                { "id", id },
                { "result", {
                    { "content", json::array({ { { "type", "text" }, { "text", result.dump(2) } } }) },
                    { "isError", isError }
                } }
            });
        } else if (hasId) {
            WriteStdioMessage({
                { "jsonrpc", "2.0" },
                { "id", id },
                { "error", { { "code", -32601 }, { "message", "Method not found: " + method } } }
            });
        }
    }

#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}
