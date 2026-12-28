# 06 — Propuesta Técnica Priorizada: Integración de Papers Científicos en StrataEngine

> **Contexto del motor analizado (`E:\StrataEngine`):** C++20 · DirectX 12 · **0% Ray Tracing Hardware obligatorio** · EnTT · Jolt Physics · `ozz-animation` · `meshoptimizer` · `tinybvh` · `Basis Universal (KTX2)` · `Slang` · `Effekseer DX12` · `Recast & Detour` · `OpenXR` · `Steam Audio` · `StrataBake GI` · `WorldPartition` · `StrataMCP` (23 herramientas).
> **Fuentes auditadas:** `docs/research/OPEN_SOURCE_AND_PAPERS.md` y `docs/research/02_OpenSource_and_Papers_Research.md`.

---

## 1. Matriz de Evaluación Global (Impacto vs. Esfuerzo vs. 0% RT Hardware)

| # | Paper Científico | Estado actual en StrataEngine | Impacto Visual / FPS | Esfuerzo | 0% RT Hardware | Clasificación |
| :-: | :--- | :--- | :-: | :-: | :-: | :--- |
| **1** | **DDGI** *(Majercik et al., JCGT 2019 — Dynamic Diffuse GI with Irradiance Fields)* | `StrataBake` + `CWBVHTrace.hlsl` ya existen, pero sin momentos de visibilidad Chebyshev | **Muy Alto** | Medio | **100%** | **Tier S — Integrar YA** |
| **2** | **Foot Locking & Procedural Lean/Bank** *(CEDEC — RE Engine / Luminous)* | `StrataRigGraph.hpp` ya tiene `TwoBoneIK`, `FootPlacement` y `SpringBone`, pero sin *Foot Lock* ni *Lean* | **Alto** | **Bajo** | **100%** | **Tier S — Integrar YA** |
| **3** | **CWBVH — Fase 2: TLAS Dinámico + Refit + Bake** *(Ylitie, Karras, Laine — HPG 2017)* | `CWBVHBuilder.cpp` + `tinybvh` + `CWBVHTrace.hlsl` ya integrados (solo BLAS estático) | **Muy Alto** | Medio | **100%** | **Tier S — Completar YA** |
| **4** | **Radiance Cascades (2D/3D Split)** *(Alexander Sannikov, 2023/2024)* | Existe `Shaders/StrataGiCascade.hlsl` (cascadas legacy), aún sin fusión angular RC real | **Muy Alto** | Medio-Alto | **100%** | **Tier A — Siguiente Fase** |
| **5** | **GPU-Driven Meshlets + Visibility Buffer** *(Burns & Hunt, JCGT 2013 + Aaltonen, SIGGRAPH 2015)* | `meshoptimizer` y `DecimaOcclusionPipeline.hpp` (Hi-Z) ya están; falta *Meshlet Culling* + `ExecuteIndirect` | **Alto** *(mundos grandes)* | Alto | **100%** | **Tier A — Siguiente Fase** |
| **6** | **Learned Motion Matching** *(Holden et al., SIGGRAPH 2020)* | `MotionMatchingPlugin.hpp` clásico ya cubre búsqueda en CPU para sets indies | Medio *(solo MoCap >100 MB)* | Muy Alto *(pipeline ML)* | **100%** | **Tier B — Experimental / Futuro** |
| **7** | **Inertialization** *(David Bollo, GDC 2018)* | **Ya implementado** (`AnimatorComponent::InertializeTo` + `3D Anim Studio`) | Alto | — | **100%** | **Ya Cubierto** *(solo enlazar con Motion Matching)* |

---

## 2. Propuesta Detallada: Top 5 Papers Recomendados para Integrar

### 1. DDGI con Momentos de Visibilidad Chebyshev (Majercik et al., JCGT 2019) — **Tier S**
- **Problema concreto que resuelve:** Las sondas volumétricas actuales de `StrataBake` (`StrataBake.hpp` / `StrataGiComposite.hlsl`) pueden sufrir *light leaking* (luz exterior filtrándose a través de paredes delgadas hacia interiores) y requieren re-bake manual cuando cambian luces dinámicas o la hora del día.
- **Cómo encaja en la arquitectura actual:**
  - En `Renderer/include/Renderer/Baking/StrataBake.hpp` y `Renderer/src/StrataBake.cpp`: añadir un segundo atlas octaédrico por sonda con **momentos de distancia $(d, d^2)$** calculados con el raycaster existente (acelerado por `CWBVH` / `tinybvh`).
  - En `Shaders/StrataGiComposite.hlsl`: aplicar el **test de desigualdad de Chebyshev** + *normal bias* para descartar sondas detrás de muros y actualizar incrementalmente un subconjunto de sondas por frame en `CWBVHTrace.hlsl` (GI semi-dinámica multi-rebote sin DXR).
