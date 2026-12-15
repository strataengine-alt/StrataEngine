# 5. 3D Rig & IK (`StrataRig`) & Geo Graph

## 3D Rig & IK (`StrataRig`)
Open **3D Rig & IK** from the **Window** menu to rig and procedurally animate 3D skeletons.

### Tab 1: Rig Graph (Procedural Nodes — `.srig.json`)
1. Click **Spawn Humanoid Rig** to create a live 22-bone `StrataHumanoid` rig + movable `Rig_IK_Target` in the viewport.
2. Click **+ Add Node** to add procedural bone nodes:
   - **Two-Bone IK**: Analytic IK solver for arms and legs with `Pole Vector` and `Target Offset`.
   - **FABRIK Chain**: Multi-bone chain solver with angular cone limits (works on any rig via `Chain Tag`, e.g. tails, tentacles, robotic arms).
   - **Aim / Look-At**: Orients a bone (e.g. `Head`, `Turret`) toward a target.
   - **Foot Placement**: Grounds feet dynamically onto `Ground Y`.
   - **Spring Bone**: Damped secondary physics motion (capes, hair, antennas).
   - **Procedural Oscillator**: Sine-wave procedural motion (breathing, idle sway).
3. Drag nodes on the canvas, adjust parameters in the right-hand inspector, press `Ctrl+Z`/`Ctrl+Y` for panel-local Undo/Redo, and click **Save .srig.json**.

### Tab 2: StrataHumanoid Skeleton (`.sskel.json`)
- Inspect the 22-bone canonical hierarchy (`Hips`, `Spine`, `Chest`, `Neck`, `Head`, Arms, Legs).
- Click **Auto-Map Mixamo / VRM** to automatically map bone names from **Mixamo (`mixamorig:*`)**, **VRM/glTF**, **Rigify (`DEF-*`)**, and **KayKit/Quaternius**.
- Assign custom **Chain Tags** and angular limits for non-humanoid rigs.

---

## Geo Graph (`.sgeo.json` — Geometry Nodes-Inspired)
Open **Geo Graph** from the **Window** menu to build non-destructive procedural geometry and scatter setups:
1. Click **+ Add Node** to chain Geometry Stream nodes:
   - **Mesh Grid** / **Mesh Cube**: Base procedural geometry primitives.
   - **Set Position (Noise Field)**: Evaluates an FBM noise Field in batch across all vertices to sculpt hills/surfaces.
   - **Transform Geometry**: Translate or scale the geometry stream.
   - **Distribute Points on Faces**: Uniform barycentric point scattering across mesh triangles.
   - **Instance on Points**: Spawns scaled, rotated prop instances on every scattered point.
2. Click **Evaluate & Apply to Scene** to spawn the generated instances in the viewport.
3. Enable **Live Sync** so moving any slider updates the viewport in real time, and click **Save .sgeo.json** to store the graph.
