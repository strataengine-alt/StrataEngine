# 01 — StrataEngine vs. Unreal Engine 5: Auditoría Real de Brechas (Gap Analysis)

> **Base de auditoría:** Código real de `E:\StrataEngine` (post-commit `7d13e86`: importador nativo `ufbx`, `AnimatorComponent`, `CWBVHBuilder`, `StrataGameplayVM`, `GeoGraph`, `StrataRigGraph`, `StrataWebExporter`).

---

## 1. Resumen Ejecutivo: Dónde está StrataEngine hoy

StrataEngine ya superó la etapa de "visor 3D de juguete" y cuenta con una arquitectura modular sólida en **C++20 / DirectX 12 / EnTT / Jolt Physics / XAudio2 / ImGui Docking** con ~25+ subsistemas reales. Sin embargo, para competir en **productividad real para crear videojuegos comerciales** frente a Unreal Engine 5 (especialmente en visual scripting, animación y herramientas de producción), el análisis del código fuente revela **3 cuellos de botella estructurales**:

1. **Fragmentación interna en Animación 3D**: Actualmente coexisten **3 subsistemas desconectados** (`Assets/SkeletalAnimPlayer.hpp` con skinning en CPU vía `ufbx_evaluate_scene` cada frame, `Core/Anim/AnimatorComponent.hpp` + `GlobalSkinningBuffer.hpp` + `SkinnedMesh.hlsl`, y `Core/Animation/StrataRigGraph.hpp` + `StrataAnimGraphSIMD.hpp`).
2. **Ergonomía de Visual Scripting (`Logic Graph` / `StrataGameplayVM`)**: La VM de bytecode en registros (`Core/include/StrataGraph/StrataGameplayVM.hpp`) es excelente como cimiento (soporta `YIELD_DELAY` con fibers y `SignalBus`), pero carece de **Funciones/Macros reutilizables**, **Arrays/Structs**, **Timelines**, **búsqueda contextual al soltar un pin** y **debugging visual en vivo**.
3. **Ausencia de subsistemas de producción clave**: VFX/Partículas GPU, NavMesh 3D real (`Recast/Detour`), Cinemáticas/Sequencer multipista, UI reactiva basada en eventos, Asset Cooking (`KTX2`/`meshoptimizer`) y Profiler GPU/CPU real (`Tracy`).

---

## 2. Comparativa Detallada: Visual Scripting (`Logic Graph` vs. UE5 Blueprints)

| Capacidad | Estado actual en StrataEngine (`StrataGameplayVM.hpp` + `NodeCodeGraphPanel.hpp`) | Estándar UE5 Blueprints | Brecha / Qué falta agregar |
| :--- | :--- | :--- | :--- |
| **Modelo de ejecución** | Bytecode VM en registros (`27` opcodes en `StrataGameplayVM.hpp`) + fibers `YIELD_DELAY` | VM bytecode (`Kismet`) + compilación rápida | Agregar opcodes `CALL_FUNC`, `RET`, `ARRAY_*`, `MAP_*`, `FOR_EACH` |
| **Tipos de datos (`ValueTag`)** | `Bool`, `Int`, `Float`, `Vec3`, `Entity`, `String` | + `Quat/Rotator`, `Transform`, `Color`, `Arrays`, `Sets`, `Maps`, `Structs`, `Enums`, `ObjectRef` | Extender `VMValue` con contenedores tipados (`Array`, `Struct`, `Quat`) y tipos de assets |
| **Reutilización y modularidad** | Grafo monolítico por objeto o misión (`SignalBus` global) | **Funciones**, **Macros**, **Function Libraries**, **Interfaces** y **Event Dispatchers** | Subgrafos/Funciones con pines de entrada/salida y librerías compartidas `.slib.json` |
| **Nodos latentes / Curvas** | Solo `YIELD_DELAY` | `Timeline` (curvas float/vector/color), `MoveComponentTo`, `Async Load`, `Retriggerable Delay` | Nodo **`Timeline`** con editor de curvas Bézier + `Tween / Ease` |
| **Ergonomía del editor de nodos** | Menú `+ Add`, arrastrar pines, copiar/pegar básico | **Pin-drag context menu** (arrastrar un cable al vacío abre búsqueda filtrada por tipo), **Reroute nodes**, **Comment boxes**, **Auto-layout** | Implementar búsqueda contextual filtrada por `PinType` al soltar cable + Reroute + Comment Boxes |
| **Debugging en tiempo real** | Panel `Script VM Debugger` básico | **Breakpoints (`F9`)**, **Step Over/Into**, **cables iluminados en vivo** al ejecutarse y **Watch Values** flotantes sobre pines | Trazado de flujo en vivo por frame en `NodeCodeGraphPanel.hpp` + inspección de variables en pausa |
| **Scripting híbrido (Texto + Nodos)** | Solo nodos JSON (`NodeCodeCompiler`) | Blueprints + C++ (`UCLASS`/`UFUNCTION` reflejados) | Embebido de **Luau** (o C++ Hot-Reload DLL) exponiendo funciones automáticamente como nodos del `Logic Graph` |

