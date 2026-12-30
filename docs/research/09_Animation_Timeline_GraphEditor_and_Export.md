# StrataEngine — Animation Authoring, Graph Editor (Timing & Spacing) & Export Research

> **Goal:** Author skeletal (`RigCtrl_*`) and object keyframe animations directly inside `StrataEditor`, link clip files on the **Timeline**, fine-tune **Timing & Spacing** with a **Bézier F-Curve Graph Editor**, and export industry-standard animations (**glTF 2.0 `.glb`**, **FBX ASCII**, and **Strata `.sanim.json`**).

---

## 1. Open-Source Libraries & Tools Research

### A. Export Formats & C++ Libraries (MIT / BSD / Zlib)

| Format / Library | License | Skeletal Anim Export | Compatibility (Blender / UE5 / Unity / Web) | Pros & Cons for StrataEngine |
| :--- | :--- | :--- | :--- | :--- |
| **glTF 2.0 (`.glb` / `.gltf`)** via **`cgltf_write`** or native C++ binary writer | **MIT** | Full (Nodes, Skins, InverseBindMatrices, `LINEAR`/`STEP`/`CUBICSPLINE` channels) | **100% Native** in Blender, Unreal Engine 5, Unity, Godot, WebGPU | **RECOMMENDED PRIMARY EXPORT.** Single compact binary `.glb` containing mesh + skeleton + skin weights + animation clips. Zero proprietary SDK bloat, supports cubic spline tangents natively! |
| **Native `.sanim.json` + `ozz-animation`** (already in `External/ozz-animation`) | **MIT / Zlib** | Full (22+ bones, Bézier tangents, per-channel F-Curves, clip events) | Native StrataEngine Editor & Runtime (SIMD `ozz-animation`) | **RECOMMENDED WORKING FORMAT.** Lossless round-trip of Bézier tangents, stepped/ease presets, and instant hot-link on the Timeline. |
| **FBX ASCII 7.4 (`.fbx`)** native lightweight writer | **MIT** (in-house) | Full (Model LimbNodes, `AnimationStack`, `AnimationLayer`, `AnimationCurveNode`, `AnimationCurve` for T/R/S) | **100% Native** in Maya, 3ds Max, Unreal Engine 5, Unity, MotionBuilder | **RECOMMENDED SECONDARY EXPORT.** Autodesk's official FBX SDK is proprietary & ~250 MB, whereas a clean **FBX 7.4 ASCII writer (~350 lines of C++20)** exports skeletal animations directly with **0 external dependencies** and opens cleanly in Unreal Engine 5, Maya, and Unity! *(Note: Blender's built-in FBX importer prefers binary FBX, so `.glb` is the best path for Blender while `.fbx` ASCII works great in UE5/Maya/Unity.)* |
| **Assimp** | BSD-3 | Partial FBX / glTF | Broad | Too heavy (~120 MB build footprint) for what we can write cleanly in <500 lines of C++20 + `nlohmann/json`. |
| **tinygltf** | MIT | Full glTF 2.0 | Broad | Great, though we already have `nlohmann/json` in `StrataEngine`, so a dedicated **zero-bloat GLB 2.0 writer** (`Assets/include/Assets/AnimationExporter.hpp`) compiles in <1s and adds 0 MB to the repo! |

### B. Timeline / Dope Sheet & Graph Editor (F-Curves) for Dear ImGui

| Library | License | Features | Verdict |
| :--- | :--- | :--- | :--- |
| **`ImGuizmo` (`ImCurveEdit` + `ImSequencer`)** | **MIT** | Multi-track sequencer + basic F-curve editor | Good reference, but `ImCurveEdit` lacks Maya/Blender-style **independent Left/Right Bézier tangent handles**, channel filtering (`Pos/Rot/Scale X/Y/Z`), and keyframe snapping. |
| **`jsoulier/imcurve`** | **Unlicense** | Modern C++20 Unreal-style curve editor, zoom/pan, undo/redo | Great UX reference for C++20 curve evaluation & interaction. |
| **Native Strata `AnimationGraphEditor` (ImGui `ImDrawList`)** | **MIT** (in-house) | Full **Dope Sheet + F-Curve Graph Editor** with **draggable Cubic Hermite/Bézier tangent handles**, color-coded `X/Y/Z` curves (Red/Green/Blue), **Auto-Smooth / Ease In-Out / Linear / Stepped / Free Tangents**, box-select, pan/zoom, and direct integration with `AutoRigLivePreviewState` & `EditorHistoryRouter` (`Ctrl+Z`). | **RECOMMENDED.** Zero external dependency conflicts with our existing ImGui Docking setup, tailored 1:1 to `RigCtrl_*` bones and `.sanim.json` clips! |

---

## 2. Recommended Architecture for StrataEngine

