# StrataEngine — Video a Animación 3D, Rigging y Animación Procedural (Repositorios Open-Source y Arquitectura)

> **Objetivo:** Tomar **cualquier video común (`.mp4`, `.mov` o webcam)** de una persona moviéndose, extraer su esqueleto 3D, limpiar el ruido automáticamente y convertirlo en **animación editable en el Timeline + animación procedural reactiva** sobre cualquier personaje riggeado en **StrataEngine** (`StrataHumanoid` 22 huesos + `StrataRetargeter` + `StrataRigGraph` + `ProceduralIKSolver`).

---

## 1. Mejores Repositorios Open-Source de Video → Animación 3D

| Repositorio | Conferencia / Origen | Licencia | Calidad de Raíz/Pies | Requisitos | Ideal para StrataEngine |
| :--- | :--- | :---: | :---: | :---: | :--- |
| **`google-ai-edge/mediapipe` (BlazePose 3D World Landmarks)** | Google AI | **Apache 2.0** (100% comercial) | Buena (33 puntos 3D en metros) | **Solo CPU** (30–60 FPS) | **MEJOR OPCIÓN INTEGRADA 1-CLICK.** Sin restricciones de licencia SMPL, súper ligero, funciona con webcam o `.mp4` mediante worker Python o C++ ONNX. |
| **`zju3dv/GVHMR`** *(Gravity-View Human Motion Recovery)* | **SIGGRAPH Asia 2024** | Código Open-Source *(SMPL requiere registro MPI)* | **Excelente** (cero deriva en videos largos, trayectoria global real) | GPU NVIDIA (~6 GB VRAM) | **CALIDAD CINE / AAA** para importar coreografías, saltos, parkour y peleas desde video monocular con trayectoria real en el mundo. |
| **`yohanshin/WHAM`** *(World-grounded Humans with Accurate Motion)* | **CVPR 2024** | **MIT** *(SMPL requiere registro MPI)* | **Excelente** (SLAM de cámara + módulo anti-deslizamiento de pies) | GPU NVIDIA (~6–8 GB VRAM) | Ideal para videos donde la **cámara se mueve** (paneos, seguimientos, subir escaleras). |
| **`FORTH-ModelBasedTracker/MocapNET`** | FORTH (Grecia) | Open-Source C++ | Media–Buena (exporta **`.bvh` directo**) | CPU / GPU ligera | Referencia C++ directa para escribir **`.bvh`** en tiempo real desde webcam. |
| **`BSIG/MotionBERT`** | ICCV 2023 | MIT / Apache | Muy Buena (suaviza oclusiones 2D→3D) | GPU / ONNX | Lifting temporal 2D→3D (exportable a **ONNX Runtime C++**). |
| **`freemocap/freemocap`** | FreeMoCap | Open-Source | Muy Buena (multi-cámara) | CPU | Estudio mocap casero con 2+ webcams baratas exportando a `.bvh`/`.fbx`. |
| **`NVlabs/ProtoMotions`** *(AMP — Adversarial Motion Priors)* | **NVIDIA Labs** | Open-Source | **Física 100% real** | GPU entrenamiento | Siguiente nivel: entrena una política física que **aprende el estilo del video** y reacciona a empujones, terrenos y obstáculos. |

> **Nota clave de licencias:** Los modelos basados en **SMPL/SMPL-X** (`GVHMR`, `WHAM`) tienen código abierto pero sus pesos `.pkl` pertenecen al Instituto Max Planck (requieren registro). En cambio, **MediaPipe BlazePose 3D + One-Euro Filter + Strata IK Foot-Lock** es **100% Apache 2.0 / MIT**, libre para distribución comercial directa dentro de StrataEngine!

---

## 2. Cómo Convertir un Video Crudo en Animación Procedural Real (Pipeline en 5 Fases)

Un video capturado por IA siempre tiene 3 defectos: **temblor (*jitter*)**, **pies que patinan (*foot skating*)** y **rigidez** (si el terreno tiene una pendiente, el personaje atraviesa el suelo). Así es como lo convertimos en **animación procedural de juego** dentro de StrataEngine:

```mermaid
flowchart LR
    A["Video (.mp4 / Webcam)"] --> B["Pose 3D Extractor<br/>(MediaPipe 3D / GVHMR / WHAM)"]
    B --> C["One-Euro Filter<br/>(Elimina jitter sin lag)"]
    C --> D["StrataRetargeter<br/>(33 Landmarks -> 22 Huesos)"]
    D --> E["Foot-Contact + 2-Bone IK<br/>(Cero deslizamiento + Terreno)"]
    E --> F["Timeline (.sanim.json)<br/>+ StrataRigGraph Procedural"]
```

### Fase 1 — Extracción 3D del Video (`.mp4` → JSON/BVH)
- Un script ligero (`Tools/VideoMocap/video_to_bvh.py`, ejecutado en segundo plano desde el Editor) usa **MediaPipe Pose Landmarker** (o **GVHMR/WHAM** como backend "Pro" opcional) para extraer las 33 articulaciones 3D cuadro por cuadro y guardar un `.bvh` limpio.

### Fase 2 — Filtrado Inteligente sin Lag (**One-Euro Filter**, Casiez et al. CHI 2012)
- En ~30 líneas de C++20 dentro de `StrataRetargeter.hpp`:
  - Cuando un hueso está casi quieto → filtrado fuerte (elimina el temblor de la cámara).
  - Cuando el hueso se mueve rápido (golpe, salto, carrera) → filtrado mínimo (conserva el *snappiness* y *timing* exactos del video).

### Fase 3 — Detección Automática de Contacto de Pies + 2-Bone IK Foot Lock
- Detecta automáticamente los frames donde la velocidad del tobillo/pie es cercana a cero (`|v_foot| < threshold` y `y_foot` cerca del suelo).
- Bloquea la posición mundial del pie durante esos frames y resuelve **2-Bone IK** (`ProceduralIKSolver.hpp`) hacia la rodilla y la cadera → **elimina el *foot skating*** y hace que el personaje se adapte automáticamente a terrenos inclinados y escaleras!

### Fase 4 — Descomposición a Animación Procedural (`StrataRigGraph`)
En lugar de solo reproducir un clip rígido, extraemos automáticamente **parámetros procedurales** del video:
- **Frecuencia de zancada (*Stride Frequency*)** y **fase de ciclo** (para acelerar/frenar el caminar dinámicamente según la velocidad del jugador).
- **Amplitud de rebote de cadera (*Hip Bob*)** e **inclinación del torso (*ProceduralLean*)** (conectado directamente a nuestro nodo `ProceduralLean` en `StrataRigGraph.hpp`!).
- **Capas aditivas procedurales:** sobre la base capturada del video, `StrataRigGraph` suma en tiempo real **Look-At de cabeza hacia el objetivo**, **SpringBone** en cabello/capa y **FootPlacement** sobre el terreno procedural.

### Fase 5 — Edición Final en el Timeline y Exportación
- El resultado entra directo al **Timeline (`Dope Sheet` + `Graph Editor`)** como `.sanim.json`, permitiendo ajustar el *Timing & Spacing* con tangentes Bézier, mezclarlo en **Motion Matching** o exportarlo a **`.glb` / `.fbx`**.

---

## 3. Plan de Implementación Propuesto para StrataEngine

| Sprint | Entregable | Esfuerzo |
| :---: | :--- | :---: |
| **Sprint 1** | **One-Euro Filter + Auto Foot-Contact IK Lock** dentro de `StrataRetargeter.hpp` (mejora al instante cualquier `.fbx` o `.bvh` importado!). | **Bajo** |
| **Sprint 2** | **Herramienta `Import Animation from Video (.mp4)`** en `TimelinePanel.cpp` + script `Tools/VideoMocap/video_to_bvh.py` (usando MediaPipe Pose 3D Apache 2.0 → `.bvh` → `StrataRetargeter` → Timeline + botón **"Extract Procedural Gait to Rig Graph"**). | **Medio** |
| **Sprint 3** | **Backend Pro opcional (`GVHMR` / `WHAM`)** en el Plugins Manager para captura monocular de calidad cine con trayectoria global real. | **Medio–Alto** |
