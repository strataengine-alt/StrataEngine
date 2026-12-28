<p align="center">
  <img src="docs/images/strata_banner.jpg" alt="StrataEngine" width="680" />
</p>

<p align="center">
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C?style=for-the-badge&logo=cplusplus&logoColor=white" alt="C++20" />
  <img src="https://img.shields.io/badge/Graphics-DirectX%2012%20%7C%20WebGPU-107C10?style=for-the-badge" alt="DX12 & WebGPU" />
  <img src="https://img.shields.io/badge/StrataMCP-23%20AI--First%20Tools-6E40C9?style=for-the-badge" alt="StrataMCP 23 Tools" />
  <a href="https://buymeacoffee.com/pablostrada">
    <img src="https://img.shields.io/badge/Buy%20Me%20a%20Coffee-Support%20StrataEngine-FFDD00?style=for-the-badge&logo=buy-me-a-coffee&logoColor=black" alt="Buy Me A Coffee" />
  </a>
</p>

# StrataEngine

**StrataEngine** is an **open-source, AI-First C++20 game engine** powered by **DirectX 12**, **EnTT**, **Jolt Physics**, **ozz-animation**, **meshoptimizer**, **miniaudio**, **ufbx**, and **ImGui Docking**.

It is built for indie developers, technical artists, and AI-assisted workflows who want a fast, hackable C++ engine focused on **baked & software global illumination (StrataBake GI + CWBVH — 0% hardware ray tracing required)**, visual node editors, a **native 23-tool MCP server (`StrataMCP.exe`)**, and **one-click Windows `.exe` + WebGPU v2 browser exports**.

---

## Screenshots

### 3D PBR Rendering, HDRI Lighting & Camera Optics
![StrataEngine 3D PBR Viewport](docs/images/editor_3d_pbr_model.jpg)

### HD-2D Pipeline, Procedural Terrain, Lights & Camera Helpers
![StrataEngine HD-2D & Procedural Terrain](docs/images/editor_hd2d_terrain.jpg)

---

## What Can You Build Right Now?

- **3D & HD-2D Action Games**: Combine 3D PBR environments, CWBVH/StrataBake GI, and dynamic lighting with crisp **Pixel-Perfect HD-2D sprites** casting real alpha-cutout shadows.
- **3D Animation, Rigging & VFX**:
  - **3D Anim Studio (`.sanim3d.json`)**: Visual 3D State Machine with **1D Blend Spaces**, **Inertialization** (GDC 2018 pop-free transitions), and **Anim Notifies**.
  - **3D Rig & IK (`StrataRig`)**: 22-bone `StrataHumanoid` (Mixamo / **VRM 1.0** / Rigify auto-mapping) + procedural **Rig Graph** (`Two-Bone IK`, `FABRIK`, `Look-At`, `Foot Placement`, `Spring Bones`).
  - **StrataFX (VFX Studio)**: Real-time 3D/HD-2D particle presets (`Campfire`, `Electric Sparks`, `Magic Aura`, `Smoke Plume`, `Healing Fountain`, `Hit Burst`).
- **Blueprint-Grade Visual Scripting & Procedural Worlds**:
  - **Logic Graph**: Register-based bytecode VM (`StrataGameplayVM`), **Pin-Drop Contextual Search & Auto-Connect**, animated live execution wire pulse glow, and context-aware Undo/Redo.
  - **Geo Graph** (Geometry Nodes-inspired) + **Procedural FBM Terrain** with **3D Terrain/Slope-Aware NavMesh + Crowd Avoidance**.
  - **Multi-Tab Shader Graph**: Live 3D Material Preview (Studio IBL + ACES), drag-and-drop `.smat.json` materials, and per-object UV projection modes.
- **AI-First Engine Control (`StrataMCP.exe` — 23 Tools)**: Connect Antigravity, Claude, or Cursor directly to the live Editor (`127.0.0.1:47712`, zero UI clicking, 1 transactional Undo per batch) to query scenes, batch-mutate entities, build shaders/logic/geo/rig/anim graphs, bake NavMesh, spawn VFX, capture viewports, audit multi-platform budgets, and export builds.
- **One-Click Exports (`.exe` & WebGPU v2 Browser)**:
  - **Windows Standalone `.exe`** (`File → Package Game (.exe)...`) with **Keyboard + Mouse** and **Xbox (XInput) / Generic Gamepad** support.
  - **WebGPU v2 Browser Build** (`File → Export to Web (WebGPU)...`) with WGSL PBR, real `GPUTexture` loading, Pixel-Perfect HD-2D sprites, Enemy AI, Web Audio API SFX, and Browser Gamepad API.

👉 See the complete list of implemented capabilities in **[FEATURES.md](FEATURES.md)**.

---

## Core Native Modules & Plugin Architecture

Manage modules directly inside the Editor via **`Plugins Manager`** (`strata_plugins.json`):

| Category | Modules (100% Compiled-In) |
| :--- | :--- |
| **Core Native (11 Modules)** | **`meshoptimizer`** (vertex cache, overdraw, meshlets & bounds), **`ozz-animation`** (SSE2 SIMD skeletal runtime), **`Strata Auto-Rigger`** (Mixamo-style 22-bone Geodesic Voxel Binding + Live LBS & 3D Weight Heatmap), **`miniaudio`** (cross-platform 3D spatial audio), **`Basis Universal / KTX2`** (supercompressed GPU texture transcoding), **`Slang Shader Compiler`** (unified DXIL / SPIR-V / WGSL / MSL), **`Effekseer DX12`** (production 3D/HD-2D `.efkefc` VFX runtime), **`VRM 1.0`** (humanoid + SpringBone), **`Asset Meta (.smeta.json)` + `World Partition`** (64-bit stable GUIDs + 2D cell streaming with hysteresis), **`Manifold CSG` + `FastNoiseLite` + `earcut.hpp`** (exact 3D booleans, multi-noise & 2D polygon triangulation inside Geo+PCG Graph) |
| **Optional Plugins (5 Toggleable)** | **`tinybvh`** (`BVH8_CWBVH` accelerator), **`Motion Matching`** (trajectory + pose feature search), **`Recast & Detour`** (`dtNavMesh` + `dtCrowd` 3D NavMesh), **`OpenXR SDK`** (Meta Quest / PCVR stereo DX12 session), **`Steam Audio`** (3D acoustic geometry occlusion + HRTF reflections) |

