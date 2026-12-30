# StrataEngine — Resumen de Cambios y Guía de Verificación (`v0.3.0-alpha` → `2085f94`)

Todos los cambios listados abajo **ya están compilados en Release (0 errores)** y sincronizados en:
- `E:\StrataEngine\Bin\StrataEditor.exe`
- `E:\StrataEngine\Bin\StrataRuntime.exe`

---

## 1. Animación, Retargeting, Video-to-Mocap y `Anim Construct`

| Mejora | Qué hace | Cómo probarla en `StrataEditor.exe` |
| :--- | :--- | :--- |
| **`Anim Construct` (`.sanimconstruct.json`)** | Equivalente nativo de StrataEngine al *Animation Blueprint* (máquina de estados `Idle`/`Walk`/`Run`/`Jump`, parámetros, transiciones con cross-fade suave). | Botón **`Anim Studio`** en la barra superior → pestaña `Anim Construct (.sanimconstruct.json)` → mueve el slider `Speed`. |
| **Componente `Anim Construct` en el Inspector** | Permite conectar animaciones y constructs a cualquier personaje en 2 clics (o arrastrando desde el Asset Explorer). | Selecciona el dummy → Inspector → **`+ Add Component`** → **`Anim Construct (GLB / FBX / BVH / State Machine)`**. |
| **Importación y Retargeting `.glb` / `.gltf`** | Parser nativo de glTF 2.0/GLB con SLERP, mapeo automático por `HumanoidRole` y filtro One-Euro. | En el Inspector (`Assign / Import Anim` o `Quick Pick Anim`) o en `Timeline` → **`Import & Retarget (.fbx/.bvh/.glb)`** → elige `caminar.glb`. |
| **Video-to-3D-Mocap (`.mp4/.mov/.avi/.webm`)** | Extrae 3D Pose con **MediaPipe 1.5 Tasks API** (`pose_landmarker_full.task` ya descargado) → BVH → `StrataAnimClip` + filtro **One-Euro** + extracción de marcha procedural. | Panel **`Timeline`** → **`Import from Video (.mp4)`**, **`Smooth (1-Euro)`** y **`Extract Procedural Gait`**. |
| **Procedural Rig en Tiempo Real (Sprint 3)** | **Foot-Locking IK** analítico de 2 huesos (elimina *foot sliding* con indicadores `[L:LOCK]` / `[R:LOCK]`) + **Spring-Damper Inertia** exacta de Holden. | Botones **`Foot-Lock IK`** y **`Spring Inertia`** en `Timeline`, en el Inspector (`Anim Construct`) o en `3D Rig & IK`. |
| **Runtime Multi-Personaje (Fase 3)** | `AnimationRuntimeSystem` 100% desacoplado del Editor: anima múltiples personajes simultáneos con DQS + Foot-Lock IK + Spring Inertia sin llenar el Scene Tree de `RigCtrl_*`. | Agrega `Anim Construct` a 2+ personajes en escena; funciona igual en **`StrataEditor.exe`** y **`StrataRuntime.exe`**. |
| **Sincronización en Modo Play** | En Play Mode, `WASD` / `Gamepad` (`Speed`, `IsGrounded`, `IsJumping`) cambian automáticamente entre `Idle` → `Walk` → `Run` → `Jump`. | Presiona **`Play`** en la barra superior y muévete con `WASD` o mando. |

---

## 2. Océano Matemático y Mundos Procedurales

| Mejora | Qué hace | Cómo probarla en `StrataEditor.exe` |
| :--- | :--- | :--- |
| **Océano Matemático (JONSWAP + 16-Wave Gerstner)** | Dispersión física ($\omega = \sqrt{gk}$), normales analíticas, material translúcido IOR 1.333, presets (`Calm Tropical`, `Open Ocean`, `Stormy Gale`, `Tsunami Swell`). | Barra superior → **`Terrain & Ocean`** → **`Spawn / Rebuild Ocean`**. |
| **Flotabilidad Física en Tiempo Real** | Cualquier objeto con `tag = "Buoyant"` flota y se inclina físicamente siguiendo las olas. | En **`Terrain & Ocean`** → clic en **`+ Buoyant Crate`**. |
| **PCG consciente de la línea de costa (Fase 6)** | `Run PCG Biome Scatter` detecta el nivel del mar del Océano Matemático y nunca planta árboles bajo el agua. | Genera terreno + océano → clic en **`Run PCG Biome Scatter`**. |

---

## 3. Arquitectura Clean-Room (Fases 1 a 6)

| Fase | Qué cambió | Cómo probarlo en `StrataEditor.exe` |
| :--- | :--- | :--- |
| **Fase 1 — UI/UX Limpia** | Level Editor enfocado (Viewport protagonista), **Mode Switcher** arriba (`Select` \| `Terrain & Ocean` \| `Rig & Paint` \| `Anim Studio` \| `Construct` \| `Shader`), **`Play`** en 1 clic, **`Ctrl+Space`** (ocultar/mostrar barra inferior) y **`Ctrl+P`** (Quick Palette). | Abre `StrataEditor.exe`, prueba **`Ctrl+P`**, **`Ctrl+Space`** y los botones del Mode Switcher (o `Window -> Clean Level Editor Layout` si tenías un `imgui.ini` viejo). |
| **Fase 2 — Asset Registry por GUID + Persistencia** | Índice central por UUID v4 (`.smeta.json`), **Quick-Pickers** de 1 clic en el Inspector, y guardado/carga automática de `AnimConstruct` y `Océano` en `.strata.json`. | En el Inspector (`Anim Construct`) abre el dropdown **`Quick Pick Anim (Content/)...`**. Guarda escena (`Ctrl+S`) y recárgala (`Ctrl+O`). |
| **Fase 4 — Subsystems & Enhanced Input Contexts** | `Core/Subsystems.hpp` + `Core/InputContextStack.hpp` (prioridad `UIMenu` > `Vehicle` > `Gameplay` > `Editor`) + limpieza automática al salir de Play. | Entra a **Play**, pausa/abre menú y presiona **Stop**; el estado pre-Play se restaura limpio. |
| **Fase 5 — Material Instances + Shader Hot-Reload (`F5`)** | Instancias `.smatinst.json` con herencia por GUID (0 ms) + recarga en vivo de `Shaders/*.hlsl` sin cerrar el editor. | Inspector → Material → **`Save Instance`**. Edita `Shaders/LitPBR.hlsl` y presiona **`F5`**. |
| **Fase 6 — Compute Shader DQS + 4 Tools MCP** | `Shaders/SkinningDQS.hlsl` + comandos MCP `asset_registry_query`, `ocean_configure_and_spawn`, `anim_construct_attach`, `shader_hot_reload`. | Revisar `Shaders/SkinningDQS.hlsl` y `Editor/src/StrataMcpBridge.cpp`. |

---

## 4. Documentación de Arquitectura Generada
- Índice maestro: `docs/architecture/00_INDEX_StrataEngine_Architecture_MasterPlan.md` (8 documentos completos del `00` al `07`).
