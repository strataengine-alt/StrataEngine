# 05 — Plan de Ejecución: Arquitectura de Plugins, Integración Open-Source (Nativos + Opcionales) y `StrataMCP` Completo (23 Herramientas)

> **Propósito:** Plan técnico paso a paso para integrar en `E:\StrataEngine` los módulos open-source clasificados en **Nativos (Core)** y **Plugins Opcionales (activables/desactivables por proyecto)**, adoptar los patrones **Asset Meta (`.smeta.json`)** y **World Partition** de Piccolo/GAMES104, y completar el 100% del catálogo AI-First de **`StrataMCP`**.

---

## 1. Mapa Oficial de Módulos (Core Nativo vs. Plugins Opcionales)

```mermaid
flowchart TB
    CORE["StrataEngine Core (Siempre Activo)"]
    PM["PluginManager (.sproject.json + CMake STRATA_PLUGIN_*)"]

    subgraph NATIVOS["Módulos Nativos (Integrados en Core / Assets / Renderer / Audio)"]
        N1["ozz-animation (Animación SIMD)"]
        N2["VRM 1.0 (Humanoid + SpringBone)"]
        N3["meshoptimizer (Cache + Overdraw + LODs)"]
        N4["Basis Universal / KTX2 (BC7 / ASTC / ETC2)"]
        N5["Slang (DXIL / SPIR-V / WGSL / MSL)"]
        N6["Effekseer (VFX 3D/2D)"]
        N7["miniaudio (Audio 3D Multiplataforma)"]
        N8["Piccolo Patterns: Asset Meta (.smeta.json) + World Partition"]
    end

    subgraph PLUGINS["Plugins Opcionales (Activables / Desactivables en Plugins Manager)"]
        P1["Motion Matching"]
        P2["tinybvh (Acelerador CWBVH)"]
        P3["OpenXR SDK (Meta Quest / VR)"]
        P4["Recast & Detour (NavMesh 3D + Crowd)"]
        P5["Steam Audio (Oclusión Acústica + Reverb)"]
    end

    CORE --> NATIVOS
    CORE --> PM
    PM --> PLUGINS
```

### Reglas de Diseño del Sistema de Plugins (`Core/include/Core/PluginSystem.hpp`)
1. **Aislamiento seguro (Zero Crash al desactivar)**: Si un proyecto desactiva un plugin (ej. `Steam Audio` o `OpenXR`), el motor usa automáticamente el fallback nativo (`miniaudio` estándar, render plano DX12, NavMesh heightfield nativo) sin corromper escenas ni romper el enlace.
2. **Doble nivel de control**:
   - **Tiempo de compilación (CMake)**: flags `STRATA_PLUGIN_MOTION_MATCHING`, `STRATA_PLUGIN_TINYBVH`, `STRATA_PLUGIN_OPENXR`, `STRATA_PLUGIN_RECAST`, `STRATA_PLUGIN_STEAM_AUDIO` (detectan librerías en `vcpkg`/`External/` automáticamente).
   - **Tiempo de ejecución / por proyecto (`.sproject.json`)**: el panel **`Plugins Manager`** del Editor guarda `"enabledPlugins": [...]` por proyecto, activando/desactivando cada plugin en el arranque o en caliente.
3. **Interfaz uniforme `IStrataPlugin`**:
   - `GetInfo()` (`id`, `displayName`, `category`, `version`, `isNative`, `isCompiledIn`)
   - `OnEnable(entt::registry*)` / `OnDisable()` / `OnTick(entt::registry*, f32 dt)`

---

## 2. Auditoría de `StrataMCP`: De 17 a 23 Herramientas AI-First (100% Cobertura)

### Estado actual (17 herramientas implementadas y verificadas)
`engine_status_and_schema` · `scene_query` · `entity_batch_mutate` · `console_read_logs` · `terrain_and_scatter` · `playtest_run_and_assert` · `viewport_capture` · `project_and_scene_io` · `package_export` *(solo webgpu)* · `shader_graph_build` · `geo_graph_build` · `anim3d_graph_build` · `rig_graph_build` · `logic_graph_build` · `vfx_spawn_preset` · `navmesh_bake` · `platform_audit_export`.

