# 1. Getting Started & Project Launcher

## Strata Launcher
When you open `StrataEditor.exe`, the **Strata Launcher** appears before loading the workspace:
- **Recent Projects**: Click any previously opened `.sproject.json` project to launch directly into its startup scene.
- **Open Project...**: Browse to any existing `.sproject.json` file on disk.
- **New Project**: Enter a project name, choose a target folder, and pick a starter template:
  - **Empty**: Clean blank scene.
  - **3D**: Starter lighting, camera, and 3D floor.
  - **2D / HD-2D**: Pre-configured for pixel-perfect sprites in a 3D lit world.

You can return to the launcher at any time via **File → Switch Project...**.

---

## Project Folder Structure
Each StrataEngine project is self-contained inside its own directory:
```text
MyProject/
├── MyProject.sproject.json   # Project manifest (name, startupScene)
├── Scenes/                   # Scene files (.strata.json)
├── Content/                  # Materials (.smat.json), Models (.glb), Rigs (.srig.json), GeoGraphs (.sgeo.json)
└── Sprites/                  # Sprite flipbooks (.sflip.json), S2D Anim Graphs, Character Presets (.schar2d.json)
```

---

## Opening & Saving Scenes
- **File → New Scene**: Creates a clean empty scene and clears the scene Undo/Redo stack.
- **File → Open Scene... (`Ctrl+O`)**: Loads a `.strata.json` scene (restoring entities, meshes, materials, lighting, sky, post-FX, camera, and procedural terrain).
- **File → Open Recent**: Lists the last 10 opened/saved scenes (with a **Clear Recent List** option).
- **File → Save Scene (`Ctrl+S`)**: Saves all entities and every active editor/renderer setting into `.strata.json`.
