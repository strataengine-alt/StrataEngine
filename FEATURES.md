# StrataEngine — Complete Feature List

StrataEngine is an **open-source C++20 game engine** built on **DirectX 12**, **EnTT**, **Jolt Physics**, **XAudio2**, and **ImGui Docking**. It is designed for high real-time performance, baked global illumination (**StrataBake GI** without real-time ray tracing overhead), visual node-based workflows, and one-click standalone `.exe` game packaging.

---

## 1. Core & Project Architecture
- **Modular C++20 Codebase**: Clean separation across `Core`, `RHI`, `Assets`, `Physics`, `Audio`, `Renderer`, `Gameplay`, `Editor`, and `Runtime`.
- **Entity Component System (EnTT)**: Fast, cache-friendly ECS with full JSON scene serialization (`.strata.json`) preserving entities, components, materials, lighting, camera, and editor settings.
- **Strata Launcher & Project System (`.sproject.json`)**:
  - Dedicated project launcher with recent projects, **Open Project...**, **New Project** (Empty, 3D, 2D / HD-2D templates), and **File → Switch Project...**.
  - Per-project `Scenes/`, `Content/`, and `Sprites/` directories resolved automatically via `PathResolver`.
- **Core Native Modules & Toggleable Plugin Architecture (`Plugins Manager`)**:
  - **Core Native (`8/8 Compiled-In`)**: **`meshoptimizer` 1.3** (GPU vertex cache, overdraw & fetch optimization), **`ozz-animation`** (SSE2 SIMD skeletal runtime), **`miniaudio`** (cross-platform 3D spatial audio), **`Basis Universal / KTX2`** (`.ktx2`/`.basis` transcoding in `TextureLoader`), **`Slang Shader Compiler`** (cross-API `.slang` → DXIL / SPIR-V / WGSL / MSL), **`Effekseer DX12`** (native `.efkefc` runtime in **StrataFX**), **`ufbx`** (native FBX), **`VRM 1.0`** (humanoid + SpringBone import), and **`Asset Meta (.smeta.json)` + `World Partition`** (64-bit stable GUIDs + 2D cell streaming with hysteresis & `.scell.json` manifests).
  - **Optional Toggleable Plugins (`5/5 Compiled-In`)**: **`tinybvh`** (`BVH8_CWBVH`), **`Motion Matching`** (trajectory + pose feature search), **`Recast & Detour`** (`dtNavMesh` + `dtCrowd`), **`OpenXR SDK`** (Meta Quest / PCVR stereo DX12), and **`Steam Audio`** (3D acoustic occlusion + HRTF reflections) — all safely toggleable per project in `Plugins Manager` (`strata_plugins.json`) with zero-crash native fallbacks.
- **Multi-Platform Export Auditor (`PlatformTargets.hpp`)**: Pre-export budget auditing (draw calls, triangles, texture formats, target FPS) for `Windows (DX12)`, `Web (WebGPU)`, `Meta Quest (OpenXR + Vulkan, 90 Hz)`, `Android (Vulkan)`, and `iOS (Metal)`.
- **Context-Aware Undo / Redo**: Isolated history stacks per active window (`Scene`, `Shader Graph`, `Geo Graph`, `3D Rig & IK`) so `Ctrl+Z` / `Ctrl+Y` only affects the panel you are currently working in, and automatically clears when switching scenes.

---

## 2. DirectX 12 Rendering & Materials
- **PBR Pipeline (`LitPBR.hlsl`)**: Metallic/Roughness workflow, directional/point/spot lights, shadow mapping (`Shadow.hlsl`), and studio IBL reflections.
- **StrataBake (Baked GI — 0% Real-Time Ray Tracing)**: Designed for baked global illumination and open-world streaming (`WorldPartition` / `.sbake` bricks) without requiring RT hardware.
- **Shader Graph (Multi-Tab Node Editor)**:
  - Open and edit multiple material assets (`.smat.json`) simultaneously in tabs, or jump directly from any selected object in the Inspector.
  - Real-time **3D Material Preview** sphere with Studio IBL and ACES Filmic tone mapping matching the scene viewport.
  - Nodes for textures, UV controls (`TexCoord`, `Panner`, tiling/offset/rotation), color correction, math, and PBR outputs.
  - Drag-and-drop saved materials onto scene objects + auto-matching of PBR texture maps (`Albedo`, `Normal`, `Metallic`, `Roughness`).