### 1. Native Animation Clip Asset (`.sanim.json`) — `Core/include/Animation/StrataAnimClip.hpp`
- **Track-based structure**: Each clip stores `name`, `duration`, `fps` (`24/30/60`), `loop`, and a list of **`BoneAnimTrack`** (keyed by bone name / entity name).
- **9 Independent F-Curve Channels per Track**: `Pos X/Y/Z`, `Rot X/Y/Z`, `Scale X/Y/Z`.
- **Cubic Hermite / Bézier Keyframe**:
  ```cpp
  enum class KeyInterpMode : u8 { AutoSmooth = 0, Linear = 1, Stepped = 2, FreeBezier = 3 };
  struct CurveKey {
      f32 time = 0.0f;
      f32 value = 0.0f;
      f32 inTangent = 0.0f;   // Slope / handle in
      f32 outTangent = 0.0f;  // Slope / handle out
      f32 inWeight = 0.33f;   // Bézier handle length (spacing control!)
      f32 outWeight = 0.33f;
      KeyInterpMode mode = KeyInterpMode::AutoSmooth;
  };
  ```
- **Connected File Workflow**: The **Timeline** can link directly to a saved `.sanim.json` file (e.g., `Content/Animations/Dummy_Walk.sanim.json`), auto-reloading or saving changes in 1 click, and playing live on the bound `RigCtrl_*` skeleton!

### 2. Upgraded Timeline Panel (`TimelinePanel.cpp`) — Dual Mode: **Dope Sheet** + **Graph Editor**
- **Transport Bar**: `Play / Pause` (`Space`), `Stop`, `Loop`, `FPS (24/30/60)`, `Frame / Seconds` scrubber, **`Key Selected (K)`**, **`Key All Bones`**, **`Auto-Key`** toggle, **`Link / Load .sanim.json`**, **`Save .sanim.json`**.
- **Tab 1 — Dope Sheet**:
  - Left column: list of animated bones/entities (`RigCtrl_Hips`, `RigCtrl_LeftUpperArm`, etc.).
  - Right grid: diamond keyframe markers you can **click & drag horizontally to adjust Timing**, delete with `Del`, or duplicate.
- **Tab 2 — Graph Editor (F-Curves for Timing & Spacing)**:
  - Channel checkboxes (`Pos X/Y/Z`, `Rot X/Y/Z`, `Scale X/Y/Z`) with RGB color coding.
  - Smooth Cubic Bézier curves rendered with `ImDrawList`, **interactive pan (Middle/Right drag) & zoom (Mouse Wheel)**, **drag keyframes in Time (X) and Value (Y)**, and **drag Left/Right tangent handles** to shape exact **Spacing** (ease-in, ease-out, overshoot, snappy holds).
  - 1-click tangent presets: **Auto-Smooth**, **Linear**, **Stepped (Blocking)**, **Ease In/Out**, **Flat**, **Free**.

### 3. Multi-Format Animation Exporter (`Assets/include/Assets/AnimationExporter.hpp`)
1. **Export `.glb` (glTF 2.0 Binary)** — **Primary standard for Blender, Unreal Engine 5, Unity, Godot, Web**:
   - Writes complete binary GLB (`JSON` chunk + `BIN` chunk) containing the **22-bone skeleton hierarchy**, **skin + inverseBindMatrices**, **rigged mesh vertices/normals/UVs/JOINTS_0/WEIGHTS_0** (optional checkbox: *Include Mesh* vs *Animation Only*), and **baked/spline animation channels (`translation`, `rotation` quaternions, `scale`)**.
2. **Export `.fbx` (FBX 7.4 ASCII)** — **Direct interchange for Unreal Engine 5, Maya, Unity**:
   - Writes valid `FBXHeaderExtension`, `Objects` (`Model::LimbNode`, `AnimationStack`, `AnimationLayer`, `AnimationCurveNode`, `AnimationCurve` with `KeyTime` in FBX ticks `46186158000/s` and `KeyValueFloat`), and `Connections`.
3. **Save `.sanim.json`** — Native lossless StrataEngine clip format linked directly to the Timeline and future `Anim3DGraph` state machines.

---

## 3. Proposed Implementation Sprints
1. **Sprint 1 — `StrataAnimClip.hpp` + Dope Sheet Timeline (`TimelinePanel.cpp`)**:
   - Keyframing for all 22 `RigCtrl_*` bones + scene entities (`Key Selected (K)`, `Key All Bones`, `Auto-Key`), live playback driving `AutoRigLivePreviewState`, and `.sanim.json` Save/Load/Link on the Timeline.
2. **Sprint 2 — F-Curve Graph Editor (Timing & Spacing)**:
   - Interactive Bézier curve canvas with draggable keyframes, Left/Right tangent handles, pan/zoom, and `Auto-Smooth / Linear / Stepped / Ease` presets.
3. **Sprint 3 — `.glb` (glTF 2.0) & `.fbx` (ASCII 7.4) Animation Exporters**:
   - 1-click **Export `.glb` (Blender/UE5/Unity)** and **Export `.fbx` (UE5/Maya)** buttons right in the Timeline toolbar.
