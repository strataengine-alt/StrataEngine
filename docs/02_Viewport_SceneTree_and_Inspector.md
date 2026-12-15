# 2. Viewport, Scene Tree & Inspector

## 3D Viewport
- **Navigation**: Hold **Right Mouse Button (RMB)** and use `W/A/S/D` to fly, mouse to look, and scroll wheel to zoom. Press `F` to focus on the selected object.
- **Pixel-Accurate Picking**: Left-click any 3D mesh, 2D sprite, or 3D billboard icon (Camera, Point/Spot/Directional Light) to select it.
- **Selection Filters (`Select` button)**: Enable or disable picking for specific object types (Meshes, Sprites, Lights, Cameras) so you never accidentally click background objects.
- **Transform Gizmos (`W` / `E` / `R`)**:
  - Toggle **Local / Global** space in the viewport toolbar (`Scale` always uses local object axes).
  - **Rotation Gizmo (`E`)**: Orthonormal 64-segment rings with front/back hemisphere dimming, outer silhouette ring, angular drag, and live degree readout.
  - **Duplicate while moving**: Hold `Alt` and drag any Move gizmo axis to clone the entity.
- **Camera & Light Helpers**:
  - Directional Lights, Spot Lights, and Cameras display 3D direction arrows.
  - Selecting a Camera displays its **3D frustum wireframe** and opens a live **Picture-in-Picture (PiP) Camera Preview** in the bottom-right corner.
- **Game View (`G`)**: Press `G` (or click **Game View (G)**) to hide all editor icons, arrows, and gizmos and preview the exact runtime look.

---

## Scene Tree
- Displays all entities in the active scene with search filtering, visibility (`V`) and lock (`L`) toggles.
- Use **+ Create** to spawn primitives, lights, cameras, sprites, or empty groups, and **Import** to bring in `.glb` / `.gltf` models.

---

## Inspector
- Shows all components attached to the selected entity: `Transform`, `Material`, `Mesh`, `Camera`, `Light`, `Sprite2D`, `Collider`, `RigidBody`, `CharacterController`, `AIAgent`, and `Health`.
- **Click-to-Type Sliders**: Click or `Ctrl+Click` any slider to type an exact number.
- **Material Quick Actions**: Click **Open in Shader Graph** directly from the Inspector to edit that object's material, or adjust **UV Projection** (`Mesh Default`, `Planar`, `Box / Triplanar`, `Cylindrical`, `Spherical`).
- **Colliders**: Choose `Box`, `Sphere`, `Capsule`, or `Original Mesh`, and set `CollisionEnabled` (`NoCollision`, `QueryOnly`, `PhysicsOnly`, `QueryAndPhysics`).
