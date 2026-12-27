# 04 — Master Execution Roadmap (StrataEngine: Calidad AAA + AI-First MCP + Multiplataforma)

> Este roadmap ordena todas las conclusiones de `01_UE5_Gap_Analysis.md`, `02_OpenSource_and_Papers_Research.md` y `03_StrataMCP_AI_First_Spec.md` en **4 Fases ejecutables**, maximizando el retorno de inversión desde la primera semana.

---

## Fase 1 — Cimientos AI-First (`StrataMCP`) + Quick Wins de Rendimiento (Semanas 1–2)

**Objetivo:** Darle a la IA control nativo, seguro y sin clics sobre `StrataEngine` (para acelerar exponencialmente las Fases 2, 3 y 4) y eliminar cuellos de botella de malla/profiling.

| Tarea | Archivos concretos en `E:\StrataEngine` | Resultado verificable |
| :--- | :--- | :--- |
| **1.1 Puente RPC embebido en el Editor** | Crear `Editor/include/Editor/StrataMcpBridge.hpp` y `Editor/src/StrataMcpBridge.cpp`; enganchar `PollAndExecuteOnMainThread()` en `Editor/src/AppBase.cpp` antes de `BeginFrame()`. | Servidor TCP local `127.0.0.1:47712` (JSON-RPC 2.0, cola thread-safe, 1 Undo por transacción). |
| **1.2 Ejecutable `StrataMCP.exe` (`stdio`)** | Crear target `Tools/StrataMCP/` en `CMakeLists.txt` (bridge ligero `stdio ↔ TCP 47712` con `nlohmann::json`). | Cualquier cliente MCP (Antigravity, Claude, Cursor) detecta las 18 herramientas de `StrataEngine`. |
| **1.3 Core 6 Tools MVP** | Implementar `engine_status_and_schema`, `scene_query`, `entity_batch_mutate`, `console_read_logs`, `viewport_capture` (readback PNG offscreen), `playtest_run_and_assert`. | La IA crea una arena completa, la captura en PNG y verifica colisiones + FPS sin un solo clic humano. |
| **1.4 `meshoptimizer` + `Tracy Profiler`** | Agregar `meshoptimizer` y `tracy` a `vcpkg.json`; optimizar vértices/índices y LODs en `Assets/src/GltfImporter.cpp`; agregar `ZoneScoped` en `SceneRenderer.hpp` y `JoltPhysicsBackend.cpp`. | Mallas importadas optimizadas para caché GPU + telemetría real de CPU/GPU en tiempo real. |

---

## Fase 2 — Unificación de Animación 3D en GPU + `Logic Graph` Nivel Blueprint (Semanas 3–5)

**Objetivo:** Igualar la comodidad y fluidez de programación visual y animación 3D de Unreal Engine 5.

| Tarea | Archivos concretos en `E:\StrataEngine` | Resultado verificable |
| :--- | :--- | :--- |
| **2.1 Unificar GPU Skinning 3D** | Conectar `Core/include/Core/Anim/AnimatorComponent.hpp` → `Renderer/include/Renderer/GlobalSkinningBuffer.hpp` → `Shaders/SkinnedMesh.hlsl` dentro de `Renderer/include/Renderer/SceneRenderer.hpp`; retirar el re-upload CPU por frame de `SkeletalAnimPlayer.hpp`. | 50+ personajes FBX/glTF animados simultáneamente a 60+ FPS en GPU (con sombras animadas en `Shadow.hlsl`). |
| **2.2 Integrar `ozz-animation` + `Inertialization`** | Agregar `ozz-animation` a `vcpkg.json`; añadir decaimiento quíntico de *Inertialization* (GDC 2018) en `AnimatorComponent.hpp`. | Transiciones instantáneas sin *pop* y ~50% menos costo de CPU. |
| **2.3 Editor Visual de 3D Anim State Machine & Blend Spaces** | Crear `Editor/src/EditorUI/panels/Anim3DGraphPanel.hpp` (`.sanim3d.json`, State Machine + BlendSpace 1D/2D + Anim Notifies conectados a `SignalBus` y `AudioEngine`). | Configurar transiciones `Idle ↔ Walk ↔ Run ↔ Attack` visualmente sin escribir C++. |
| **2.4 Upgrade `Logic Graph` (Ergonomía Blueprint)** | Extender `Core/include/StrataGraph/StrataGameplayVM.hpp` (`CALL_FUNC`, `RET`, `Array`, `Quat`), `Gameplay/src/NodeCodeCompiler.cpp` y `Editor/src/EditorUI/panels/NodeCodeGraphPanel.hpp`. | **Pin-drag contextual search**, **Funciones/Macros reutilizables**, nodo **Timeline (curvas)**, **Reroute/Comments**, y **Live Wire Highlighting + Breakpoints**. |
| **2.5 Herramientas MCP de Grafos** | Agregar `shader_graph_build`, `logic_graph_build`, `geo_graph_build`, `rig_graph_build` y `sprite2d_and_anim_build` a `StrataMcpBridge.cpp`. | La IA puede crear shaders PBR, lógica de combate y rigs IK declarativamente vía JSON. |

