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
    static const char* kToolsJson = R"JSON([
  {
    "name": "engine_status_and_schema",
    "description": "Get active project, scene status, entity count, FPS, draw calls, Play/Edit state, Undo/Redo state, and supported ECS component names in one call.",
    "inputSchema": { "type": "object", "properties": {} }
  },
  {
    "name": "scene_query",
    "description": "Query entities in the active StrataEngine scene with optional tag/name filters and compact field projection to save tokens.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "tag": { "type": "string", "description": "Exact TagComponent.tag filter" },
        "nameContains": { "type": "string", "description": "Case-insensitive substring match on entity name" },
        "fields": { "type": "array", "items": { "type": "string" }, "description": "Subset of: transform, material, light, camera, collider, health, all" },
        "limit": { "type": "integer", "default": 100 }
      }
    }
  },
  {
    "name": "entity_batch_mutate",
    "description": "Create, update, reparent, or delete multiple entities and components atomically in a single Undo transaction (zero UI clicking).",
    "inputSchema": {
      "type": "object",
      "properties": {
        "operations": {
          "type": "array",
          "items": {
            "type": "object",
            "properties": {
              "op": { "type": "string", "enum": ["create", "update", "delete"] },
              "tempId": { "type": "string" },
              "name": { "type": "string" },
              "target": { "description": "Entity ID (int), exact name (string), or earlier tempId" },
              "parent": { "description": "Optional parent entity ID, name, or tempId" },
              "components": { "type": "object", "description": "Component patches: tag, transform, material, light, camera, collider, rigidBody, health, aiAgent" }
            },
            "required": ["op"]
          }
        }
      },
      "required": ["operations"]
    }
  },
  {
    "name": "console_read_logs",
    "description": "Read recent StrataEngine ConsolePanel logs filtered by severity (all, info, warning, error).",
    "inputSchema": {
      "type": "object",
      "properties": {
        "maxCount": { "type": "integer", "default": 40 },
        "level": { "type": "string", "enum": ["all", "info", "warning", "error"], "default": "all" }
      }
    }
  },
  {
    "name": "terrain_and_scatter",
    "description": "Generate or update a procedural FBM terrain with world-space UVs and optional PCG biome scatter in a single call.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "resolution": { "type": "integer", "default": 48 },
        "worldSize": { "type": "number", "default": 24.0 },
        "heightScale": { "type": "number", "default": 3.2 },
        "noiseFrequency": { "type": "number", "default": 0.16 },
        "seed": { "type": "integer", "default": 1337 },
        "runScatter": { "type": "boolean", "default": false },
        "scatterSamples": { "type": "integer", "default": 120 },
        "minSpacing": { "type": "number", "default": 1.5 }
      }
    }
  },
  {
    "name": "playtest_run_and_assert",
    "description": "Start/stop Play Mode or query live gameplay state (Player position/grounded/HP, alive enemy count, FPS).",
    "inputSchema": {
      "type": "object",
      "properties": {
        "action": { "type": "string", "enum": ["status", "start", "stop"], "default": "status" }
      }
    }
  },
  {
    "name": "viewport_capture",
    "description": "Capture the live StrataEditor viewport window to a BMP image file on disk for visual inspection.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "outputPath": { "type": "string", "description": "Optional absolute path for the captured image" }
      }
    }
  },
  {
    "name": "project_and_scene_io",
    "description": "Load or save a .strata.json scene, create a new empty scene, or trigger transactional Undo/Redo.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "action": { "type": "string", "enum": ["load_scene", "save_scene", "new_scene", "undo", "redo"] },
        "path": { "type": "string" }
      },
      "required": ["action"]
    }
  },
  {
    "name": "package_export",
    "description": "Export the current scene without UI modals (supports target='webgpu' browser bundle or target='windows_exe' standalone executable).",
    "inputSchema": {
      "type": "object",
      "properties": {
        "target": { "type": "string", "enum": ["webgpu", "windows_exe"], "default": "webgpu" },
        "outputDir": { "type": "string" },
        "title": { "type": "string", "default": "StrataGame" },
        "width": { "type": "integer", "default": 1280 },
        "height": { "type": "integer", "default": 720 },
        "fullscreen": { "type": "boolean", "default": false }
      }
    }
  },
  {
    "name": "shader_graph_build",
    "description": "Create and save a reusable PBR .smat.json material and optionally apply it to target entities in one atomic Undo step.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "name": { "type": "string", "default": "MCP_Material" },
        "albedo": { "type": "array", "items": { "type": "number" } },
        "metallic": { "type": "number", "default": 0.0 },
        "roughness": { "type": "number", "default": 0.5 },
        "emissive": { "type": "array", "items": { "type": "number" } },
        "emissiveIntensity": { "type": "number", "default": 0.0 },
        "albedoMapPath": { "type": "string" },
        "normalMapPath": { "type": "string" },
        "uvProjection": { "type": "integer", "default": 0 },
        "uvTiling": { "type": "array", "items": { "type": "number" } },
        "applyTo": { "type": "array", "description": "Entity IDs or names to assign this material to" }
      }
    }
  },
  {
    "name": "geo_graph_build",
    "description": "Build, save (.sgeo.json), and evaluate a procedural Geo Graph (Grid + Noise Field + Scatter + Instance) directly into the scene.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "name": { "type": "string", "default": "MCP_GeoGraph" },
        "sizeX": { "type": "number", "default": 18.0 },
        "sizeZ": { "type": "number", "default": 18.0 },
        "noiseScale": { "type": "number", "default": 0.22 },
        "noiseStrength": { "type": "number", "default": 1.6 },
        "pointCount": { "type": "integer", "default": 18 },
        "minScale": { "type": "number", "default": 0.55 },
        "maxScale": { "type": "number", "default": 1.35 },
        "seed": { "type": "integer", "default": 42 },
        "origin": { "type": "array", "items": { "type": "number" } },
        "instanceColor": { "type": "array", "items": { "type": "number" } }
      }
    }
  },
  {
    "name": "anim3d_graph_build",
    "description": "Create and save a 3D Animation State Machine (.sanim3d.json) with BlendSpace1D, Inertialization transitions, and Anim Notifies.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "name": { "type": "string", "default": "MCP_3D_Locomotion" },
        "notifies": {
          "type": "array",
          "items": {
            "type": "object",
            "properties": {
              "stateId": { "type": "integer" },
              "timeRatio": { "type": "number" },
              "eventName": { "type": "string" }
            }
          }
        }
      }
    }
  },
  {
    "name": "rig_graph_build",
    "description": "Create and save a StrataHumanoid skeleton (.sskel.json) and procedural Rig Graph (.srig.json) with Two-Bone IK, Look-At, Foot Placement, and Spring Bones.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "name": { "type": "string", "default": "MCP_ProceduralRig" }
      }
    }
  },
  {
    "name": "logic_graph_build",
    "description": "Declaratively create and save a Logic Graph (.snc.json) with nodes and pin links, and optionally attach it to a scene entity.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "name": { "type": "string", "default": "MCP_LogicGraph" },
        "attachTo": { "description": "Optional entity ID or name to attach NodeCodeComponent to" },
        "nodes": {
          "type": "array",
          "items": {
            "type": "object",
            "properties": {
              "id": { "type": "string" },
              "kind": { "type": "string", "description": "EventBeginPlay, EventTick, OnSignal, EmitSignal, Delay, Branch, PrintString, SetActorLocation, AddActorLocalRotation, DestroyActor, FindEntityByName" },
              "title": { "type": "string" },
              "strVal": { "type": "string" },
              "floatVal": { "type": "number" },
              "vecVal": { "type": "array", "items": { "type": "number" } }
            }
          }
        },
        "links": {
          "type": "array",
          "items": {
            "type": "object",
            "properties": {
              "fromNode": { "type": "string" },
              "fromPin": { "type": "integer", "default": 0 },
              "toNode": { "type": "string" },
              "toPin": { "type": "integer", "default": 0 }
            }
          }
        }
      }
    }
  },
  {
    "name": "vfx_spawn_preset",
    "description": "Spawn a live 3D/HD-2D StrataFX particle emitter preset (Campfire, Electric Sparks, Magic Aura, Smoke Plume, Healing Fountain, Hit Burst).",
    "inputSchema": {
      "type": "object",
      "properties": {
        "preset": { "type": "string", "enum": ["Campfire", "Electric Sparks", "Magic Aura", "Smoke Plume", "Healing Fountain", "Hit Burst"], "default": "Campfire" },
        "position": { "type": "array", "items": { "type": "number" } }
      }
    }
  },
  {
    "name": "navmesh_bake",
    "description": "Bake the 3D terrain-aware and slope-aware NavMesh for Enemy AI pathfinding and crowd avoidance.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "cellSize": { "type": "number", "default": 0.85 },
        "maxStepHeight": { "type": "number", "default": 0.65 },
        "agentRadius": { "type": "number", "default": 0.45 }
      }
    }
  },
  {
    "name": "platform_audit_export",
    "description": "Audit the active scene against target platform budgets (draw calls, triangles, texture formats, OpenXR/Quest/Mobile/WebGPU readiness).",
    "inputSchema": {
      "type": "object",
      "properties": {
        "target": { "type": "string", "enum": ["windows", "webgpu", "quest", "android", "ios"], "default": "webgpu" }
      }
    }
  },
  {
    "name": "asset_catalog",
    "description": "List all project assets with Piccolo .smeta.json stable 64-bit GUIDs, types, and file sizes in one call.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "assetType": { "type": "string", "default": "all" },
        "limit": { "type": "integer", "default": 120 }
      }
    }
  },
  {
    "name": "asset_import_pipeline",
    "description": "Import .fbx, .glb, .gltf, .vrm, or .obj without Win32 dialogs, generate .smeta.json GUID metadata, optimize with meshoptimizer, and optionally spawn into the scene.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "path": { "type": "string" },
        "spawnInScene": { "type": "boolean", "default": true }
      },
      "required": ["path"]
    }
  },
  {
    "name": "lighting_and_sky_configure",
    "description": "Configure physical sky, time of day (hours), height fog, exposure, and bloom in a single call.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "timeOfDayHours": { "type": "number" },
        "physicalSky": { "type": "boolean" },
        "enableFog": { "type": "boolean" },
        "fogDensity": { "type": "number" },
        "exposure": { "type": "number" },
        "bloomIntensity": { "type": "number" }
      }
    }
  },
  {
    "name": "sprite2d_and_anim_build",
    "description": "Create and save a 2D/HD-2D Flipbook asset (.sflip.json) with Pixel Scale Lock (autoPixelScale) and grid slicing.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "name": { "type": "string", "default": "MCP_Sprite2D" },
        "texturePath": { "type": "string" },
        "gridCols": { "type": "integer", "default": 4 },
        "gridRows": { "type": "integer", "default": 1 },
        "fps": { "type": "number", "default": 8.0 },
        "pixelsPerUnit": { "type": "number", "default": 16.0 },
        "autoPixelScale": { "type": "boolean", "default": true }
      }
    }
  },
  {
    "name": "gi_bake_control",
    "description": "Configure Strata-GI mode (0=Legacy 2.5D Radiance Cascades, 1=CWBVH Software RT GI), intensity, and radius.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "enabled": { "type": "boolean" },
        "mode": { "type": "integer", "enum": [0, 1] },
        "intensity": { "type": "number" },
        "radius": { "type": "number" }
      }
    }
  },
  {
    "name": "plugins_manage",
    "description": "List all Core Native modules and Optional Plugins (compiled/enabled status) or toggle optional plugins per project.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "action": { "type": "string", "enum": ["list", "enable", "disable"], "default": "list" },
        "pluginId": { "type": "string", "description": "Optional plugin ID: motion_matching, tinybvh, openxr_sdk, recast_detour, steam_audio" }
      }
    }
  },
  {
    "name": "auto_rig_mesh",
    "description": "Mixamo-style native Auto-Rigger: generates a 22-bone StrataHumanoid skeleton (.sskel.json) and Geodesic Voxel Binding skinning weights (.sskin.json) for any 3D mesh entity.",
    "inputSchema": {
      "type": "object",
      "properties": {
        "entity": { "type": "string", "description": "Name of the 3D mesh entity in the scene." },
        "voxelResolution": { "type": "integer", "default": 48 },
        "smoothIterations": { "type": "integer", "default": 4 },
        "falloffPower": { "type": "number", "default": 3.5 },
        "landmarks": { "type": "object", "description": "Optional { chin, groin, leftWrist, leftElbow, leftKnee, leftAnkle, mirrorX } overrides." }
      },
      "required": ["entity"]
    }
  }
])JSON";
    return json::parse(kToolsJson);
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
                    { "serverInfo", { { "name", "strata-mcp" }, { "version", "0.2.0" } } }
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