- **Modalidad recomendada:** **Core Nativo** (extensión directa de `StrataBake` + `StrataGiComposite.hlsl`).
- **Riesgos y verificación:**
  - *Riesgo:* Consumo extra de VRAM por el atlas de profundidad (mitigado con `R16G16_FLOAT` 16×16 por sonda).
  - *Verificación:* Escena interior cerrada con luz solar exterior intensa → **0% light leaking** en esquinas; costo de muestreo < **0.4 ms** en 1080p y estable a **90 FPS** en presupuesto Meta Quest.

---

### 2. Foot Locking & Procedural Lean / Turn-in-Place (CEDEC — Capcom RE Engine / Square Enix Luminous) — **Tier S**
- **Problema concreto que resuelve:** Al usar avatares **Mixamo**, **VRM 1.0** o **Rigify** sobre el terreno procedural con pendientes, los pies tienden a deslizarse (*foot sliding*) durante giros o frenadas, y el torso luce rígido al cambiar de dirección con el mando o teclado.
- **Cómo encaja en la arquitectura actual:**
  - En `Core/include/Animation/StrataRigGraph.hpp`: añadir 2 nuevos nodos evaluables en el grafo procedural:
    1. **`FootLockNode`**: detecta contacto cuando la velocidad del tobillo < umbral y bloquea la posición mundo del pie usando `SampleSceneGroundHeight(...)` + el `TwoBoneIK` ya existente hasta que la pierna supere el ángulo/distancia de despegue.
    2. **`ProceduralLeanNode`**: aplica rotación suave de *roll/pitch* en `Spine` / `Chest` proporcional a la aceleración lateral (`cross(vel, prevVel)`) y velocidad angular de giro.
  - Exponer ambos nodos en el editor visual `3D Rig & IK` (`Editor/src/EditorUI/panels/RigGraphPanel.hpp`).
- **Modalidad recomendada:** **Core Nativo** dentro de `StrataRig`.
- **Riesgos y verificación:**
  - *Riesgo:* Hiperextensión de rodilla si el pie queda bloqueado demasiado tiempo (mitigado con `maxLockDistance` + *soft IK blend*).
  - *Verificación:* Personaje humanoide corriendo y frenando en terreno procedural con colinas → desplazamiento del pie en fase de apoyo < **2 cm** y < **0.05 ms/personaje** en CPU.

---

### 3. CWBVH Fase 2: TLAS por Instancia + Refit Dinámico + Aceleración de StrataBake (Ylitie et al., HPG 2017) — **Tier S**
- **Problema concreto que resuelve:** Actualmente `CWBVHBuilder.cpp` construye un único BLAS estático. Si un objeto se mueve o rota en el editor o en runtime, hay que reconstruir toda la escena desde cero, y `StrataBake` aún no aprovecha `tinybvh` para acelerar los bakes offline.
- **Cómo encaja en la arquitectura actual:**
  - En `Renderer/src/CWBVHBuilder.cpp` y `Renderer/include/Renderer/GPUBVHTypes.hpp`: separar BLAS por mesh única + **TLAS ligero** actualizado cada frame con las matrices inversas de `GPUBLASInstance` (`tinybvh::BVH::Refit()` para objetos dinámicos).
  - En `Renderer/src/StrataBake.cpp`: usar el `CWBVH` / `tinybvh` para trazar los rayos del bake offline (**10×–30× más rápido** en escenas grandes).
- **Modalidad recomendada:** **Híbrido** (TLAS en **Core Nativo**; acelerador `tinybvh` ya conectado como **Plugin Opcional** en `Plugins Manager`).
- **Riesgos y verificación:**
  - *Riesgo:* Degradación del SAH tras muchos refits seguidos (mitigado con rebuild asíncrono del TLAS en `JobSystem` cada N frames).
  - *Verificación:* Mover 20 pilares en tiempo real → actualización TLAS < **0.2 ms** CPU; tiempo de `StrataBake` reducido ≥ **5×** en escenas de >50k triángulos.

---

### 4. Radiance Cascades (2D / 3D Split Radiance Cascades — Alexander Sannikov, 2023/2024) — **Tier A**
- **Problema concreto que resuelve:** Las soluciones de GI por raymarching/path-tracing en tiempo real sufren ruido (*fireflies*) o *ghosting* por acumulación temporal (TAA). **Radiance Cascades** entrega GI completamente **libre de ruido y sin dependencia temporal**, con un encaje extraordinario para el pipeline **HD-2D** (`StrataMiniGame`) y escenarios estilizados.
- **Cómo encaja en la arquitectura actual:**
  - Evolucionar `Shaders/StrataGiCascade.hlsl` (y su versión `.slang` para **WebGPU / Vulkan / DX12**) implementando el **merging angular entre cascadas** ($C_0 \leftarrow C_1 \leftarrow \dots \leftarrow C_n$) donde cada cascada superior reduce resolución espacial a la mitad y duplica/cuadruplica resolución angular.
  - Usar `CWBVHTrace.hlsl` (3D) o el depth/SDF 2.5D en escenas HD-2D para evaluar los intervalos de rayos por cascada.
