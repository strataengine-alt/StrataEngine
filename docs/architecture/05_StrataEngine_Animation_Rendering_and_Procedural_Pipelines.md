# 05 — Pipelines Unificados: Animación, Renderizado y Mundos Procedurales

Este documento detalla cómo deben interconectarse los 3 pipelines pesados de StrataEngine para eliminar duplicidades y escalar a escenas completas con múltiples personajes, materiales físicos y mundos abiertos.

---

## 1. Pipeline de Animación Unificado (Multi-Personaje en Runtime)

Inspirado en el flujo **Skeleton → Retargeter → UAF/AnimBlueprint → Control Rig → GPU Skinning** de UE 5.9, pero 100% en C++20 + EnTT:

```mermaid
flowchart LR
    subgraph Assets["Assets Compartidos en Disco (Inmutables)"]
        CHAR[Rigged Character<br/>.schar.json]
        CLIP[Anim Clips<br/>.sanim.json<br/>de GLB/FBX/BVH/MP4]
        AC[Anim Construct<br/>.sanimconstruct.json<br/>Estados + Transiciones + Blend]
    end

    subgraph PerEntity["Instancia por Entidad (EnTT Component)"]
        COMP[AnimConstructComponent<br/>stateId, time, params, footLockState]
    end

    subgraph RuntimeSys["AnimationRuntimeSubsystem (Por Frame)"]
        EVAL[1. State Machine + Cross-Fade]
        PROC[2. Procedural Rig<br/>Spring-Damper + Foot-Lock IK]
        SKIN[3. DQS / LBS Skinning<br/>Ozz SIMD / Compute Shader]
    end

    CHAR --> COMP
    CLIP --> AC
    AC --> COMP
    COMP --> EVAL --> PROC --> SKIN --> GPU[DX12 / WGPU Vertex Buffer]
```

### Decisiones clave de limpieza
1. **Unificar en un solo componente 3D**:
   - **`AnimConstructComponent`** pasa a ser el único componente oficial de animación 3D (absorbiendo la funcionalidad de `SkeletalAnimationComponent`, que queda solo como alias de migración para escenas viejas).
   - **Deprecar `Anim3DGraphAsset` (`.sanim3d.json`)** gradualmente a favor de **`AnimConstructAsset` (`.sanimconstruct.json`)** para que no existan dos formatos de máquina de estados 3D.
2. **Soporte Multi-Personaje Real**:
   - En lugar de un singleton `AutoRigLivePreviewState::Get()`, cada entidad con `AnimConstructComponent` tendrá su propia entrada `SkeletalRuntimeInstance` dentro de `AnimationRuntimeSubsystem` (sus propias matrices de huesos, su propio `ProceduralRigRuntimeState` y su propio ring-buffer DX12 o Compute Skinning Buffer).
   - Resultado: **1 Player + 20 Enemigos + NPCs** animados simultáneamente con Foot-Locking IK y Dual Quaternion Skinning.
3. **Siguiente salto de rendimiento (Compute Shader Skinning)**:
   - Hoy DQS corre en CPU y sube vértices al ring-buffer DX12 (súper rápido para 1–3 personajes de 30k vértices).
   - Para 20+ personajes, mover el lazo de DQS a un **HLSL Compute Shader (`SkinningDQS.hlsl`)** que recibe `StructuredBuffer<DualQuat>` (solo 22 huesos × 32 bytes = 704 bytes/frame por personaje!) multiplica el rendimiento por 15x.

---

## 2. Pipeline de Renderizado y Materiales

### De `SceneRenderer.hpp` (2,434 líneas) a Pases Modulares (Strata Render Graph)
Dividir `SceneRenderer.hpp` en pases claros y mantenibles dentro de `Renderer/src/Passes/`:
1. `ShadowPass` (Cascaded Shadow Maps)
2. `DepthPrePass` (Reversed-Z + picking buffer)
3. `OpaquePBRPass` (Standard GGX, Clearcoat, Cloth, Anisotropic, CEDEC Anime NPR + Bent Cones)
4. `SkyAtmospherePass` (Rayleigh/Mie + Day/Night)
5. `OceanPass` (JONSWAP/Gerstner + Fresnel + Foam)
6. `TranslucentOITPass` (Physical Glass PBR + WBOIT)
7. `VFXPass` (StrataFX / Effekseer)
8. `PostProcessPass` (Bloom, Exposure EV100, Depth-of-Field, Tone Mapping, FXAA)
9. `EditorOverlayPass` (Grid, Gizmos, Selection Outline, Control Rings, Weight Heatmap)

### Material Maestro vs. Material Instance (`.smatinst.json`)
- **Material Maestro (`.smat.json`)**: Define el grafo de nodos en **Shader Graph** y compila el shader HLSL (caché en `Cache/Shaders/`).
- **Material Instance (`.smatinst.json`)**: Apunta por GUID a un Material Maestro y solo sobrescribe valores (`Albedo`, `Roughness`, `Metallic`, `AlbedoMap`, `Opacity`, `IOR`). Editar una instancia es **instantáneo (0 ms de compilación)**.
- **Shaders en archivos `.hlsl` externos**: Sacar el HLSL embebido de `SceneShaders.hpp` (que ya topó con el límite MSVC `C2026` de 16 KB) para cargarlo limpiamente desde `Shaders/*.hlsl` con hot-reload en vivo!

---

## 3. Pipeline de Mundos Procedurales (Terrain + Geo Graph + Ocean + World Partition)

```mermaid
flowchart LR
    TER[Procedural Terrain<br/>Heightfield + Jolt Collider] --> GEO[Geo Graph - PCG<br/>Surface Sampler + Poisson + Biomas]
    OCE[Mathematical Ocean<br/>JONSWAP + Gerstner + Buoyancy] --> GEO
    GEO --> WP[World Partition<br/>Streaming por Celdas 64x64m]
    WP --> INST[GPU Instanced Rendering]
```

- **Regla de interconexión**:
  - `Geo Graph` consulta automáticamente la altura del terreno (`SampleTerrainHeight`) **y** el nivel del océano (`StrataOceanSystem::config.waterLevelY`) para nunca plantar árboles bajo el agua y colocar rocas/espuma justo en la línea de costa.
  - Los cambios de altura en el terreno disparan automáticamente la reconstrucción del collider de Jolt y el re-scatter de `Geo Graph`.
