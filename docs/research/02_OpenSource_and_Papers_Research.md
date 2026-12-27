# 02 — Investigación Multilingüe: Repositorios Open-Source y Papers Científicos para StrataEngine

> **Criterio de selección estricto:** Solo librerías C/C++ con **licencia comercial permisiva** (`MIT`, `BSD`, `Apache-2.0`, `Zlib`, `Public Domain`), integración limpia vía `CMake`/`vcpkg` o header-only, y papers orientados a **alto rendimiento sin ray tracing hardware obligatorio** (alineado con Windows DX12, WebGPU, Meta Quest y móvil).

---

## Parte 1: Repositorios Open-Source de Producción (C++20)

### 1. Animación y Personajes
| Repositorio | Origen / Idioma | Licencia | Qué aporta a StrataEngine | Integración concreta |
| :--- | :--- | :--- | :--- | :--- |
| **[guillaumeblanc/ozz-animation](https://github.com/guillaumeblanc/ozz-animation)** | Francia / EN | **MIT** | El estándar open-source más rápido de animación esquelética 3D orientando datos (SIMD SoA, compresión de keyframes, blending por capas, Two-Bone IK, Aim IK, `fbx2ozz`/`gltf2ozz`). | Reemplaza el skinning CPU por frame de `SkeletalAnimPlayer.hpp` y alimenta directamente `GlobalSkinningBuffer.hpp` + `SkinnedMesh.hlsl`. Disponible en `vcpkg`. |
| **[orangeduck/Motion-Matching](https://github.com/orangeduck/Motion-Matching)** | Daniel Holden (Ubisoft La Forge) / EN | **MIT** | Implementación completa y limpia de **Motion Matching** + **Inertialization** + *Learned Motion Matching* en C++. | Fuente de referencia directa para añadir `Inertialization` (~120 líneas) a `AnimatorComponent.hpp` y un nodo `MotionMatch` futuro. |

### 2. Geometría, Texturas y Asset Pipeline
| Repositorio | Origen / Idioma | Licencia | Qué aporta a StrataEngine | Integración concreta |
| :--- | :--- | :--- | :--- | :--- |
| **[zeux/meshoptimizer](https://github.com/zeux/meshoptimizer)** | Arseny Kapoulkine / EN | **MIT** | Optimización de caché de vértices, reducción de *overdraw*, **generación automática de LODs**, construcción de **Meshlets** y compresión de buffers. | Se engancha en `Assets/src/GltfImporter.cpp` y `StaticMeshCache.hpp` al importar `.glb`/`.fbx`. Disponible en `vcpkg`. |
| **[BinomialLLC/basis_universal](https://github.com/BinomialLLC/basis_universal)** (`KTX2`) | EE. UU. (Google-backed) / EN | **Apache-2.0** | Un solo archivo `.ktx2` supercomprimido que se transcodifica en milisegundos al formato nativo de cada GPU (**BC7** en DX12, **ASTC** en Meta Quest/Android/iOS, **ETC2/BC7** en WebGPU). | Clave para que `StrataPackager` y `StrataWebExporter` reduzcan 6–10× el peso de texturas y VRAM. |
| **[bkaradzic/bgfx](https://github.com/bkaradzic/bgfx)** / **[shader-slang/slang](https://github.com/shader-slang/slang)** | EE. UU. / EN | **Apache-2.0 (Slang)** | **Slang** compila un único shader moderno a **DXIL (DX12)**, **SPIR-V (Vulkan)**, **MSL (Metal/iOS)** y **WGSL (WebGPU)** con reflexión automática de recursos. | Soluciona el mantenimiento duplicado entre `Shaders/*.hlsl` y `StrataWebExporter` (WGSL) y habilita Quest/Android/iOS. |

### 3. VFX / Partículas, Navegación IA y Audio
| Repositorio | Origen / Idioma | Licencia | Qué aporta a StrataEngine | Integración concreta |
| :--- | :--- | :--- | :--- | :--- |
| **[effekseer/Effekseer](https://github.com/effekseer/Effekseer)** | **Japón (JP/EN — CEDEC Award)** | **MIT** | Editor visual completo + runtime C++ ultrarrápido de efectos VFX 3D/2D (magias, explosiones, ribbons, distorsión, iluminación), usado en decenas de juegos japoneses AAA/indie. | Agrega VFX de nivel producción en días (con soporte DX12, Vulkan, Metal y WebGL/WebGPU) sin construir un editor de partículas desde cero. |
| **[recastnavigation/recastnavigation](https://github.com/recastnavigation/recastnavigation)** | Mikko Mononen / EN | **Zlib** | El estándar absoluto de la industria (usado incluso dentro de Unreal y Unity) para generar **NavMesh 3D** real sobre terrenos procedurales/niveles complejos + *Detour Crowd* (evitación de multitudes). | Sustituye la rejilla 2D de `NavMeshSystem.hpp` para que la IA navegue colinas, puentes y obstáculos 3D. Disponible en `vcpkg`. |
| **[mackron/miniaudio](https://github.com/mackron/miniaudio)** + **[ValveSoftware/steam-audio](https://github.com/ValveSoftware/steam-audio)** | EN | **MIT-0 / Apache-2.0** | `miniaudio` es header-only multiplataforma (Windows/Android/iOS/Web/Quest) con audio espacial 3D; `Steam Audio` añade oclusión/reverb geométrica por raycast sobre mallas. | Reemplaza o complementa `AudioEngine.cpp` (actualmente atado a XAudio2 Windows-only) para portabilidad multiplataforma. |

### 4. Visual Scripting, Scripting Híbrido y Profiling
| Repositorio | Origen / Idioma | Licencia | Qué aporta a StrataEngine | Integración concreta |
| :--- | :--- | :--- | :--- | :--- |
| **[luau-lang/luau](https://github.com/luau-lang/luau)** | Roblox / EN | **MIT** | Lenguaje de scripting embebible en C++ con tipado gradual, sandbox seguro, compilador veloz y latencia mínima. | Permite escribir scripts de gameplay en texto con **hot-reload instantáneo** y exponer sus funciones como nodos dentro de `Logic Graph` (igual que C++ ↔ Blueprints). |
| **[wolfpld/tracy](https://github.com/wolfpld/tracy)** | Polonia / EN | **BSD-3** | Profiler en tiempo real con resolución de nanosegundos para zonas **CPU**, **DirectX 12 GPU**, locks, asignaciones de memoria y capturas por frame. | Se integra con macros `ZoneScoped` en `AppBase.cpp`, `SceneRenderer.hpp`, `JoltPhysicsBackend.cpp` y `StrataGameplayVM.hpp`. |
| **[BoomingTech/Piccolo](https://github.com/BoomingTech/Piccolo)** (`GAMES104`) | **China (ZH/EN)** | **MIT** | Motor educativo-arquitectónico de Booming Tech (creadores de *Conqueror's Blade*) que acompaña al curso **GAMES104**: referencia excelente en chino/inglés sobre reflexión C++, Render Pipeline modular, Asset Meta y Editor-Runtime decoupling. | Referencia directa de arquitectura para mejorar el sistema de reflexión de componentes (`ECS.hpp`) y desacoplamiento Editor/Runtime. |
| **[jbikker/tinybvh](https://github.com/jbikker/tinybvh)** | Jacco Bikker (NL/EN) | **MIT** | Librería header-only sin dependencias que construye y optimiza **CWBVH (8-wide)** en CPU a velocidades récord con port a HLSL/Slang. | Acelera y estabiliza el recién integrado `Renderer/src/CWBVHBuilder.cpp` y `Shaders/CWBVHTrace.hlsl` para escenas grandes. |

---

## Parte 2: Papers Científicos Clave Aplicables a StrataEngine (Sin RT Hardware Obligatorio)

### 1. Iluminación Global (GI) y Sombras de Alto Rendimiento
1. **CWBVH — *Efficient Incoherent Ray Traversal on GPUs Through Compressed Wide BVHs*** (Henri Ylitie, Tero Karras, Samuli Laine — *HPG 2017*, NVIDIA).
   - **Por qué encaja en StrataEngine**: El commit `7d13e86` ya introdujo `CWBVHBuilder.cpp` y `CWBVHTrace.hlsl`. El siguiente paso directo del paper es añadir **Surface-Area Heuristic (SAH) binning** + **refit dinámico** para objetos móviles y usar el CWBVH tanto para **StrataBake offline ultrarrápido** como para rebotes difusos a 1/4 de resolución en GPUs de 4–6 GB sin núcleos RT.
2. **Radiance Cascades — *Radiance Cascades: A Novel Approach to Calculating Global Illumination*** (Alexander Sannikov — 2023/2024; `Raikiri/RadianceCascadesPaper`, `entropylost/chandra` Split Radiance Cascades).
   - **Por qué encaja en StrataEngine**: StrataEngine ya tiene `Shaders/StrataGiCascade.hlsl`. Migrarlo a **3D Split Radiance Cascades** (hash espacial disperso) proporciona GI libre de ruido y sin *ghosting* temporal, ideal para escenas HD-2D y exteriores estilizados/realistas sin hardware RT.
3. **DDGI — *Dynamic Diffuse Global Illumination with Ray-Traced Irradiance Fields*** (Majercik et al. — *JCGT 2019*).
   - **Por qué encaja en StrataEngine**: Combinando sondas DDGI con el **CWBVH en Compute Shader** (en lugar de DXR) o con **StrataBake**, se obtiene iluminación indirecta multi-rebote que corre a 90–120 FPS en **Meta Quest** y tarjetas integradas.
4. **Visibility Buffer + Meshlets — *The Visibility Buffer: A Cache-Friendly Approach to Deferred Shading*** (Burns & Hunt — *JCGT 2013*) + **GPU-Driven Rendering Pipelines** (Ubisoft / SIGGRAPH 2015, Aaltonen).
   - **Por qué encaja en StrataEngine**: Junto con `meshoptimizer` y el pipeline de oclusión ya existente (`DecimaOcclusionPipeline.hpp`), permite dibujar millones de triángulos en un solo `ExecuteIndirect` sin *overdraw* de materiales pesados.

### 2. Animación Fluida y Económica en CPU
5. **Inertialization — *Inertialization: High-Performance Animation Transitions in Gears of War*** (David Bollo — *GDC 2018*).
   - **Aplicación directa**: En lugar de evaluar 2 grafos de animación completos durante un cross-fade, aplica un polinomio de decaimiento quíntico sobre el delta de posición/velocidad en `AnimatorComponent.hpp`. Cero pops visuales y 50% menos costo de CPU en transiciones rápidas de combate.
6. **Learned Motion Matching** (Daniel Holden et al. — *SIGGRAPH 2020*, Ubisoft La Forge) y papers de animación procedural en conferencias japonesas (**CEDEC** — Capcom *RE Engine* / Square Enix *Luminous* sobre *Foot Locking* y *Procedural Lean/Turn-in-Place*).
   - **Aplicación directa**: Complementa `StrataRigGraph.hpp` añadiendo inclinación procedural por aceleración (*Bank/Lean*) y bloqueo de pies (*Foot Lock*) durante giros para que cualquier personaje Mixamo/VRM se sienta AAA.

### 3. Documentación y Referencias en Español / Japonés / Chino
- **Japonés (CEDEC / Effekseer / VRM Consortium)**: Especificación abierta **VRM 1.0** (`vrm-c/vrm-specification`) para roles humanoides + *SpringBone* estandarizado (100% compatible con `StrataSkeleton.hpp` y `StrataRigGraph.hpp`), y documentación de **Effekseer** para efectos estilizados y HD-2D.
- **Chino (GAMES104 / Piccolo / Tencent & NetEase GDC-CN)**: Guías abiertas de arquitectura de motores modernos (reflexión en C++, *World Partition* basado en celdas y optimización móvil Vulkan/Metal para Android/iOS).
- **Español (Comunidad Open-Source / Universidades ES-LATAM)**: Estándares de documentación bilingüe y tutoriales de shaders WGSL/HLSL y física Jolt/EnTT para facilitar contribuciones de la comunidad hispanohablante al repositorio.