### Brechas detectadas en la auditoría (6 herramientas faltantes + 2 mejoras críticas)
| # | Herramienta / Mejora faltante | Qué trabajo redundante elimina a la IA |
| :-: | :--- | :--- |
| **18** | **`asset_catalog`** | Permite descubrir todos los assets del proyecto (`.glb`, `.fbx`, `.vrm`, `.smat.json`, `.sflip.json`, `.smeta.json`) con GUID, tipo y tamaño en 1 sola llamada sin recorrer carpetas manualmente. |
| **19** | **`asset_import_pipeline`** | Importa `.fbx`/`.glb`/`.vrm`/`.png` sin abrir diálogos Win32 (`OPENFILENAMEA`), crea su `.smeta.json` con GUID estable, extrae materiales `.smat.json` y opcionalmente spawnea el modelo. |
| **20** | **`lighting_and_sky_configure`** | Configura hora del día, cielo físico, niebla atmosférica, HDRI, Exposure, Tone Mapping (ACES/AgX) y sync con `DirectionalLight` en un único JSON. |
| **21** | **`sprite2d_and_anim_build`** | Crea/actualiza `.sflip.json` (clips multi-hoja, `autoPixelScale`, `pixelPerfect`) y presets `.schar2d.json` para personajes HD-2D sin abrir `2D Sprite Studio`. |
| **22** | **`gi_bake_control`** | Cambia `strataGiMode` (`Legacy Cascades` vs `CWBVH`), ajusta intensidad/radio y dispara o consulta el estado de **StrataBake**. |
| **23** | **`plugins_manage`** | Lista todos los módulos nativos y plugins opcionales (estado compilado/activo) y permite activar/desactivar plugins del proyecto desde la IA. |
| **+** | **`package_export` (`windows_exe`)** | Completar `target: "windows_exe"` conectado a `StrataPackager` además de `target: "webgpu"`. |
| **+** | **`viewport_capture` (formato PNG real)** | Guardar PNG real (más liviano y estándar para visión de agentes) en lugar de BMP sin comprimir. |

---

## 3. Plan de Ejecución en 4 Sprints Ordenados

### Sprint 1 — Cimientos: `PluginManager` + `Asset Meta (.smeta.json)` + `StrataMCP` Completo (23 Herramientas)
*Objetivo: Dejar el sistema de plugins, el meta-asset de Piccolo y el 100% del servidor MCP compilando y verificados en 1 sesión (cero riesgo de romper vcpkg).*

| Paso | Archivos a crear / modificar | Entregable verificable |
| :--- | :--- | :--- |
| **1.1** | `Core/include/Core/PluginSystem.hpp` | Registro central `PluginManager` con los 7 módulos nativos + 5 plugins opcionales, serialización en `.sproject.json` y flags `STRATA_HAS_*`. |
| **1.2** | `Editor/src/EditorUI/panels/PluginsManagerPanel.hpp` + `Editor/src/EditorContext.cpp` | Panel **`Plugins Manager`** en el Editor (filtros Core / Opcional, checkboxes activar/desactivar, estado de compilación y botón *Save to Project*). |
| **1.3** | `Assets/include/Assets/AssetMeta.hpp` | Patrón **Piccolo/GAMES104**: generación/lectura automática de `.smeta.json` (GUID 64-bit estable, tipo de asset, flags de compresión KTX2, LODs y `meshoptimizer`). |
| **1.4** | `Editor/src/StrataMcpBridge.cpp` + `Tools/StrataMCP/main.cpp` | Implementar las 6 herramientas faltantes (`asset_catalog`, `asset_import_pipeline`, `lighting_and_sky_configure`, `sprite2d_and_anim_build`, `gi_bake_control`, `plugins_manage`) + `windows_exe` en `package_export`. |
| **1.5** | Verificación | Compilar `StrataEditor.exe`, `StrataRuntime.exe`, `StrataMCP.exe` (0 errores) y validar `tools/list` = **23 herramientas**. |

---

### Sprint 2 — Nativos Rápidos de Alto Impacto: `meshoptimizer`, `miniaudio`, `VRM 1.0` y `World Partition`
*Objetivo: Ganancia inmediata en rendimiento de geometría, audio multiplataforma, avatares `.vrm` y streaming de mundo abierto.*

| Paso | Integración | Archivos en `E:\StrataEngine` |
| :--- | :--- | :--- |
| **2.1** | **`meshoptimizer`** (vía `vcpkg.json` — MIT, ligero) | `vcpkg.json`, `Assets/CMakeLists.txt`, `Assets/src/GltfImporter.cpp` (`meshopt_optimizeVertexCache`, `meshopt_optimizeOverdraw`, generación automática de LOD0/LOD1/LOD2 en caché). |
| **2.2** | **`miniaudio`** (single-header `External/miniaudio/miniaudio.h` — MIT-0) | `Audio/src/AudioEngine.cpp` (backend multiplataforma Windows/Android/iOS/Quest/Web con atenuación 3D espacial). |
| **2.3** | **`VRM 1.0` Nativo** (sobre `cgltf` ya instalado) | `Assets/src/GltfImporter.cpp` + `Core/include/Animation/StrataSkeleton.hpp`: leer extensión `VRMC_vrm` y `VRMC_springBone` de archivos `.vrm` y poblar automáticamente `HumanoidRole` y nodos `SpringBone` en `StrataRigGraph`. |
| **2.4** | **World Partition (Piccolo Pattern)** | `Renderer/include/Renderer/OpenWorld/WorldPartition.hpp` + `WorldPartition.cpp`: asignar celdas 2D por entidad, carga/descarga diferida por radio de cámara y streaming asíncrono de `.sbake` + prefabs por celda. |

