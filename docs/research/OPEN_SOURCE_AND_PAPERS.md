# StrataEngine — Catálogo Completo de Repositorios Open-Source y Papers Científicos

> Compendio curado de **repositorios open-source (licencia comercial permisiva)** y **papers científicos clave** (en inglés, japonés, chino y español) seleccionados específicamente para potenciar la arquitectura C++20 / DX12 / Vulkan / WebGPU / EnTT / Jolt de **StrataEngine** sin depender de ray tracing hardware obligatorio.

---

## 1. Repositorios Open-Source (C++20 / Multiplataforma)

### A. Animación 3D, Rigging y Personajes
| Proyecto | Enlace GitHub | Licencia | Origen | Qué resuelve y dónde encaja en StrataEngine |
| :--- | :--- | :--- | :--- | :--- |
| **ozz-animation** | https://github.com/guillaumeblanc/ozz-animation | MIT | FR / EN | Animación esquelética SIMD SoA ultrarrápida, compresión de keyframes, blending por capas, Two-Bone IK, Aim IK y herramientas `gltf2ozz`/`fbx2ozz`. Encaja con `Core/include/Core/Anim/AnimatorComponent.hpp` y `Renderer/include/Renderer/GlobalSkinningBuffer.hpp`. |
| **ufbx** *(ya integrado)* | https://github.com/ufbx/ufbx | MIT / Public Domain | FI / EN | Cargador nativo FBX en C puro sin dependencias ni SDK propietario. Ya integrado en `External/ufbx/` y `Assets/include/Assets/SkeletalAnimPlayer.hpp`. |
| **Motion-Matching** | https://github.com/orangeduck/Motion-Matching | MIT | CA / EN (Daniel Holden) | Referencia limpia de **Motion Matching**, **Inertialization** y *Learned Motion Matching* en C++. Base del `InertializeTo(...)` ya integrado en `AnimatorComponent.hpp`. |
| **VRM 1.0 Specification** | https://github.com/vrm-c/vrm-specification | MIT | **JP / EN** | Estándar abierto de avatares humanoides glTF 2.0 + *SpringBone* estandarizado. Compatible con `Core/include/Animation/StrataSkeleton.hpp` y `StrataRigGraph.hpp`. |

### B. Geometría, Compresión GPU, Shaders y Multiplataforma
| Proyecto | Enlace GitHub | Licencia | Origen | Qué resuelve y dónde encaja en StrataEngine |
| :--- | :--- | :--- | :--- | :--- |
| **meshoptimizer** | https://github.com/zeux/meshoptimizer | MIT | EN | Optimización de caché de vértices, reducción de *overdraw*, **generación automática de LODs**, **Meshlets** y compresión de buffers. Integración directa en `Assets/src/GltfImporter.cpp` y `StaticMeshCache.hpp`. |
| **Basis Universal (`KTX2`)** | https://github.com/BinomialLLC/basis_universal | Apache-2.0 | US / EN | Supercompresión GPU `.ktx2` que transcodifica en tiempo real a **BC7** (DX12), **ASTC** (Meta Quest / Android / iOS) y **ETC2/BC7** (WebGPU), reduciendo 6–10× VRAM y tamaño de descarga. Integración en `RHI/include/RHI/TextureLoader.hpp` y `StrataPackager.hpp`. |
| **Slang Shader Compiler** | https://github.com/shader-slang/slang | Apache-2.0 | US / EN | Compila un solo shader moderno hacia **DXIL (DX12)**, **SPIR-V (Vulkan)**, **MSL (Metal/iOS)** y **WGSL (WebGPU)** con reflexión automática. Unifica `Shaders/*.hlsl` y `StrataWebExporter.hpp`. |
| **tinybvh** | https://github.com/jbikker/tinybvh | MIT | NL / EN | Constructor/optimizador header-only de **CWBVH (8-wide)** con SAH binning y refit dinámico en CPU + ports HLSL/Slang. Acelera `Renderer/src/CWBVHBuilder.cpp` y `Shaders/CWBVHTrace.hlsl`. |
| **OpenXR SDK** | https://github.com/KhronosGroup/OpenXR-SDK | Apache-2.0 | Khronos / EN | Estándar abierto de VR/AR para **Meta Quest** y visores PCVR sobre Vulkan/DX12. Base del perfil `MetaQuest_OpenXR_Vulkan` en `PlatformTargets.hpp`. |