---

## Documentation & Architecture Roadmaps

### User Manual (`docs/`)
Step-by-step guides for every tool in StrataEngine are available in **[docs/README.md](docs/README.md)**:
1. [Getting Started & Project Launcher](docs/01_Getting_Started_and_Launcher.md)
2. [Viewport, Scene Tree & Inspector](docs/02_Viewport_SceneTree_and_Inspector.md)
3. [Shader Graph & PBR Materials](docs/03_Shader_Graph_and_Materials.md)
4. [2D Sprite Studio & 2D Anim Studio (S2D)](docs/04_2D_Sprite_and_Anim_Studio.md)
5. [3D Rig & IK (`StrataRig`) & Geo Graph](docs/05_3D_Rig_IK_and_Geo_Graph.md)
6. [Terrain, Sky, StrataBake GI & Post-FX](docs/06_Terrain_Lighting_Sky_and_PostFX.md)
7. [Gameplay, Gamepad, AI & Standalone `.exe` Packaging](docs/07_Gameplay_Gamepad_AI_and_Packaging.md)

### Architecture Research & Multi-Platform Roadmaps (`docs/research/`)
- [UE5 Gap Analysis](docs/research/01_UE5_Gap_Analysis.md)
- [Open-Source Repositories & Scientific Papers Catalog](docs/research/OPEN_SOURCE_AND_PAPERS.md)
- [StrataMCP AI-First Specification](docs/research/03_StrataMCP_AI_First_Spec.md)
- [Master Execution Roadmap](docs/research/04_Master_Execution_Roadmap.md)
- [Plugin Architecture & Full MCP Plan](docs/research/05_Plugin_Architecture_and_Full_MCP_Plan.md)
- [Scientific Papers Integration Proposal (DDGI, CWBVH, Radiance Cascades, Meshlets, CEDEC FootLock/Lean)](docs/research/06_Scientific_Papers_Integration_Proposal.md)
- [Auto-Rigging Algorithms & Open-Source Research (Geodesic Voxel Binding, Pinocchio, UniRig)](docs/research/07_AutoRigging_Algorithms_and_OpenSource.md)
- [UE5 PCG, Geometry Nodes & Open-Source Procedural Libraries (Manifold, FastNoiseLite, earcut)](docs/research/08_PCG_and_GeoGraph_Upgrade.md)

---

## Building on Windows

### Requirements
- **Windows 10 / 11 (x64)**
- **Visual Studio 2022** (*Desktop development with C++* + Windows SDK)
- **CMake 3.25+**
- **vcpkg** (`vcpkg.json` automatically installs `entt`, `joltphysics`, `imgui`, `nlohmann-json`, `cgltf`, `meshoptimizer`, `miniaudio`, `basisu`, `shader-slang`, `recastnavigation`, `openxr-loader`, `steam-audio`, `manifold`, `earcut-hpp`)
- *(Optional auto-detected submodules in `External/`)*:
  - `git clone --depth 1 https://github.com/guillaumeblanc/ozz-animation.git External/ozz-animation`
  - `git clone --depth 1 https://github.com/effekseer/Effekseer.git External/Effekseer` (+ `git -C External/Effekseer submodule update --init --depth 1 Dev/Cpp/3rdParty/LLGI`)
  - `git clone --depth 1 https://github.com/jbikker/tinybvh.git External/tinybvh`

### One-Command Automated Build (Recommended)
```powershell
# Builds Release (StrataEditor, StrataRuntime, StrataMCP), auto-fetches lightweight External/ deps,
# syncs latest executables + DLLs into Bin/, and cleans temporary vcpkg caches:
powershell -ExecutionPolicy Bypass -File build_strata.ps1 -Config Release -CleanTemp
```
Then simply double-click **`RunStrataEditor.bat`** (or run `Bin\StrataEditor.exe`) — it always launches your most recently compiled version.

### Manual CMake Commands
```powershell
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
```

### Output Executables (Auto-Synced to `Bin/`)
- **Editor**: `Bin/StrataEditor.exe` *(also in `build/Editor/Release/StrataEditor.exe`)*
- **Standalone Runtime**: `Bin/StrataRuntime.exe` *(also in `build/Runtime/Release/StrataRuntime.exe`)*
- **Native AI MCP Server**: `Bin/StrataMCP.exe` (24 AI-First tools; see [Tools/StrataMCP/mcp_config_example.json](Tools/StrataMCP/mcp_config_example.json))

---

## Support StrataEngine

StrataEngine is **100% open source** and built with passion for indie developers, technical artists, and engine enthusiasts.

If you find this project useful or want to help accelerate new features, multi-platform backends (Meta Quest, WebGPU, Android, iOS), and documentation, consider supporting its ongoing development:

[![Buy Me A Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-Support%20the%20Project-FFDD00?style=for-the-badge&logo=buy-me-a-coffee&logoColor=black)](https://buymeacoffee.com/pablostrada)

Every coffee goes directly toward keeping StrataEngine free, open, and actively maintained. Thank you for your support!