---

## 3. Comparativa Detallada: Sistema de Animaciones 3D y 2D

| Capacidad | Estado actual en StrataEngine | Estándar UE5 (AnimGraph / Control Rig / PaperZD) | Brecha / Qué falta agregar |
| :--- | :--- | :--- | :--- |
| **Skinning en GPU** | `SkeletalAnimPlayer.hpp` evalúa `ufbx_evaluate_scene` en **CPU** y re-sube vértices cada frame; `GlobalSkinningBuffer.hpp` y `SkinnedMesh.hlsl` existen pero aún no reemplazan el path CPU | 100% GPU Linear Blend / Dual-Quaternion Skinning con paletas en `StructuredBuffer` | **Prioridad #1**: Conectar `AnimatorComponent` → `GlobalSkinningBuffer` → `SkinnedMesh.hlsl` y eliminar el skinning CPU por frame en `SkeletalAnimPlayer` |
| **State Machines 3D** | Solo existe State Machine visual para 2D (`S2DAnimEditorPanel.hpp`); en 3D solo `CrossFadeTo()` por código en `AnimatorComponent.hpp` | **Anim State Machine** visual con reglas de transición, *Conduits*, *Aliases* y *Sync Groups* | Crear editor visual de **3D Anim State Machine** (`.sanim3d.json`) evaluado por `AnimatorComponent` |
| **Blend Spaces 1D / 2D** | No existe | Blend Space 1D (velocidad) y 2D (velocidad + ángulo de strafe) con triangulación Delaunay | Implementar `BlendSpace1D` / `BlendSpace2D` sobre `SoAPoseBuffer` SIMD (`StrataAnimGraphSIMD.hpp`) |
| **Transiciones instantáneas** | Cross-fade lineal de 2 capas (`AnimatorComponent.hpp`) | **Inertialization** (Gears of War / UE5): transición sin costo doble de muestreo | Agregar nodo `Inertialize` (~120 líneas C++, gran ahorro CPU) |
| **Anim Notifies & Montages** | `AnimNotifyEvent` struct en `StrataAnimGraphSIMD.hpp` sin editor ni disparo conectado a Audio/Gameplay | Notifies visuales en timeline (pasos, hitbox de espada, VFX) + Montages de ataque sobre el tren superior | Timeline de Notifies conectado a `SignalBus` y `AudioEngine` + soporte de `BoneMask` superior |
| **Control Rig & IK** | `StrataRigGraph.hpp` + `ProceduralIKSolver.hpp` (`TwoBoneIK`, `FABRIK`, `LookAt`, `FootPlacement`, `SpringBone`) | Control Rig con gizmos manipulables en viewport + Full-Body IK + Retargeting IK | Dibujar esqueleto/controles en `ViewportPanel` manipulables con `ViewportGizmo`, + **IK Retargeter** entre rigs Mixamo/VRM/propios |
| **Animación 2D / HD-2D** | **Muy fuerte**: `2D Sprite Studio`, `Pixel Scale Lock`, `Pixel-Perfect`, sombras alfa, `2D Anim Studio (S2D)` | Paper2D + PaperZD | Agregar *Socket Points* por frame (para pegar armas/partículas a la mano del sprite) y *Hitbox/Hurtbox* por frame |

