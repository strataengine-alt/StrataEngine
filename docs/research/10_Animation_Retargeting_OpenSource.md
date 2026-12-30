# StrataEngine — Open-Source Animation Retargeting Research & Integration Plan

> **Goal:** Import external skeletal animations (**Mixamo `.fbx`/`.glb`**, **BVH mocap**, **VRM**, **Unreal Mannequin**) and retarget them onto **any character rigged in StrataEngine** (`StrataHumanoid` 22-bone skeleton), outputting a playable & editable `.sanim.json` clip directly onto the **Timeline**!

---

## 1. Best Open-Source Repositories & Reference Implementations

| Repository / Project | License | Language | What It Does & Why It Matters for StrataEngine |
| :--- | :--- | :--- | :--- |
| **`guillaumeblanc/ozz-animation`** *(Already in `External/ozz-animation`!)* | **MIT** | C++ | Industry-standard SIMD skeletal runtime (`SamplingJob`, `LocalToModelJob`, `IKTwoBoneJob`). Provides the fast math & runtime foundation; retargeting sits cleanly on top of `ozz` + `ufbx`! |
| **`ufbx/ufbx`** *(Already in `External/ufbx`!)* | **MIT** | C99/C++ | Parses **Mixamo / Maya / UE5 `.fbx` animation curves (`ufbx_evaluate_transform`, `ufbx_anim_stack`, `ufbx_skin_deformer`)** natively with zero Autodesk SDK bloat! We ALREADY compile `ufbx.lib` in StrataEngine! |
| **`Godot Engine` (`AnimationNode` / `SkeletonProfileHumanoid` Retargeter)** | **MIT** | C++ | The gold-standard game-engine retargeting math: **Global Rest-Pose Quaternion Delta (`q_target = q_bind_target * (q_bind_src^-1 * q_anim_src)`)** + **Hip Height Ratio Scaling** (`hipTargetY / hipSourceY`) — works seamlessly even when source is **T-Pose** (Mixamo) and target is **A-Pose** (UE4/UE5 dummy)! |
| **`WickedEngine` (Turanszkij) Humanoid Retargeting** | **MIT** | C++ | Lightweight C++ game-engine retargeting between Mixamo, VRM, and custom rigs using canonical humanoid bone roles + rest-pose orientation alignment. |
| **`YanjieZe/GMR` (General Motion Retargeting, ICRA)** | **MIT** | Python / C++ concepts | State-of-the-art humanoid retargeting combining **Quaternion Deltas**, **Non-Uniform Segment/Hip Scaling**, and **2-Stage IK** (orientation + foot-contact anti-sliding). |
| **`DeepRoboticsLab/deep-robotics-retarget`** & **`leggedrobotics/hoi-retarget`** | **MIT / BSD** | C++ / Python | Contact-centric IK retargeting & joint-limit clamping extensions built on GMR. |

---

## 2. Why StrataEngine Already Has 85% of the Stack Built-In!

StrataEngine **already includes** all the heavy lifting needed for zero-bloat, 100% native retargeting:
1. **`External/ufbx`** → Can already open any **Mixamo `.fbx`** or **UE5 `.fbx`** animation file and sample every bone's local/world transform at 30/60 FPS via `ufbx_evaluate_transform(anim, node, time)`!
2. **`Assets/src/GltfImporter.cpp`** → Already parses **`.glb` / `.gltf`** files (we can extract `animations` channels from glTF/GLB too!).
3. **`StrataSkeleton::AutoMapHumanoidRoles()`** → Already auto-maps **Mixamo** (`mixamorig:LeftArm`), **UE4/UE5** (`upperarm_l`), **VRM** (`J_Bip_L_UpperArm`), and **Blender/BVH** bone names to our canonical **22 `HumanoidRole`s**!
4. **`StrataAnimClip` (`.sanim.json`) + `TimelinePanel`** → Already plays multi-bone F-Curve animations directly on `RigCtrl_*` controls AND lets you edit Timing & Spacing in the **Graph Editor**!
5. **`ProceduralIKSolver.hpp` + `FootLock`** → Already has 2-Bone IK & Foot Locking to prevent foot sliding after retargeting!