---

## Fase 3 — Producción Comercial: NavMesh 3D, VFX, Scripting Híbrido y GI de Siguiente Generación (Semanas 6–9)

**Objetivo:** Cubrir los subsistemas que faltan para lanzar juegos comerciales 3D y HD-2D con acabado profesional.

| Tarea | Archivos concretos en `E:\StrataEngine` | Resultado verificable |
| :--- | :--- | :--- |
| **3.1 `Recast & Detour` NavMesh 3D** | Agregar `recastnavigation` a `vcpkg.json`; reemplazar la rejilla 2D de `Gameplay/include/Gameplay/NavMeshSystem.hpp` por generación NavMesh 3D sobre terreno procedural + obstáculos + `dtCrowd`. | Enemigos navegan colinas, puentes, rampas y rodean obstáculos sin atascarse. |
| **3.2 `Effekseer` VFX Runtime** | Integrar runtime MIT de `Effekseer` en `Renderer/` (`EffekseerRendererDX12`) y componente `VfxEmitterComponent` en `Core/include/Core/ECS.hpp`. | Explosiones, chispas, magias, estelas de espada y partículas 3D/HD-2D listas para usar. |
| **3.3 Scripting Híbrido con `Luau`** | Integrar `luau-lang/luau` en `Gameplay/`; reflejar funciones Luau automáticamente como nodos invocables en `Logic Graph` con **Hot-Reload** en caliente. | Lo mejor de dos mundos: lógica rápida en texto tipado + orquestación visual en `Logic Graph`. |
| **3.4 Evolución de GI sin RT Hardware (`CWBVH` + `Radiance Cascades`)** | Mejorar `Renderer/src/CWBVHBuilder.cpp` (SAH binning + refit usando `tinybvh` como referencia) y `Shaders/CWBVHTrace.hlsl` / `Shaders/StrataGiCascade.hlsl` para 3D Split Radiance Cascades / DDGI híbrido. | Iluminación global suave, sin ruido ni *ghosting*, corriendo en GPUs de 4–6 GB sin núcleos RT. |

---

## Fase 4 — Pipeline Multiplataforma: KTX2, Slang, WebGPU Avanzado, Meta Quest y Android/iOS (Semanas 10–14)

**Objetivo:** Cumplir la visión multiplataforma del roadmap público de `StrataEngine`.

| Tarea | Archivos concretos en `E:\StrataEngine` | Resultado verificable |
| :--- | :--- | :--- |
| **4.1 Texturas `KTX2` (`Basis Universal`)** | Integrar transcoder de `basis_universal` en `RHI/include/RHI/TextureLoader.hpp` y `Assets/include/Assets/StrataPackager.hpp`. | Compresión automática a BC7 (Windows), ASTC (Quest/Android/iOS) y WebGPU con 6–10× menos VRAM y descargas diminutas. |
| **4.2 Shaders Unificados con `Slang`** | Compilar shaders en `Shaders/` con `Slang` hacia DXIL, SPIR-V (Vulkan), WGSL (WebGPU) y MSL (Metal). | Una sola fuente de shaders PBR/GI para todas las plataformas. |
| **4.3 Backend Vulkan 1.3 + OpenXR (Meta Quest & Android)** | Completar paridad en `RHI/src/VulkanBackend.cpp` + capa OpenXR sobre `StrataBake` GI (90/120 Hz estables en standalone VR) + `miniaudio` multiplataforma. | Exportación real a **Android** y **Meta Quest**. |
| **4.4 Exportador WebGPU / WASM v2** | Evolucionar `Assets/include/Assets/StrataWebExporter.hpp` con soporte de texturas KTX2, modelos `.glb` animados en GPU, audio web y compilación opcional del runtime C++ a **WebAssembly + WebGPU**. | Juegos completos de StrataEngine corriendo a 60 FPS en el navegador. |

---

## Recomendación Inmediata de Arranque

El punto de mayor apalancamiento es **Fase 1.1–1.3 (`StrataMcpBridge` + `StrataMCP.exe` + las primeras 6 herramientas AI-First)**: una vez que el propio motor sea controlable y verificable visualmente vía MCP, cada fase posterior (`Animación 3D`, `Logic Graph`, `Recast`, `Effekseer`, `WebGPU`) podrá probarse y depurarse automáticamente en segundos.