- **Per-Object UV Projection Modes**: `Mesh Default`, `Planar (Top / XZ)`, `Box / Triplanar`, `Cylindrical`, and `Spherical`.
- **Post-FX & Color Grading**: ACES Filmic tone mapping, live Exposure control, Bloom, FXAA, and Camera Optics.
- **Sky & Atmosphere**: Physical sky (Rayleigh + Mie scattering, sun disk, stars, height fog) with optional **Directional Light ↔ Time-of-Day** sync.

---

## 3. Editor & 3D Viewport
- **ImGui Docking Workspace**: Fully customizable layout with 17+ specialized panels.
- **Precision Transform Gizmos**:
  - Local and Global space gizmos (`W` Move, `E` Rotate, `R` Scale).
  - Orthonormal 64-segment 3D rotation gizmo with front/back hemisphere dimming, outer silhouette ring, angular drag, and live degree sector readout.
  - `Alt + Drag` to duplicate selected entities in place.
- **Pixel-Accurate Viewport Picking & Selection Filters**: Möller–Trumbore ray-vs-triangle picking for 3D meshes, quads for 2D sprites, and clickable 3D billboard icons, with per-type selection toggles.
- **Scene Visualization & Helpers**:
  - Custom transparent 3D icons for Cameras, Point Lights, Spot Lights, and Directional Lights.
  - 3D direction arrows on Spot Lights, Directional Lights, and Cameras (plus camera frustum wireframe and live **Picture-in-Picture Camera Preview** when a camera is selected).
  - **`Game View (G)`** shortcut to toggle all editor icons, gizmos, and debug overlays cleanly.
- **Click-to-Type Sliders Everywhere**: Every slider across all editor panels supports clicking/Ctrl+Click to type exact numeric values.

---

## 4. 2D & HD-2D Pipeline
- **2D Sprite Studio (`.sflip.json`)**:
  - Per-clip sprite sheets (e.g. separate sheets for `Idle`, `Walk`, `Run`, `Attack`, `Hit`, `Dead`).
  - **Pixel Scale Lock (`Keep Character Scale (Auto)`)**: Automatically computes world-space size from real frame pixel dimensions (`Pixels Per Unit`) so characters never stretch or shrink between clips.
  - **Pixel-Perfect Mode**: Toggleable point-filtered sampling (`D3D12_FILTER_MIN_MAG_MIP_POINT`) for crisp pixel art with zero bilinear blur.
  - Alpha-cutout shadow casting so 2D sprites cast accurate silhouettes onto 3D environments.
- **2D Anim Studio (`S2D`)**: State-machine-driven 2D animation assets (`.sanimsrc.json` / `.sanimbp.json`) and reusable 2D character presets (`.schar2d.json`) with randomized enemy variant pools.

---

## 5. 3D Rigging, 3D Animation, VFX & Procedural Tools
- **3D Anim Studio (`.sanim3d.json`)**:
  - Visual 3D Animation State Machine editor with **1D Blend Spaces**, **Inertialization** (GDC 2018 quintic pop-free transitions), **Anim Notifies** dispatched to `SignalBus`, live parameter preview sliders, and DX12 3-frame ring-buffered skeletal playback (`SkeletalAnimPlayer`).
- **3D Rig & IK (`StrataRig`) + Native Mixamo-Style `Strata Auto-Rigger`**:
  - **`Strata Auto-Rigger` (`Geodesic Voxel Binding`)**: Place draggable 3D anatomical pins (`Chin`, `Groin`, `L/R Wrist`, `Elbow`, `Knee`, `Ankle`) with live X-symmetry or 1-click *Auto-Detect*, generate a 22-bone `StrataHumanoid` skeleton (`.sskel.json`) and top-4 GPU skinning weights (`.sskin.json`) robust on multi-piece/armor meshes, inspect weights with a live **3D Weight Heatmap** & **22-bone Viewport skeleton**, and test real-time **Linear Blend Skinning (LBS)** deformation (`A-Pose`, `Breathing`, `Wave Arm`, `Walk Cycle`) via a DX12 3-frame ring buffer.
  - **`StrataHumanoid` Standard** (`.sskel.json`): 22-bone canonical humanoid skeleton with semantic roles and **Auto-Mapper** for **Mixamo (`mixamorig:*`)**, **VRM/glTF**, **Blender Rigify (`DEF-*`)**, and **KayKit/Quaternius**.
  - **Procedural Rig Graph (`.srig.json`)**: Visual node editor to program any rig (humanoid or custom `chainTag`) with `Two-Bone IK`, `FABRIK Chain`, `Aim / Look-At`, `Foot Placement`, `Foot Lock (CEDEC)`, `Procedural Lean (CEDEC)`, `Spring Bone`, and `Procedural Oscillator`.