---

## 3. Exact Retargeting Algorithm to Implement (`Core/include/Animation/StrataRetargeter.hpp`)

### Step 1 — Auto-Map Source Skeleton → `StrataHumanoid` (22 Roles)
- Read source bones from `.fbx` (`ufbx_scene::nodes`), `.glb`, or `.bvh` (lightweight 80-line ASCII BVH parser!).
- Map each source bone to `HumanoidRole` using `AutoMapHumanoidRoles()` (with an editable override table in the UI in case a custom rig has unusual bone names).

### Step 2 — Rest-Pose Alignment (Handles T-Pose → A-Pose Automatically!)
For every mapped bone `r` (comparing source world rest rotation $Q^{\text{rest}}_{\text{src}}$ and target world rest rotation $Q^{\text{rest}}_{\text{tgt}}$):
1. At frame time $t$, evaluate source bone world rotation $Q^{\text{anim}}_{\text{src}}(t)$.
2. Compute the **world-space rotation delta from source rest pose**:
   $$\Delta Q_{\text{world}}(t) = Q^{\text{anim}}_{\text{src}}(t) \cdot \left(Q^{\text{rest}}_{\text{src}}\right)^{-1}$$
3. Apply that exact world-space delta to the target bone's rest orientation:
   $$Q^{\text{anim}}_{\text{tgt}}(t) = \Delta Q_{\text{world}}(t) \cdot Q^{\text{rest}}_{\text{tgt}}$$
4. Convert back to target local space relative to the target parent's animated world rotation:
   $$Q^{\text{local}}_{\text{tgt}}(t) = \left(Q^{\text{anim}}_{\text{tgt, parent}}(t)\right)^{-1} \cdot Q^{\text{anim}}_{\text{tgt}}(t)$$

> **Why this works so well:** Even if a Mixamo animation was authored in **T-Pose** with completely different bone roll axes (Z-up vs Y-up, Maya vs Blender), $\Delta Q_{\text{world}}(t)$ cancels out the source rest axes and rotates your target character cleanly from its own **A-Pose**!

### Step 3 — Proportional Hip Translation Scaling
Scale root/hip displacement by the ratio of target hip height to source hip height:
$$\Delta P_{\text{hips, tgt}}(t) = \left(P^{\text{anim}}_{\text{hips, src}}(t) - P^{\text{rest}}_{\text{hips, src}}\right) \cdot \frac{H_{\text{hips, tgt}}}{H_{\text{hips, src}}}$$

### Step 4 — Output Directly to `StrataAnimClip` (`.sanim.json`) & Timeline
- Bake the retargeted local rotations + hip translation into a `StrataAnimClip` (at 30 FPS), automatically load it into the **Timeline**, and play it live on your rigged character — ready to polish in the **Graph Editor** or export to `.glb` / `.fbx`!

---

## 4. Proposed Implementation Plan (1 Clean Sprint)
1. **`Core/include/Animation/StrataRetargeter.hpp`**:
   - `RetargetFromFbx(fbxPath, targetSkeleton, outClip)` using our existing `ufbx`!
   - `RetargetFromBvh(bvhPath, targetSkeleton, outClip)` (lightweight built-in BVH mocap importer!).
   - Quaternion world-delta retargeting + Hip Height Ratio scaling + optional 2-Bone IK foot lock.
2. **UI in `AnimIKPanel.hpp` & `TimelinePanel.cpp`**:
   - Button **`Import & Retarget Animation (.fbx / .bvh)`** (opens file dialog, auto-maps Mixamo/UE/BVH bones, retargets onto the active character, saves `.sanim.json`, and loads it straight onto the **Timeline**!).
