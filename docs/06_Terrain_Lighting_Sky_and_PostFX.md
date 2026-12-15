# 6. Terrain, Sky, StrataBake GI & Post-FX

## Terrain & Scatter
1. Open **Terrain & Scatter** and configure `Resolution`, `World Size (m)`, `Height Scale`, `Noise Frequency`, and `Terrain Seed`.
2. Click **Generate Procedural Terrain** to create a heightfield mesh (`procedural://terrain?...`) with uniform world-space UVs (4 m per tile).
3. **Automatic Grounding & Export**: Both the Player and Enemies automatically walk over the terrain hills and valleys, and exported `.exe` games rebuild the exact procedural terrain automatically.
4. Use **Run PCG Biome Scatter** to populate rocks and trees across valid slopes and altitudes.

---

## Sky & Streaming
- Toggle **Physical Sky (Rayleigh + Mie + Sun + Stars)** and adjust **Time of Day (h)** (with presets for Sunrise, Noon, Golden Hour, Night) or enable the automatic Day/Night cycle.
- **Sync with Directional Light**: Link your scene's `DirectionalLight` rotation directly to the sun's azimuth and elevation.
- Configure **Height Fog + Solar In-Scattering** and **World Grid Streaming (`.sbake` bricks)** for large open worlds.

---

## StrataBake (Baked GI — 0% Real-Time Ray Tracing)
- Open **StrataBake (GI Baker)** to bake indirect lighting without real-time ray tracing overhead.
- Baked `.sbake` data is saved alongside your `.strata.json` scene and loaded automatically in `StrataRuntime.exe`.

---

## Post-FX & Grading + Camera Optics
- **Post-FX & Grading**: Control **Exposure**, **ACES Filmic** tone mapping, **Bloom**, **HDRI Skybox**, **FXAA**, and color presets (`Cinematic AgX`, `Cinematic ACES`, `Neutral`, `Warm Sunset`, `Noir`).
- **Camera Optics**: Physical exposure (`Aperture`, `Shutter`, `ISO`), **Depth of Field** (bokeh + auto-focus), **Motion Blur**, and **Film Grain**.