---

## 4. Comparativa de Otros Subsistemas Críticos de Producción

| Subsistema | Estado actual en StrataEngine | Brecha frente a UE5 | Prioridad |
| :--- | :--- | :--- | :--- |
| **Partículas / VFX GPU** | No existe sistema dedicado de partículas/VFX | UE5 Niagara (emisores GPU, ribbons, colisión con depth buffer, sub-UV) | **Alta** (integrar **Effekseer** o compute particles) |
| **Navegación & IA** | `NavMeshSystem.hpp` (rejilla 2D simple) + `EnemyAISystem.hpp` + `AIGraphPanel.hpp` | **Recast & Detour** (NavMesh 3D sobre terreno procedural, rampas, saltos, Crowd avoidance) + Behavior Trees / State Trees | **Alta** |
| **Asset Pipeline & Compresión** | Carga directa PNG/JPG/glTF/FBX (`ufbx`, `cgltf`, `stb_image`) sin compresión GPU ni LODs automáticos | Asset Cooking (BC7/ASTC/KTX2), generación automática de LODs y *Meshlets* | **Alta** (`meshoptimizer` + `Basis Universal/KTX2`) |
| **Cinemáticas / Sequencer** | `TimelinePanel.cpp` básico por entidad | Multipista (cámaras, cortes, animación, audio, eventos, curvas de post-FX) | **Media** |
| **UI / HUD In-Game** | `UIWidgetAsset.hpp` + `RuntimeHudOverlay.hpp` (ImGui) | Sistema de UI con anclajes, temas, botones con foco de Gamepad, animaciones UI y Data Binding | **Media-Alta** |
| **Audio 3D Espacial** | `AudioEngine.cpp` (XAudio2) + `DspFilters.cpp` | Atenuación 3D, oclusión acústica por geometría, reverb por zonas y bancos de sonido aleatorios (*Sound Cues*) | **Media** |
| **Profiling CPU / GPU** | `ProfilerPanel.cpp` (FPS, CPU/GPU %) | Timeline por frame de zonas CPU/GPU, memoria, draw calls y cuellos de botella (estilo Unreal Insights) | **Alta** (`Tracy Profiler`) |
| **Networking / Multiplayer** | No existe | Replicación de entidades EnTT, RPCs y predicción de cliente | **Baja-Media** (Fase tardía) |

---

## 5. Matriz de Priorización (Impacto vs. Esfuerzo)

| Iniciativa | Impacto en facilidad y calidad | Esfuerzo | Veredicto |
| :--- | :---: | :---: | :--- |
| **1. `StrataMCP` nativo (AI-First)** | Crítico (acelera 10× creación de escenas, pruebas y debug) | Medio | **Hacer primero** |
| **2. Unificar GPU Skinning (`AnimatorComponent` + `SkinnedMesh.hlsl`) + `ozz-animation`** | Muy alto (personajes 3D fluidos a 60+ FPS) | Medio | **Fase 1–2** |
| **3. Upgrade `Logic Graph`** (Pin-drag search, Funciones/Macros, Arrays, Timelines, Live Debug) | Muy alto (facilidad real estilo Blueprints) | Medio | **Fase 2** |
| **4. `meshoptimizer` + `KTX2` + `Tracy`** | Muy alto (rendimiento + carga rápida en PC/Web/Quest) | Bajo-Medio | **Quick Win** |
| **5. `Recast & Detour` + `Effekseer` VFX** | Muy alto (juegos 3D completos con IA real y efectos) | Medio | **Fase 2–3** |
| **6. `Luau` scripting híbrido + `Radiance Cascades` / `CWBVH` polish** | Alto (diferenciador frente a motores C++ indie) | Medio-Alto | **Fase 3–4** |
