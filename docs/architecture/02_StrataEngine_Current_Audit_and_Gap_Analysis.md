# 02 — Auditoría Real de StrataEngine y Análisis de Brechas (Gap Analysis)

Esta auditoría se realizó directamente sobre el código fuente real en `E:\StrataEngine` (~**61,129 líneas de C++20** en 203 archivos).

---

## 1. Radiografía Cuantitativa Actual de `E:\StrataEngine`

| Módulo | Archivos | Líneas C++ | Diagnóstico Rápido |
| :--- | :---: | :---: | :--- |
| **`Core`** | 48 | 12,677 | Muy sólido (ECS EnTT, Types, Animation, Procedural, Ocean). |
| **`RHI`** | 17 | 4,058 | Limpio y directo (DX12 funcional + base Vulkan/WGPU). |
| **`Renderer`** | 30 | 7,911 | Potente, pero `SceneRenderer.hpp` (2,434 líneas) es monolítico. |
| **`Assets`** | 18 | 5,836 | Excelente (`GltfImporter`, `StrataRetargeter`, `AnimationExporter`, `SceneCodec`). |
| **`Physics`** | 4 | 971 | Compacto y bien encapsulado (Jolt + `XpbdSolver.hpp`). |
| **`Audio`** | 6 | 721 | Limpio (miniaudio + base Steam Audio). |
| **`Gameplay`** | 16 | 2,955 | Funcional (`GameplayFramework`, `EnemyAISystem`, `S2DAnimRuntime`). |
| **`Editor`** | **64** | **26,000** | **42.5% de todo el motor vive aquí — contiene lógica que debería ser Runtime.** |

---

## 2. Los 6 Acoplamientos Críticos Detectados en el Código Real

### Problema #1 — Lógica de Runtime atrapada dentro de paneles ImGui del `Editor/`
Actualmente hay sistemas esenciales de ejecución viviendo dentro de `Editor/src/EditorUI/panels/`:
- `Editor/src/EditorUI/panels/AnimIKPanel.hpp` (**1,775 líneas**): Maneja el **GPU Skinning en vivo (DQS/LBS)**, los 3 ring-buffers DX12, la evaluación de `RigCtrl_*` y el auto-binding. Si cierras el editor y corres `Runtime/src/StandaloneMain.cpp`, **el juego standalone no tiene ese skinning**.
- `Editor/src/EditorUI/panels/Anim3DGraphPanel.hpp`: Contiene la instancia única (`ActiveInstance()`) del **`AnimConstructRuntime`** y la sincronización con el Player en modo Play.
- `Editor/src/EditorUI/panels/nodecode/NodeCodeVM.hpp` (**1,068 líneas**) y `material/MaterialGraphCompiler.hpp` (**1,136 líneas**): Están dentro de la carpeta `EditorUI/panels/`, acoplando la VM de lógica y el compilador de materiales al ejecutable del Editor.

### Problema #2 — Singletons globales de animación (1 solo personaje animado a la vez)
- `AutoRigLivePreviewState::Get()` y `AnimConstructLiveBridge::Get()` son **singletons únicos**.
- Esto funciona genial para editar 1 personaje protagonista, pero cuando tengas **1 jugador + 10 enemigos + 5 NPCs** en la misma escena, cada entidad necesita su **propia instancia de skinning y estado de animación** gestionada por un `AnimationRuntimeSystem` en `Gameplay/` o `Core/`.

### Problema #3 — Sistemas duplicados / heredados que confunden al usuario
Hoy conviven sistemas viejos y nuevos que hacen tareas parecidas:
- **Animación 3D**: `SkeletalAnimationComponent` (FBX viejo) vs. `AnimConstructComponent` (nuevo GLB/FBX/BVH/State Machine) y `Anim3DGraphAsset` (`.sanim3d.json`) vs. `AnimConstructAsset` (`.sanimconstruct.json`).
- **Scripting Visual**: `Construct Editor` vs. `Logic Graph` vs. `NodeCode Script` — conviene unificar la nomenclatura bajo **`Strata Construct`** (Logic Construct + Anim Construct + Geo Construct).

### Problema #4 — `EditorContext.cpp` (1,848 líneas) y `SceneRenderer.hpp` (2,434 líneas) como "God Files"
- `EditorContext.cpp` mezcla menús, shortcuts, Play-In-Editor, Undo/Redo, selección, carga de escenas y tick de todos los subsistemas.
- `SceneRenderer.hpp` concentra en un solo header pipelines, sombras, GI, picking GPU, post-procesado y shaders embebidos (`SceneShaders.hpp` ya rozó el límite MSVC `C2026` de 16 KB por literal de string).

