# 4. 2D Sprite Studio & 2D Anim Studio (S2D)

StrataEngine includes a full **HD-2D / 2D Sprite** pipeline that renders crisp animated sprites inside 3D lit environments with real alpha-cutout shadows.

## 2D Sprite Studio (`.sflip.json`)
1. Open **2D Sprite Studio** from the **Window** menu.
2. **Per-Clip Sprite Sheets**:
   - Create clips (`Idle`, `Walk`, `Run`, `Attack`, `Hit`, `Dead`).
   - Each clip can use its **own separate sprite sheet** (`Browse Clip Texture...`) and its own `Grid Cols / Grid Rows` (or inherit the asset default).
   - Use **Slice Clip Frames** to auto-slice frames from the grid and preview them live in the **Live Flipbook Preview** pane.
3. **Keep Character Scale (Auto / Pixel Scale Lock)**:
   - Enabled by default: computes each clip's world-space size from its real frame pixel dimensions and `Pixels Per Unit` (e.g. `16.0`), so switching from `Idle` (24×32) to `Attack` (43×37) never stretches or shrinks the character.
   - You can also override `Clip World Size` manually or click **Recalculate from Pixels**.
4. **Pixel-Perfect & Ground Alignment**:
   - Toggle **Pixel Perfect** in the Inspector to use nearest-neighbor point filtering (`D3D12_FILTER_MIN_MAG_MIP_POINT`) with zero blur.
   - Bottom-padding auto-detection + `Ground Offset Y` keeps character feet aligned cleanly on the ground.
5. Click **Save .sflip**, **Spawn Sprite 2D**, or **Apply to Selected**.

---

## 2D Anim Studio (`S2D`)
- **Anim Source (`.sanimsrc.json`)**: Maps semantic animation sequences (`Idle`, `Run`, `Attack`, etc.) to `.sflip.json` clips and notify events.
- **Anim Graph (`.sanimbp.json`)**: State-machine-driven 2D animation controller with transitions and directional multi-way flipbooks (W/A/S/D facing).
- **Character Presets (`.schar2d.json`)**: Save ready-to-use 2D character configurations and assign them to Player or **Enemy Variant Pools** so enemies spawn with randomized visual variants.
