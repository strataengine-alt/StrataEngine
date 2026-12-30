# 07 — Roadmap de Reajuste y Modernización por Fases (Sin Regresiones)

Este roadmap organiza toda la re-arquitectura de **StrataEngine** en **6 fases incrementales**. Cada fase compila en **Release con 0 errores** y deja el editor 100% usable al finalizar, sin "big-bang rewrites" peligrosos.

---

## Mapa Visual del Roadmap

```mermaid
flowchart LR
    F1["Fase 1 (1-2 días)<br/>Limpieza de UI &<br/>Layout Level Editor"] --> F2["Fase 2 (2-3 días)<br/>Asset Registry por GUID<br/>+ Serialización AnimConstruct"]
    F2 --> F3["Fase 3 (3-4 días)<br/>Runtime Desacoplado:<br/>Multi-Entity Animation & Skinning"]
    F3 --> F4["Fase 4 (2-3 días)<br/>Subsystems + PIE Limpio<br/>+ Enhanced Input Contexts"]
    F4 --> F5["Fase 5 (3-4 días)<br/>Renderer Modular +<br/>HLSL Externo + Material Instances"]
    F5 --> F6["Fase 6 (3-5 días)<br/>GPU Compute Skinning +<br/>World Partition + Exportador Standalone"]
```

---

## Fase 1 — Rediseño de UI/UX del Editor (Impacto visual inmediato, riesgo mínimo)
**Objetivo**: Eliminar el ruido de las 11+ pestañas abiertas a la vez y hacer que el editor se sienta limpio, profesional e intuitivo desde el segundo 1.

- **Tareas**:
  1. Reducir las ventanas abiertas por defecto al arrancar a: **Scene Tree** (izquierda), **Viewport** (centro, 70%), **Inspector / World & Sky / Camera** (derecha en 3 tabs), y **Asset Explorer / Timeline / Console** (abajo).
  2. Agregar **Mode Switcher** en la barra superior (`Select` | `Terrain & Ocean` | `Rig & Paint`).
  3. Hacer que **Construct Editor**, **Anim Construct Studio**, **Shader Graph**, **Geo Graph**, **StrataFX** y **Plugins Manager** se abran bajo demanda (al hacer doble clic en un asset del Asset Explorer, clic en `Open in...` del Inspector o desde el menú `Window`).
  4. Agregar atajo **`Ctrl + Space`** para mostrar/ocultar el panel inferior (Content Drawer) y **`Ctrl + P`** (Quick Command/Asset Palette).
  5. Agregar **Drag & Drop de `.smat.json` directo al Viewport** usando `PickEntityGpu`.
- **Archivos principales**: `EditorContext.cpp`, `ToolPanelManager`, `AssetBrowserPanel.cpp`, `ViewportPanel.cpp`.
- **Criterio de terminado**: El editor abre limpio con el Viewport al 70%, todas las herramientas abren en 1 clic/doble clic, y compila Release con 0 errores.

---

## Fase 2 — Asset Registry por GUID + Persistencia Total de Escenas
**Objetivo**: Que nunca se rompa una referencia al mover archivos y que `AnimConstructComponent` + `OceanConfig` se guarden/carguen automáticamente con `.strata.json`.

- **Tareas**:
  1. Crear `Assets/include/Assets/AssetRegistry.hpp` (escaneo rápido de `Content/` leyendo/creando `.smeta.json` con GUID y tipo de asset).
  2. Conectar `AssetBrowserPanel.cpp` y los pickers del `InspectorPanel.cpp` al `AssetRegistry` (dropdowns instantáneos de `Anim Construct`, `Materials`, `Clips`, `Characters` sin abrir diálogo de Windows cada vez).
  3. Serializar `AnimConstructComponent` y el estado de `StrataOceanSystem` en `Assets/include/Assets/SceneCodec.hpp` (`SceneSerializer.cpp`).
- **Criterio de terminado**: Guardar una escena con un personaje animado con `.glb` y un Océano Matemático, cerrar el editor, reabrir la escena y ver todo funcionando automáticamente.

---

## Fase 3 — Desacoplar Runtime de Animación y Scripting fuera de `Editor/`
**Objetivo**: Permitir **múltiples personajes animados simultáneamente** (Player + Enemigos + NPCs) y que funcionen igual en `StrataEditor.exe` y en `StrataRuntime.exe`.

