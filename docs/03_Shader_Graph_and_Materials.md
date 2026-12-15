# 3. Shader Graph & PBR Materials

The **Shader Graph** lets you build, preview, and save reusable PBR materials (`.smat.json`) visually.

## Opening & Managing Multiple Tabs
- Open **Shader Graph** from the **Window** menu, double-click any `.smat.json` in **Asset Explorer**, or click **Open in Shader Graph** in the **Inspector**.
- You can keep **multiple materials open in tabs** at the same time and switch freely between them.
- Each tab maintains its own independent **Undo / Redo** stack (`Ctrl+Z` / `Ctrl+Y` while Shader Graph is focused).

---

## Building a Material
1. Click **+ Add** (or right-click the canvas) to add nodes:
   - **Inputs**: `Base Color`, `Metallic`, `Roughness`, `TextureSample`, `TexCoord`, `Panner`, `Time`.
   - **Color & Math**: `Multiply`, `Add`, `Lerp`, `Color Correction` (Hue/Saturation/Contrast/Brightness), `Clamp`, `Fresnel`.
   - **Output**: `PBR Output` (`Base Color`, `Metallic`, `Roughness`, `Emissive`, `Albedo Map`, `Normal Map`, `M/R Map`, `UV`).
2. **Drag-and-Drop Textures**: Drag any `.png`/`.jpg` from **Asset Explorer** onto the canvas to create a `TextureSample` node.
3. **Copy & Paste Nodes**: Select nodes and press `Ctrl+C` / `Ctrl+V`.
4. **UV Controls**: Adjust `U/V Tiling`, `U/V Offset`, and `UV Rotation (deg)` directly in the right-hand properties panel or drive them dynamically with `TexCoord` + `Panner`.

---

## Live 3D Material Preview & Applying to Objects
- The **3D Material Preview** sphere renders with Studio IBL and ACES Filmic tone mapping so metallic and dielectric materials match the main viewport.
- Click **Save** to write `.smat.json`, **Apply Sel** to assign to the currently selected entity, or **drag and drop** any `.smat.json` from **Asset Explorer** directly onto a 3D object in the viewport.
- Use **Auto-Match Maps** in the Inspector to automatically bind `Albedo`, `Normal`, `Metallic`, and `Roughness` textures from a folder by filename convention.