### Problema #5 — Falta un Asset Registry central por GUID
- Hoy los assets se referencian por rutas de texto crudas (`std::string path`). Si mueves o renombras un `.smat.json`, `.sanim.json` o `.glb` en `Content/`, las escenas o constructs que apuntaban a esa ruta pierden la referencia.
- `AssetBrowserPanel.cpp` escanea el disco directamente en vez de consultar un `AssetRegistry` indexado con metadatos y miniaturas cacheadas.

### Problema #6 — Sobrecarga visual en la UI del Editor
- Como se observa en el editor actual, la barra superior de pestañas centrales acumula **11+ pestañas simultáneas** (`Plugins Manager`, `StrataFX`, `Geo Graph`, `Logic Graph`, `Construct Editor`, `Viewport`, `Shader Graph`, `3D Rig & IK`, `3D Anim Studio`...) y 3+ paneles apilados a la derecha (`Sky & Streaming`, `Inspector`, `Camera Optics`).
- En comparación con UE 5.9, el usuario pierde foco visual en el Viewport y le cuesta saber dónde empezar un flujo (ej. asignar una animación a un personaje).

---

## 3. Fortalezas Reales de StrataEngine (Que NO debemos perder)

Antes de refactorizar, es clave reconocer lo que StrataEngine **ya hace mejor o más rápido que motores mucho más grandes**:
1. **Compilación incremental ultrarrápida** (~15–35 s en C++20/MSVC vs. varios minutos en UE5).
2. **ECS moderno con EnTT**: Mucho más ligero y cache-friendly que `UObject`/`AActor`.
3. **Zero-friction AI / MCP nativo** (`StrataMcpBridge.cpp`): Control estructurado desde agentes IA.
4. **Pipeline de animación ya completo**: Mixamo Auto-Rigger + GVB Weights + Weight Paint + DQS + Foot-Locking IK + Spring-Damper Inertia + Retargeter (`.glb/.fbx/.bvh`) + Video-to-Mocap (`.mp4`) + Graph Editor + `Anim Construct`.
5. **Tecnologías de papers ya integradas**: WBOIT, Bent Cones, XPBD Cloth, CEDEC Anime Shader, Océano Matemático JONSWAP/Gerstner con flotabilidad física.

---

## 4. Tabla de Equivalencia Oficial: UE 5.9 → StrataEngine

| Concepto en UE 5.9 | Nombre Oficial en StrataEngine | Extensión de Archivo | Estado Actual |
| :--- | :--- | :--- | :--- |
| Level / World | **Scene / World** | `.strata.json` | Funcional (falta World Partition streaming completo) |
| Actor + Components | **Entity + Components (EnTT)** | Embebido / `.sprefab.json` | Funcional (mejorar Prefabs) |
| Blueprint Class | **Strata Construct** | `.sconstruct.json` | Funcional (unificar con Logic Graph) |
| Animation Blueprint / UAF | **Anim Construct** | `.sanimconstruct.json` | Recién creado (mover runtime fuera del Editor) |
| Anim Sequence | **Strata Anim Clip** | `.sanim.json` | Completo (Dope Sheet + Graph Editor + GLB/FBX) |
| Skeleton + Rigged Mesh | **Rigged Character** | `.schar.json` / `.sskel.json` | Completo (mover GPU skinning a Runtime) |
| Control Rig + IK Rig | **Procedural Rig** | Integrado en `Anim Construct` | Completo (Foot-Lock IK + Spring-Damper) |
| Material / Material Instance | **Strata Material / Instance** | `.smat.json` / `.smatinst.json` | `.smat.json` listo (agregar Instances ligeras) |
| Niagara VFX | **StrataFX** (Effekseer + GPU) | `.efkefc` / `.sfx.json` | Funcional |
| PCG Framework | **Geo Graph** | `.sgeograph.json` | Funcional (conectar con Terreno/Biomas) |
| Sequencer | **Timeline Studio** | `.sanim.json` / `.sseq.json` | Funcional |
| Content Browser + Registry | **Asset Explorer + Asset Registry** | `.smeta.json` (GUID) | Parcial (falta índice GUID central) |
| Outliner / Details | **Scene Tree / Inspector** | UI | Funcional (refinar ergonomía) |
