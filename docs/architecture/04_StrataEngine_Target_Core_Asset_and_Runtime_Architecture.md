# 04 — Arquitectura Objetivo: Core, Asset Registry y Runtime Desacoplado

Este documento define la arquitectura objetivo del núcleo de **StrataEngine** para lograr la misma claridad e interconexión de UE 5.9, manteniendo la velocidad y ligereza de C++20 + EnTT.

---

## 1. Principio Central: "El Juego Nunca Depende del Editor"

Toda lógica que se ejecuta al jugar **debe vivir fuera de `Editor/`**, de modo que **`StrataEditor.exe` (Play-In-Editor)** y **`StrataRuntime.exe` (Juego Exportado Win64 / WebGPU / Quest / Android)** ejecuten exactamente el mismo código.

```mermaid
flowchart TB
    subgraph Apps["Ejecutables"]
        ED[StrataEditor.exe<br/>UI ImGui + Asset Editors + MCP]
        RT[StrataRuntime.exe / WGPU / Mobile<br/>Ejecutable Final del Juego]
    end

    subgraph EngineCore["Motor Compartido (100% Runtime)"]
        SUB[StrataSubsystemManager<br/>Engine / World / PlaySession]
        AR[AssetRegistry<br/>GUID + Metadata + Async Cache]
        WLD[StrataWorld<br/>EnTT Registry + Scene Hierarchy + World Partition]
        ANIM[AnimationRuntimeSystem<br/>Multi-Entity AnimConstruct + FootLock + DQS GPU]
        VM[ConstructRuntimeVM<br/>Lógica Visual + SignalBus]
        GF[GameplayFramework<br/>GameMode + InputContexts + CharacterController]
        PHY[Physics + Audio + Ocean/PCG]
        RND[StrataRenderGraph + MaterialSystem]
    end

    ED --> SUB
    RT --> SUB
    SUB --> AR
    SUB --> WLD
    WLD --> ANIM
    WLD --> VM
    WLD --> GF
    WLD --> PHY
    ANIM --> RND
    WLD --> RND
    AR --> RND
    AR --> ANIM
```

---

## 2. Nuevo Sistema de Subsystems (`Core/include/Core/Subsystems.hpp`)

Inspirado en los *Programming Subsystems* de UE 5.9, pero implementado con C++20 ligero (cero overhead de reflexión pesada):

- **`EngineSubsystem`** (nace al arrancar el ejecutable):
  - `AssetRegistrySubsystem`
  - `InputSubsystem` (Enhanced Input Contexts: Gameplay, UI, Vehicle, Editor)
  - `AudioSubsystem` (miniaudio)
  - `PluginManagerSubsystem`
- **`WorldSubsystem`** (nace al cargar una escena y se destruye limpiamente al cerrar escena o salir de Play-In-Editor):
  - `AnimationRuntimeSubsystem` (evalúa TODOS los `AnimConstructComponent` + `ProceduralRig` + `GPU Skinning` de todos los personajes de la escena)
  - `PhysicsWorldSubsystem` (Jolt + XPBD)
  - `OceanWorldSubsystem` (JONSWAP/Gerstner + flotabilidad)
  - `WorldPartitionSubsystem` (celdas activas alrededor del jugador)
  - `ConstructVMSubsystem` (ejecuta todos los `NodeCodeComponent` / `Strata Construct` en modo Play)
- **`EditorSubsystem`** (solo compilado en `StrataEditor`):
  - `SelectionSubsystem`, `UndoHistorySubsystem`, `AssetImportSubsystem`, `McpAutomationSubsystem`.

**Beneficio inmediato**: Adiós a `EditorContext.cpp` de 1,848 líneas y adiós a fugas de estado cuando sales de modo Play!

---

## 3. Asset Registry por GUID (`Assets/include/Assets/AssetRegistry.hpp`)

### Problema actual
Las escenas y componentes guardan rutas absolutas/relativas en texto (`"Content/Animations/caminar.sanim.json"`). Si el usuario mueve `caminar.sanim.json` a otra carpeta, la referencia se rompe.

### Solución Clean-Room
1. Cada asset en `Content/` tiene un pequeño archivo hermano `.smeta.json` (ya empezamos a usar `.smeta.json`!) con:
   ```json
   {
     "guid": "9f8c2a10-4b7e-4d91-a221-8c3f1120b4e9",
     "type": "StrataAnimClip",
     "sourceFile": "caminar.glb",
     "dependencies": ["..."]
   }
   ```
2. Al arrancar, `AssetRegistrySubsystem` escanea `Content/` en un hilo secundario (< 50 ms) y construye dos mapas en memoria:
   - `GUID -> AssetMetadata` (ruta actual, tipo, timestamp, thumbnail).
   - `Type -> vector<GUID>` (ej. dame todos los `AnimConstruct` o todos los `StrataMaterial` al instante para los dropdowns del Inspector!).
3. En escenas y componentes guardamos `AssetRef { guid, lastKnownPath }`: si el archivo se movió de carpeta, el `guid` lo encuentra automáticamente y actualiza `lastKnownPath`.

---

## 4. Gameplay Framework + Input Contexts (`Gameplay/`)

Manteniendo la composición pura de EnTT (sin herencia profunda de `AActor`):
- **`GameModeConfig`** (guardado en la escena `.strata.json`): define qué Prefab es el Player, qué `AnimConstruct` usa por defecto, y el `InputContext` inicial.
- **`InputContextStack`** (como *Enhanced Input* de UE 5.9):
  - Prioridad 100: `UI_MenuContext` (cuando abres pausa/inventario, captura navegación y bloquea disparo/salto).
  - Prioridad 50: `VehicleContext` (cuando el jugador sube al carro!).
  - Prioridad 10: `CharacterLocomotionContext` (`Move` WASD/Stick, `Look` Mouse/RightStick, `Sprint`, `Jump`).
- **Play-In-Editor (PIE) con Snapshot Limpio**:
  - Al dar **Play**, se clona/serializa el estado del `StrataWorld` en memoria; al dar **Stop**, se restaura exactamente el mundo del editor sin residuos de física, partículas ni transformaciones modificadas.

---

## 5. Reubicación de Archivos (De `Editor/` hacia `Core/` y `Gameplay/`)

| Archivo Actual (Acoplado al Editor) | Nuevo Hogar (Runtime Compartido) |
| :--- | :--- |
| `Editor/src/EditorUI/panels/nodecode/NodeCodeVM.hpp` | `Gameplay/include/Gameplay/ConstructVM.hpp` |
| `Editor/src/EditorUI/panels/material/MaterialGraphCompiler.hpp` | `Renderer/include/Renderer/MaterialGraphCompiler.hpp` |
| GPU Skinning + Ring Buffers en `AnimIKPanel.hpp` | `Renderer/include/Renderer/SkeletalSkinningSystem.hpp` |
| Tick multi-personaje en `Anim3DGraphPanel.hpp` | `Gameplay/include/Gameplay/AnimationRuntimeSystem.hpp` |
| `EditorContext.cpp` (monolito 1,848 líneas) | Dividido en `EditorApp`, `EditorViewportService`, `EditorSceneService`, `EditorPlayService` |