- **StrataFX (VFX Studio — `.svfx.json` + Effekseer DX12)**: Live 3D/HD-2D particle emitter editor with 6 instant presets plus native `.efkefc` runtime playback.
- **Geo+PCG Graph (`.sgeo.json` — Geometry Nodes + UE5 PCG + Manifold CSG)**:
  - Unified `GeoSet` stream (Mesh + PCG Point Data + Scene Object Instances) with **19 categorized nodes**.
  - **Scene Object & PCG Nodes**: `Object Info` (read & duplicate real scene entities with meshes, materials, sprites, and optional colliders), `Terrain Surface Sampler`, `Spline / Curve Sampler`, `Self-Pruning (Poisson)`, `Density Noise Filter` (`FastNoiseLite`: OpenSimplex2/Perlin/Voronoi/Value), `Slope & Altitude Filter`, `Bounds Exclusion / Difference` (clear vegetation around roads/buildings by Tag), `Randomize Transform`, `Array Duplicate (Linear/Radial)`, `Instance on Points`, and `Realize to Scene` (grouped output with 1 Undo).
  - **Geometry & Exact CSG**: `Mesh Grid`, `Mesh Cube`, `Mesh Cylinder`, `Mesh Sphere`, `Fill Polygon 2D` (`earcut.hpp`), `Set Position (FastNoise)`, `Transform Geometry`, and `Mesh Boolean CSG` (`Manifold` 4.0 — exact 3D Union/Difference/Intersection).
- **Terrain & Scatter**: Procedural FBM heightfield terrain generation with uniform world-space UVs, PCG surface scatter, and automatic reconstruction in exported `.exe` and WebGPU builds.

---

## 6. Gameplay, Physics, Input, Audio & Standalone Export
- **Jolt Physics & Flexible Collisions**:
  - Box, Sphere, Capsule, and **Original Mesh** colliders with `NoCollision`, `QueryOnly`, `PhysicsOnly`, and `QueryAndPhysics` modes.
  - Solid horizontal slide collisions + dynamic **procedural terrain height grounding** so both the Player and Enemies walk smoothly up and down hills.
- **Camera-Relative Movement & Universal Gamepad Support**:
  - Player movement always aligns with the active camera's horizontal forward/right direction.
  - Hot-plug support for **Xbox controllers (XInput)** and **generic USB/Bluetooth gamepads (WinMM)** with radial deadzones (Left Stick move, Right Stick camera look, `A` jump, `X`/`RT` attack, `B`/`LB` sprint).
- **Enemy AI, 3D Terrain NavMesh & Combat Framework**: 3D height-aware & slope-aware NavMesh baking over procedural terrains and obstacles, crowd separation steering, patrol/chase/attack AI, health/damage, level progression, and game-over/restart UI flow.
- **Logic Graph & Audio**: Blueprint-style visual scripting with **Pin-Drop Contextual Search & Auto-Connect**, animated live execution wire pulse glow, context-aware Undo/Redo, and XAudio2 sound mixer.
- **Native AI-First MCP Server (`StrataMCP.exe` — 24 Tools)**: Embedded loopback JSON-RPC bridge (`127.0.0.1:47712`) exposing **24 batch/declarative AI tools** (`engine_status_and_schema`, `scene_query`, `entity_batch_mutate`, `console_read_logs`, `terrain_and_scatter`, `playtest_run_and_assert`, `viewport_capture` [compressed WIC PNG], `project_and_scene_io`, `package_export` [`webgpu` + `windows_exe`], `shader_graph_build`, `geo_graph_build`, `anim3d_graph_build`, `rig_graph_build`, `logic_graph_build`, `vfx_spawn_preset`, `navmesh_bake`, `platform_audit_export`, `asset_catalog`, `asset_import_pipeline`, `lighting_and_sky_configure`, `sprite2d_and_anim_build`, `gi_bake_control`, `plugins_manage`, `auto_rig_mesh`) with 1 transactional Undo per batch.
- **Standalone `.exe` & WebGPU v2 Exporters**: Export playable Windows games (`StrataPackager` → `StrataRuntime.exe`) or **WebGPU v2** browser builds (`File → Export to Web (WebGPU)...` with WGSL PBR, real `GPUTexture` loading, Pixel-Perfect HD-2D sprites, procedural terrain, Enemy AI, Web Audio API SFX, and Browser Gamepad API).