### C. VFX, Navegación IA, Física y Audio Multiplataforma
| Proyecto | Enlace GitHub | Licencia | Origen | Qué resuelve y dónde encaja en StrataEngine |
| :--- | :--- | :--- | :--- | :--- |
| **Effekseer** | https://github.com/effekseer/Effekseer | MIT | **JP / EN (CEDEC)** | Editor + runtime C++ de efectos VFX 3D/2D (magias, explosiones, ribbons, distorsión) con backends DX12, Vulkan, Metal y Web. Complementa `VfxStudioPanel.hpp`. |
| **Recast & Detour** | https://github.com/recastnavigation/recastnavigation | Zlib | FI / EN | Generación de **NavMesh 3D** real sobre terrenos/niveles complejos + *Detour Crowd*. Evolución natural de `Gameplay/include/Gameplay/NavMeshSystem.hpp`. |
| **Jolt Physics** *(ya integrado)* | https://github.com/jrouwe/JoltPhysics | MIT | NL / EN | Motor de física rígida multihilo determinista. Ya integrado en `Physics/src/JoltPhysicsBackend.cpp`. |
| **miniaudio** | https://github.com/mackron/miniaudio | MIT-0 / Public Domain | AU / EN | Audio 3D espacial header-only para Windows, Android, iOS, Meta Quest y WebAssembly (reemplaza dependencia exclusiva de XAudio2 en `Audio/src/AudioEngine.cpp`). |
| **Steam Audio** | https://github.com/ValveSoftware/steam-audio | Apache-2.0 | US / EN | Oclusión acústica y reverberación geométrica basada en las mallas 3D del escenario. |

### D. Scripting, Profiling y Arquitectura de Referencia
| Proyecto | Enlace GitHub | Licencia | Origen | Qué resuelve y dónde encaja en StrataEngine |
| :--- | :--- | :--- | :--- | :--- |
| **Luau** | https://github.com/luau-lang/luau | MIT | US / EN (Roblox) | Lenguaje de scripting embebible en C++ con tipado gradual, sandbox y hot-reload rápido, ideal como complemento textual de `Logic Graph`. |
| **Tracy Profiler** | https://github.com/wolfpld/tracy | BSD-3 | PL / EN | Profiler CPU + **DX12/Vulkan GPU** en tiempo real con resolución de nanosegundos, memoria y locks. |
| **Piccolo Engine (GAMES104)** | https://github.com/BoomingTech/Piccolo | MIT | **ZH / EN (China)** | Motor de referencia del curso **GAMES104** (Booming Tech): excelente arquitectura de reflexión C++, Asset Meta, World Partition y separación Editor/Runtime. |

### E. Model Context Protocol (MCP) para Motores 3D y Juegos
| Proyecto | Enlace GitHub | Licencia | Qué aporta a `StrataMCP` |
| :--- | :--- | :--- | :--- |
| **hkr04/cpp-mcp** | https://github.com/hkr04/cpp-mcp | MIT | Referencia de servidor MCP nativo en C++ sobre JSON-RPC 2.0 (`stdio` + HTTP/SSE) con `nlohmann::json`. |
| **Neumann-Labs/mcp-cpp** | https://github.com/Neumann-Labs/mcp-cpp | MIT | Patrones de registro de herramientas y esquemas JSON tipados en C++ moderno. |
| **IvanMurzak/GameDev-MCP-Server** | https://github.com/IvanMurzak/GameDev-MCP-Server | Apache-2.0 | Arquitectura unificada para lectura de logs, capturas de viewport y ejecución de pruebas en editores de juegos. |
| **glonorce/Blender_mcp** | https://github.com/glonorce/Blender_mcp | MIT | Puente TCP local + operaciones por lotes (*batch*) para minimizar latencia y consumo de tokens. |

