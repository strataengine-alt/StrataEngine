<p align="center">
  <img src="docs/images/strata_banner.jpg" alt="StrataEngine" width="680" />
</p>

# StrataEngine

[![Buy Me A Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-Support%20StrataEngine-FFDD00?style=for-the-badge&logo=buy-me-a-coffee&logoColor=black)](https://buymeacoffee.com/pablostrada)

**StrataEngine** is an **open-source C++20 game engine** powered by **DirectX 12**, **EnTT**, **Jolt Physics**, **XAudio2**, and **ImGui Docking**.

It is built for creators and developers who want a fast, hackable, self-contained C++ engine with modern visual tools—focused on **baked global illumination (StrataBake GI)** instead of heavy real-time ray tracing, plus **one-click standalone `.exe` game exports**.

---

## Screenshots

### 3D PBR Rendering, HDRI Lighting & Camera Optics
![StrataEngine 3D PBR Viewport](docs/images/editor_3d_pbr_model.jpg)

### HD-2D Pipeline, Procedural Terrain, Lights & Camera Helpers
![StrataEngine HD-2D & Procedural Terrain](docs/images/editor_hd2d_terrain.jpg)

---

## What Can You Build Right Now?

Even in active development, StrataEngine already lets you build and export complete playable games:
- **3D & HD-2D Action Games**: Combine 3D PBR environments and dynamic lighting with crisp, pixel-perfect animated 2D characters that cast real alpha-cutout shadows.
- **Procedural Worlds & Terrains**: Generate heightfield terrains with proper UVs, scatter props using the **Geo Graph** (Geometry Nodes-inspired), and walk/fight over hills with automatic Player and Enemy terrain grounding.
- **Custom Materials & Shaders**: Author PBR materials visually in the multi-tab **Shader Graph** with a live 3D preview sphere and drag-and-drop them onto any object.
- **Procedural 3D Rigs & IK**: Build and test procedural bone graphs (**Two-Bone IK**, **FABRIK**, **Look-At**, **Foot Placement**, **Spring Bones**) on the built-in **StrataHumanoid** rig (with Mixamo/VRM/Rigify auto-mapping).
- **Playable Standalone `.exe` Builds**: Package your project directly from the Editor (`File → Package Game (.exe)...`) into a standalone Windows executable with full **Keyboard + Mouse** and **Xbox / Generic Gamepad** support.

👉 See the full list of implemented capabilities in **[FEATURES.md](FEATURES.md)**.

---

## Documentation (User Manual)

Step-by-step guides for every tool in StrataEngine are available in **[docs/README.md](docs/README.md)**:
1. [Getting Started & Project Launcher](docs/01_Getting_Started_and_Launcher.md)
2. [Viewport, Scene Tree & Inspector](docs/02_Viewport_SceneTree_and_Inspector.md)
3. [Shader Graph & PBR Materials](docs/03_Shader_Graph_and_Materials.md)
4. [2D Sprite Studio & 2D Anim Studio (S2D)](docs/04_2D_Sprite_and_Anim_Studio.md)
5. [3D Rig & IK (`StrataRig`) & Geo Graph](docs/05_3D_Rig_IK_and_Geo_Graph.md)
6. [Terrain, Sky, StrataBake GI & Post-FX](docs/06_Terrain_Lighting_Sky_and_PostFX.md)
7. [Gameplay, Gamepad, AI & Standalone `.exe` Packaging](docs/07_Gameplay_Gamepad_AI_and_Packaging.md)

---

## Roadmap & Recent Updates

### Completed
- [x] **Native `.fbx` (Binary & ASCII) Importer (`ufbx`)**: Direct import of Mixamo/DCC `.fbx` models with RH Y-Up / 1m normalization, automatic extraction of embedded textures (`<Model>_textures/`), automatic `.smat.json` material generation, and material/texture assignment on spawned entities.
- [x] **Skeletal Animation & Real-Time Playback**: `SkeletalAnimationComponent`, Inspector **Skeletal Animation (FBX)** panel, real-time `ufbx` skeletal evaluation & skinning in Play mode (`SkeletalAnimPlayer`), dynamic animated shadows (`IsDynamicShadowCaster`), and core skeletal animation modules (`SkeletonAsset`, `AnimatorComponent`, `ProceduralIK`, `GlobalSkinningBuffer`, `Shaders/SkinnedMesh.hlsl`).
- [x] **CWBVH (Compressed Wide BVH) GPU Traversal for GI & Path Tracing**: 16-byte aligned `GPUBVHTypes` (`GPUCWBVHNode`, `GPUTriangle`, `GPUBLASInstance`), `CWBVHBuilder` (optional `tiny_bvh.h` + built-in fallback), `Shaders/CWBVHTrace.hlsl` (`TraceBLAS` + `TraceTLAS`), and Viewport **GI Method** selector (`Legacy 2.5D Radiance Cascades` vs `CWBVH Software RT GI`).
- [x] **Universal Asset Pipeline**: Unified `AssetPipelineIR`, `TexturePathResolver` (with DCC subfolder fallback search), and `PBRTranslator` (Phong/SpecGloss to Metallic-Roughness & coordinate conversion).
- [x] **Editor & Runtime Fixes**:
  - Fixed **Asset Explorer** directory resolution (`Core::PathResolver::GetContentDir()`) and unified both **Import** buttons (Scene Tree & Asset Explorer).
  - Fixed 2D sprite texture/flipbook/S2DAnim path resolution (`GetEngineRoot()` fallback) and texture cache eviction on `Ctrl+Z` / `Ctrl+Y`.
  - Fixed **Runtime HUD** so clean/empty scenes without player health or enemies no longer display default minigame HUD overlays.

### Planned
- [ ] Full GPU Compute Dispatch integration for CWBVH Real-Time GI & Wavefront Path Tracing.
- [ ] GPU-driven Skeletal Skinning pipeline (`GlobalSkinningBuffer` + `SkinnedMesh.hlsl`) with `ozz-animation` runtime integration.
- [ ] KTX2 / BC7 offline texture conditioning & NanoVDB sparse volume support.

---

## Open Source & Community

StrataEngine is **open source**. You are welcome to:
- Clone, build, and experiment with the engine.
- Open issues for bugs, ideas, or feature requests.
- Submit pull requests to improve rendering, physics, tooling, or documentation.

---

## Building on Windows

### Requirements
- **Windows 10 / 11 (x64)**
- **Visual Studio 2022** (with *Desktop development with C++* and Windows SDK)
- **CMake 3.20+**
- **vcpkg** (manifest mode via `vcpkg.json` handles `entt`, `joltphysics`, `imgui`, `nlohmann-json`, `cgltf`, etc.)

### Build Commands
```powershell
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Debug --parallel
```

### Output Executables
- **Editor**: `build/Editor/Debug/StrataEditor.exe`
- **Standalone Runtime**: `build/Runtime/Debug/StrataRuntime.exe`
- **Native AI MCP Server**: `build/Tools/StrataMCP/Debug/StrataMCP.exe` (16 AI-First tools; see [Tools/StrataMCP/mcp_config_example.json](Tools/StrataMCP/mcp_config_example.json))

---

## Support StrataEngine

StrataEngine is **100% open source** and built with passion for indie developers, technical artists, and engine enthusiasts.

If you find this project useful or want to help accelerate new features, optimizations, and documentation, consider supporting its ongoing development:

[![Buy Me A Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-Support%20the%20Project-FFDD00?style=for-the-badge&logo=buy-me-a-coffee&logoColor=black)](https://buymeacoffee.com/pablostrada)

Every coffee goes directly toward keeping StrataEngine free, open, and actively maintained. Thank you for your support!