- **Tareas**:
  1. Crear `Gameplay/include/Gameplay/AnimationRuntimeSystem.hpp` + `Renderer/include/Renderer/SkeletalSkinningSystem.hpp` con una tabla `unordered_map<entt::entity, SkeletalRuntimeInstance>` (reemplazando el singleton único `AutoRigLivePreviewState::Get()` para reproducción).
  2. Mover `NodeCodeVM.hpp` de `Editor/src/EditorUI/panels/nodecode/` a `Gameplay/include/Gameplay/ConstructVM.hpp`.
  3. Dejar `AnimIKPanel.hpp` y `Anim3DGraphPanel.hpp` como **editores puros de UI** que editan assets y envían comandos al `AnimationRuntimeSystem`.
  4. Unificar `SkeletalAnimationComponent` dentro de `AnimConstructComponent` (manteniendo compatibilidad al cargar escenas viejas).
- **Criterio de terminado**: 3+ personajes diferentes en la misma escena reproduciendo distintas animaciones `.glb`/`.fbx` con DQS + Foot-Locking IK al mismo tiempo, y `StrataRuntime.exe` reproduciéndolos sin depender de `Editor/`.

---

## Fase 4 — Programming Subsystems, Enhanced Input Contexts y PIE Limpio
**Objetivo**: Eliminar el monolito de `EditorContext.cpp` (1,848 líneas) y profesionalizar el ciclo Play-In-Editor.

- **Tareas**:
  1. Crear `Core/include/Core/Subsystems.hpp` (`EngineSubsystem`, `WorldSubsystem`, `EditorSubsystem`).
  2. Dividir `EditorContext.cpp` en 4 servicios claros: `EditorSceneService`, `EditorPlayService`, `EditorSelectionService`, `EditorMenuService`.
  3. Implementar `InputContextStack` (Gameplay / Vehicle / UI Menu) para que abrir un menú pause automáticamente el movimiento del Player.
  4. Snapshot completo de `StrataWorld` al entrar a **Play** y restauración limpia al presionar **Stop**.
- **Criterio de terminado**: Entrar y salir de Play 10 veces seguidas sin fugas de memoria ni entidades desacomodadas; `EditorContext.cpp` reducido a < 600 líneas.

---

## Fase 5 — Renderer Modular (Render Graph) + HLSL Externo + Material Instances
**Objetivo**: Terminar con el monolito `SceneRenderer.hpp` (2,434 líneas), eliminar el límite `C2026` de shaders embebidos y soportar Material Instances instantáneas.

- **Tareas**:
  1. Extraer todos los shaders de `SceneShaders.hpp` y `ScenePostShaders.hpp` a archivos `.hlsl` en `Shaders/` con **Hot-Reload en vivo** (`F5` recarga shaders sin cerrar el editor!).
  2. Dividir `SceneRenderer.hpp` en pases dedicados (`ShadowPass`, `OpaquePBRPass`, `OceanPass`, `TranslucentOITPass`, `PostProcessPass`, `EditorOverlayPass`).
  3. Mover `MaterialGraphCompiler.hpp` a `Renderer/` y agregar soporte de **Material Instances (`.smatinst.json`)**.
- **Criterio de terminado**: Cambiar un parámetro de color/roughness en una Material Instance toma 0 ms; editar `LitPBR.hlsl` se refleja en vivo en el Viewport sin recompilar C++.

---

## Fase 6 — Escala AAA: Compute Shader Skinning, World Partition y Exportación Multi-Plataforma
**Objetivo**: Preparar StrataEngine para juegos completos de mundo abierto, WebGPU y Quest/Mobile.

- **Tareas**:
  1. Mover Dual Quaternion Skinning a un **Compute Shader (`Shaders/SkinningDQS.hlsl`)** para animar 50+ personajes a 60+ FPS.
  2. Conectar `Geo Graph (PCG)` con `WorldPartition` (celdas 64x64m) y la línea de costa de `StrataOceanSystem`.
  3. Actualizar el exportador **Standalone Win64** y **WebGPU (`WGPU`)** usando el nuevo Runtime desacoplado de las Fases 3–5.
  4. Ampliar `StrataMcpBridge.cpp` para exponer `AssetRegistry`, `AnimConstruct`, `Ocean` y `GeoGraph` a agentes IA con cero fricción.
- **Criterio de terminado**: Exportar un mini-juego jugable (Player animado con `Anim Construct` + Terreno + Océano + Enemigos) a `StrataRuntime.exe` en 1 clic.