---

## 2. Papers Científicos Clave (Sin Ray Tracing Hardware Obligatorio)

### Iluminación Global (GI), Sombras y Geometría GPU-Driven
1. **CWBVH (Compressed Wide BVHs)** — Henri Ylitie, Tero Karras, Samuli Laine (*HPG 2017*, NVIDIA).
   - *Paper*: **Efficient Incoherent Ray Traversal on GPUs Through Compressed Wide BVHs** (8-wide BVH comprimido a 80 bytes por nodo).
   - *Uso en StrataEngine*: Ya base de `Renderer/src/CWBVHBuilder.cpp` y `Shaders/CWBVHTrace.hlsl` para GI por Compute Shader en GPUs de 4–6 GB sin núcleos RT.
   - *Repos de referencia*: https://github.com/AlanIWBFT/CWBVH · https://github.com/jbikker/tinybvh
2. **Radiance Cascades** — Alexander Sannikov (*2023/2024*).
   - *Paper / Notas*: **Radiance Cascades: A Novel Approach to Calculating Global Illumination** (GI multi-escala sin ruido ni *ghosting* temporal).
   - *Uso en StrataEngine*: Evolución directa de `Shaders/StrataGiCascade.hlsl` hacia *3D Split Radiance Cascades*.
   - *Repos de referencia*: https://github.com/Raikiri/RadianceCascadesPaper · https://github.com/entropylost/chandra
3. **DDGI (Dynamic Diffuse Global Illumination)** — Zander Majercik et al. (*JCGT 2019*, NVIDIA).
   - *Paper*: **Dynamic Diffuse Global Illumination with Ray-Traced Irradiance Fields** (sondas de irradiancia en mundo con momentos de visibilidad para eliminar *light leaking*).
   - *Uso en StrataEngine*: Combinado con **StrataBake** o **CWBVH**, entrega GI multi-rebote estable a 90/120 Hz en **Meta Quest** y GPUs modestas.
4. **Visibility Buffer & GPU-Driven Rendering** — Christopher Burns & Warren Hunt (*JCGT 2013*) + Sebastian Aaltonen (*SIGGRAPH 2015*, Ubisoft).
   - *Paper*: **The Visibility Buffer: A Cache-Friendly Approach to Deferred Shading**.
   - *Uso en StrataEngine*: Complementa `DecimaOcclusionPipeline.hpp` + `meshoptimizer` para renderizar escenas masivas con mínimo *overdraw*.

### Animación de Personajes de Alta Fluidez
5. **Inertialization** — David Bollo (*GDC 2018*, The Coalition — *Gears of War 4*).
   - *Charla / Paper*: **Inertialization: High-Performance Animation Transitions in Gears of War** (decaimiento polinomial quíntico $1 - 10t^3 + 15t^4 - 6t^5$ sin muestreo doble).
   - *Uso en StrataEngine*: Ya implementado en `Core/include/Core/Anim/AnimatorComponent.hpp` (`InertializeTo`) y seleccionable en `3D Anim Studio`.
6. **Learned Motion Matching** — Daniel Holden et al. (*SIGGRAPH 2020*, Ubisoft La Forge).
   - *Paper*: **Learned Motion Matching** (reemplaza bases de datos pesadas en RAM por redes ligeras *Projector / Stepper / Decompressor*).
   - *Uso en StrataEngine*: Referencia futura para locomoción realista en `StrataRig` / `3D Anim Studio`.
7. **Foot Locking & Procedural Lean (CEDEC — Japón)** — Presentaciones técnicas de *RE Engine* (Capcom) y *Luminous* (Square Enix).
   - *Uso en StrataEngine*: Complementa `StrataRigGraph.hpp` (`FootPlacement`, `SpringBone`) para evitar deslizamiento de pies (*foot sliding*) en pendientes de terreno procedural.
