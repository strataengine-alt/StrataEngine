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

---

## Support StrataEngine

StrataEngine is **100% open source** and built with passion for indie developers, technical artists, and engine enthusiasts.

If you find this project useful or want to help accelerate new features, optimizations, and documentation, consider supporting its ongoing development:

[![Buy Me A Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-Support%20the%20Project-FFDD00?style=for-the-badge&logo=buy-me-a-coffee&logoColor=black)](https://buymeacoffee.com/pablostrada)

Every coffee goes directly toward keeping StrataEngine free, open, and actively maintained. Thank you for your support!