---

### Sprint 3 — Nativos de Producción Pesada: `ozz-animation`, `Basis Universal (KTX2)`, `Slang` y `Effekseer`
*Objetivo: Elevar el motor a estándar comercial AAA en animación GPU, texturas comprimidas, shaders cross-API y VFX.*

| Paso | Integración | Archivos en `E:\StrataEngine` |
| :--- | :--- | :--- |
| **3.1** | **`ozz-animation`** (`vcpkg.json` — MIT) | Reemplazar el skinning CPU por frame de `SkeletalAnimPlayer.hpp` por evaluación SIMD `ozz::animation::SamplingJob` + `LocalToModelJob` escribiendo directamente a `GlobalSkinningBuffer` → `Shaders/SkinnedMesh.hlsl`. |
| **3.2** | **`Basis Universal / KTX2`** (`vcpkg.json` / `External/basisu` — Apache-2.0) | `RHI/include/RHI/TextureLoader.hpp` + `Assets/include/Assets/StrataPackager.hpp`: transcodificación en carga a **BC7** (DX12) y **ASTC/ETC2** (Quest/Mobile/WebGPU). |
| **3.3** | **`Slang Shader Compiler`** (SDK/binario o librería — Apache-2.0) | `RHI/include/RHI/ShaderCompiler.hpp`: compilar shaders fuente `.slang` a **DXIL**, **SPIR-V**, **WGSL** y **MSL** desde un único código fuente. |
| **3.4** | **`Effekseer` Nativo** (`External/Effekseer` — MIT) | Nuevo `Renderer/include/Renderer/Vfx/EffekseerBackendDX12.hpp` integrado en `SceneRenderer.hpp` y controlado desde `VfxStudioPanel.hpp` para cargar `.efkefc` reales. |

---

### Sprint 4 — Plugins Opcionales Activables (`tinybvh`, `Recast & Detour`, `Motion Matching`, `OpenXR`, `Steam Audio`)
*Objetivo: Implementar el backend real detrás de cada plugin opcional del `Plugins Manager`.*

| Plugin Opcional | Flag CMake | Integración concreta |
| :--- | :--- | :--- |
| **`tinybvh`** (header-only MIT) | `STRATA_PLUGIN_TINYBVH` | `Renderer/src/CWBVHBuilder.cpp`: usar `tinybvh::BVH8_CWBVH` con SAH binning + refit dinámico para acelerar `CWBVHTrace.hlsl` y `StrataBake`. |
| **`Recast & Detour`** (`vcpkg` Zlib) | `STRATA_PLUGIN_RECAST` | `Gameplay/include/Gameplay/NavMeshSystem.hpp`: backend `dtNavMesh` + `dtCrowd` opcional sobre mallas 3D complejas y puentes multinivel. |
| **`Motion Matching`** (MIT) | `STRATA_PLUGIN_MOTION_MATCHING` | `Core/include/Core/Anim/MotionMatchingPlugin.hpp`: búsqueda por trayectoria futura + pose features conectada a `AnimatorComponent::InertializeTo(...)`. |
| **`OpenXR SDK`** (`vcpkg` Apache-2.0) | `STRATA_PLUGIN_OPENXR` | `RHI/include/RHI/OpenXRSession.hpp`: render estéreo multiview + tracking 6DoF de visores y controles para **Meta Quest** sobre Vulkan/DX12. |
| **`Steam Audio`** (Apache-2.0) | `STRATA_PLUGIN_STEAM_AUDIO` | `Audio/include/Audio/SteamAudioPlugin.hpp`: trazado acústico de oclusión y reverb geométrica sobre los colliders/mallas de la escena. |

---

## 4. Criterios de Calidad y Riesgos Controlados
- **Regla de Oro de Compilación**: Ningún sprint rompe el build de `StrataEditor.exe`, `StrataRuntime.exe` ni `StrataMCP.exe`. Cada librería externa se agrega con verificación incremental de `cmake --build` en Debug.
- **Compatibilidad hacia atrás**: Todas las escenas `.strata.json` y proyectos `.sproject.json` existentes siguen abriendo sin migraciones destructivas; los plugins desactivados degradan suavemente a las implementaciones nativas ya probadas.
- **Orden óptimo de inicio**: Arrancar por **Sprint 1** (`PluginSystem` + `Plugins Manager` + `Asset Meta .smeta.json` + **23 herramientas `StrataMCP`**) porque no agrega dependencias pesadas y deja lista la infraestructura de plugins y el control total de la IA antes de añadir librerías externas en los Sprints 2–4.
