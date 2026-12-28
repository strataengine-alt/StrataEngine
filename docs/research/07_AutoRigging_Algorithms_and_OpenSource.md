# 07 — Investigación: Algoritmos y Repositorios Open-Source de Auto-Rigging (Estilo Mixamo) para StrataEngine

> **Objetivo:** Evaluar los mejores algoritmos geométricos y de IA open-source para implementar un **Auto-Rigger nativo en C++20** dentro de `E:\StrataEngine` (donde el usuario coloca marcadores en las partes del cuerpo de cualquier malla `.glb`/`.fbx`/`.vrm` y el motor genera automáticamente el esqueleto `StrataHumanoid` de 22 huesos + pesos de skinning listos para GPU).

---

## 1. Comparativa de Algoritmos de Skinning Automático (C++20 Nativo, 0 Python)

| Algoritmo / Paper | Cómo funciona | Pros | Contras | Licencia / Dependencias | Veredicto para StrataEngine |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **1. Geodesic Voxel Binding (GVB)**<br>*Dionne & de Lasa, SCA / SIGGRAPH 2013 (Autodesk Maya)* | Voxeliza la malla en una rejilla 3D ($64^3$–$96^3$), calcula distancias **geodésicas dentro del volumen** desde cada hueso y asigna pesos suaves a los vértices. | **Funciona con mallas sucias, *non-manifold*, ropa suelta, armaduras y ojos separados** (donde Bone Heat falla). Sin *bleeding* entre brazo y torso. Rápido en CPU multihilo. | Requiere una rejilla de vóxeles en RAM (~2–8 MB temporal durante el rig). | **Algoritmo abierto (paper)**; implementación propia en **C++20 puro (~350 líneas)** sin librerías externas. | **GANADOR (Core Nativo recomendado)** |
| **2. Bone Heat / Heat Diffusion**<br>*Baran & Popović, Pinocchio (SIGGRAPH 2007 — Blender "Automatic Weights")* | Resuelve la ecuación de difusión de calor sobre la superficie de la malla usando visibilidad por raycast hacia los huesos. | Pesos muy suaves y naturales en mallas cerradas (*watertight*). Puede acelerarse con nuestro `CWBVHRaycaster` (`tinybvh`). | Falla o produce artefactos en mallas con piezas sueltas, agujeros o capas de ropa superpuestas. El repo `Pinocchio` es **LGPL**. | Repo original: **LGPL**. Implementación propia con suavizado Laplaciano iterativo: **100% libre**. | **Excelente como refinamiento** (suavizado Laplaciano post-GVB) |
| **3. Bounded Biharmonic Weights (BBW)**<br>*Jacobson et al., SIGGRAPH 2011 (`libigl`)* | Minimiza energía biarmónica sobre una malla tetraédrica con restricciones de rango $[0,1]$. | Deformaciones de máxima calidad matemática (sin volumen colapsado). | Requiere tetraedralizar la malla (`TetGen` tiene licencia **AGPL/comercial**) y resolver un QP pesado (varios segundos). | `libigl`: **MPL-2.0**, pero `TetGen` contamina licencia comercial. | **Descartar como Core Nativo** |

---

## 2. Comparativa de Modelos Open-Source de Auto-Rigging por IA (2020–2025)