- **Modalidad recomendada:** **Core Nativo** (nuevo modo seleccionable en `StrataGiMode`: `StrataBake DDGI` vs `Radiance Cascades`).
- **Riesgos y verificación:**
  - *Riesgo:* Artefacto *ringing* / *penumbra banding* si el espaciado entre cascadas es muy agresivo (mitigado con **bilinear fix** y *interval overlap* del paper de Sannikov).
  - *Verificación:* Escena HD-2D con antorchas y emisivos dinámicos → **0 ruido**, **0 ghosting** al mover la cámara rápido, costo < **1.5 ms** a 1080p en GPU de gama media.

---

### 5. GPU-Driven Meshlets + Hi-Z Culling (Burns & Hunt 2013 + Aaltonen 2015) — **Tier A**
- **Problema concreto que resuelve:** En mundos abiertos con `WorldPartition` y cientos de props PCG, el envío draw-call por draw-call desde CPU se convierte en el cuello de botella principal antes de saturar la GPU.
- **Cómo encaja en la arquitectura actual:**
  - **Paso 1 (80% del beneficio, bajo riesgo):** En `Assets/src/GltfImporter.cpp`, usar `meshopt_buildMeshlets` + `meshopt_computeMeshletBounds` (ya compilado vía `meshoptimizer`) para empaquetar cada malla en meshlets de 64 vértices / 124 triángulos con esfera y cono de normales (*backface cluster culling*).
  - **Paso 2:** Conectar `Renderer/include/Renderer/Occlusion/DecimaOcclusionPipeline.hpp` (que ya hace **Two-Pass Hi-Z**) a un buffer de comandos `ID3D12CommandSignature` (`ExecuteIndirect`) para dibujar los clusters visibles en 1 sola llamada GPU-Driven.
  - **Paso 3 (Opcional futuro):** Visibility Buffer (`R32_UINT` TriID + InstanceID) solo si el proyecto apunta a escenas fotorrealistas con cientos de materiales por frame.
- **Modalidad recomendada:** **Core Nativo** (activable por escena / proyecto desde `Occlusion & Visibility`).
- **Riesgos y verificación:**
  - *Riesgo:* Complejidad de sincronización DX12 con `ExecuteIndirect` y `UAV` barriers.
  - *Verificación:* Escena con **500+ instancias / 2M triángulos** → draw calls CPU reducidas en **>90%** y aumento de FPS ≥ **2×** frente al loop de dibujo tradicional.

---

## 3. Papers Clasificados como *Tier B / Descartar por ahora*

1. **Learned Motion Matching (SIGGRAPH 2020 — Holden et al.):**
   - *Por qué esperar:* Requiere entrenar redes neuronales (PyTorch) por cada set de captura de movimiento y solo supera al Motion Matching clásico cuando la base de datos supera ~100 MB de MoCap. Con `MotionMatchingPlugin.hpp` + `ozz-animation` + `Inertialization` ya cubrimos el 95% de los casos AAA indies con **0 dependencia de entrenamiento ML**.
2. **Inertialization (GDC 2018 — Bollo):**
   - *Estado:* **Ya implementado** en `AnimatorComponent::InertializeTo(...)` y seleccionable en `3D Anim Studio`. Solo queda conectarlo automáticamente cuando `MotionMatchingDatabase::Search(...)` devuelva `switched == true`.

---

## 4. Hoja de Ruta Ejecutable en 3 Sprints (Cero Riesgo al Build)

```mermaid
flowchart LR
    S1["Sprint A (Tier S Rápido)<br/>FootLock + ProceduralLean<br/>+ MotionMatching->Inertialize"] --> S2["Sprint B (Tier S GI)<br/>CWBVH TLAS/Refit + Bake<br/>+ DDGI Chebyshev Visibility"]
    S2 --> S3["Sprint C (Tier A Rendering)<br/>Radiance Cascades (HD-2D/3D)<br/>+ Meshlets ExecuteIndirect"]
```

| Sprint | Entregables exactos | Archivos principales | Impacto inmediato |
| :--- | :--- | :--- | :--- |
| **Sprint A** | `FootLockNode`, `ProceduralLeanNode` en `StrataRigGraph` + puente `MotionMatching → InertializeTo` | `StrataRigGraph.hpp`, `RigGraphPanel.hpp`, `MotionMatchingPlugin.hpp` | Personajes 3D (Mixamo/VRM) sin *foot sliding* y con inclinación natural en pendientes |
| **Sprint B** | `CWBVH` TLAS + Refit + aceleración de `StrataBake` + momentos Chebyshev **DDGI** | `CWBVHBuilder.cpp`, `StrataBake.hpp/.cpp`, `StrataGiComposite.hlsl` | **0% light leaking**, bakes **5×–20× más rápidos**, GI lista para 90 FPS en Meta Quest |
| **Sprint C** | **Radiance Cascades** real (`.slang` / `.hlsl`) + **Meshlets** (`meshopt_buildMeshlets`) + Hi-Z `ExecuteIndirect` | `StrataGiCascade.hlsl`, `GltfImporter.cpp`, `DecimaOcclusionPipeline.hpp` | GI HD-2D/3D sin ruido ni *ghosting* + escenas masivas GPU-Driven |