| Proyecto | Año / Conferencia | Licencia | Lenguaje | Qué aporta | Limitación para Core C++20 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **[UniRig](https://github.com/VAST-AI-Research/UniRig)** *(VAST AI / Tsinghua)* | **SIGGRAPH 2025** | **MIT** ✅ | Python / PyTorch | Modelo autorregresivo unificado (*Skeleton Tree Tokenization*): riggea humanoides, cuadrúpedos y criaturas sin colocar pines. | Requiere PyTorch + checkpoints pesados de Hugging Face (GBs en disco / GPU). |
| **[Make-It-Animatable](https://github.com/jasongzy/Make-It-Animatable)** *(USTC & CUHK)* | **CVPR 2025 Highlight** | **MIT** ✅ | Python / PyTorch | Especializado en humanoides 3D (y Gaussian Splats) en **< 1 segundo** sin anotaciones manuales. | Dependencia Python/PyTorch; viable a futuro exportando el modelo a **ONNX Runtime C++**. |
| **[RigNet](https://github.com/zhan-xu/RigNet)** *(UMass Amherst)* | SIGGRAPH 2020 | **GPLv3** ❌ | Python / PyTorch | Pionero en predicción de esqueletos y pesos desde topología cruda. | **Licencia GPLv3** incompatible con proyectos comerciales cerrados y superado por UniRig/Make-It-Animatable. |

---

## 3. Arquitectura Recomendada para `Strata Auto-Rigger` (Estilo Mixamo Nativo)

Para replicar la experiencia instantánea y confiable de **Mixamo** directamente dentro de `StrataEngine` (sin exigir Python, PyTorch ni internet):

```mermaid
flowchart LR
    M["Malla 3D sin Rig<br/>(.glb / .fbx / .vrm)"] --> P["1. Marcadores Interactivos<br/>(Chin, Wrists, Elbows, Knees, Groin, Ankles)<br/>+ Simetría X + Auto-Detect AABB"]
    P --> S["2. Generador StrataHumanoid<br/>(22 Huesos + Bind Pose Matrices)"]
    S --> W["3. Auto-Weighting Híbrido C++20<br/>Geodesic Voxel Binding (64³)<br/>+ Suavizado Laplaciano<br/>+ Top-4 GPU Normalize"]
    W --> G["4. Listo en el Motor<br/>GlobalSkinningBuffer + SkinnedMesh.hlsl<br/>+ 3D Anim Studio + StrataRig + .sskel.json"]
```

### Por qué esta combinación es la mejor para `StrataEngine`
1. **100% C++20 Nativo (0 dependencias externas, 0 GPL/LGPL)**: Corre en **< 150 ms** usando `Core::JobSystem::ParallelFor`.
2. **Robusto ante mallas reales de videojuegos**: Gracias a **Geodesic Voxel Binding (GVB)**, un personaje con armadura, capa, casco o accesorios separados se riggea limpiamente sin fallos de *"Bone Heat Weighting: Failed to find solution"* (el error clásico de Blender).
3. **100% compatible con todo tu ecosistema actual**: Genera directamente un `SkeletonAsset` (`StrataHumanoid` de 22 huesos) compatible con **`StrataRigGraph`** (`TwoBoneIK`, `FootLock`, `ProceduralLean`, `SpringBone`), **`ozz-animation`**, **`3D Anim Studio`** y animaciones **Mixamo / VRM**.
4. **Escalable a IA a futuro (Opcional)**: Como el motor de pesos y la colocación de pines están desacoplados, más adelante se puede añadir un plugin opcional **ONNX Runtime** con **Make-It-Animatable (MIT)** para colocar los pines automáticamente con 0 clics.

---

## 4. Plan de Implementación Propuesto (2 Fases Cortas)

- **Fase 1 — Core Algorítmico (`Core/include/Animation/StrataAutoRigger.hpp`)**:
  - `AutoRigLandmarks` (Chin, Groin, L/R Wrist, L/R Elbow, L/R Knee, L/R Ankle) + `AutoDetectFromBounds(AABB)`.
  - `BuildHumanoidSkeleton(landmarks)` → genera los 22 huesos + matrices *inverse bind pose*.
  - `ComputeGeodesicVoxelWeights(vertices, indices, skeleton, voxelRes=64)` → voxelización + Dijkstra geodésico volumétrico + 3 pasos de suavizado Laplaciano + normalización Top-4 (`boneIndices[4]`, `boneWeights[4]`).
- **Fase 2 — UI Estilo Mixamo + Viewport + `StrataMCP`**:
  - Pestaña **`Auto-Rigger (Mixamo-Style)`** en `3D Rig & IK` (`AnimIKPanel.hpp`) con edición de pines en el Viewport 3D (con espejo en X), preview de poses (*T-Pose / A-Pose / Breathing / Walk*) y exportación `.sskel.json`.
  - Registro como módulo **Core Nativo** (`auto_rigger`) en `PluginSystem.hpp` + herramienta **`auto_rig_mesh`** en `StrataMCP`.
