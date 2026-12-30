# 06 — Rediseño Completo de la UI y UX de StrataEngine Editor

Este documento resuelve uno de los mayores dolores actuales del editor: **la saturación visual de 11+ pestañas simultáneas** y la fricción al conectar assets (personajes, animaciones, materiales y constructs).

---

## 1. Diagnóstico de la UI Actual vs. Objetivo

### Qué genera fricción hoy
1. **Demasiadas pestañas abiertas por defecto en el centro**: `Plugins Manager`, `StrataFX`, `Geo Graph`, `Logic Graph`, `Construct Editor`, `Viewport`, `Shader Graph`, `3D Rig & IK`, `3D Anim Studio` compiten por espacio en la misma barra superior del Viewport.
2. **Panel derecho sobrecargado**: `Sky & Streaming`, `Inspector` y `Camera Optics` se apilan verticalmente dejando poco espacio para leer propiedades del objeto seleccionado.
3. **Editores de assets siempre visibles aunque no estés editando ese asset**: Si solo estás acomodando una escena, no necesitas ver `3D Rig & IK` ni `Shader Graph` ocupando espacio.

### Filosofía UX Objetivo (Inspirada en UE 5.9 + Identidad Propia Strata)
> **"Level Editor limpio por defecto; editores especializados bajo demanda al hacer doble clic en un asset."**

---

## 2. Layout Principal Propuesto (Level Editor)

```mermaid
flowchart TB
    subgraph TopBar["Barra Superior Única (42 px)"]
        TB1["Menu: File | Edit | Create | Window | Build"]
        TB2["Mode Switcher: Select | Terrain | Rig & Paint | Ocean | Foliage"]
        TB3["Play Controls: ▶ Play | ⏸ Pause | ⏹ Stop | ⚙ PIE"]
    end

    subgraph MainArea["Área Principal (Dockspace Limpio)"]
        direction LR
        LEFT["Scene Tree<br/>(Outliner)<br/>240 px"]
        CENTER["3D VIEWPORT<br/>(70% de la pantalla)<br/>Toolbar compacta: W/E/R, Local/Global, Lit/Unlit, Camera"]
        RIGHT["INSPECTOR<br/>(Tabs: Details | World & Sky | Camera)<br/>320 px"]
    end

    subgraph BottomBar["Barra Inferior (Plegable — Ctrl+Space)"]
        BOT["Asset Explorer (Content Drawer) | Timeline | Console | Profiler"]
    end

    TopBar --> MainArea --> BottomBar
```

### 4 Mejoras Concretas de Layout
1. **Viewport protagonista (70%+ de la pantalla)**: Solo el `Viewport` vive por defecto en el centro.
2. **Panel Derecho con 3 pestañas limpias** (en lugar de 3 ventanas apiladas):
   - **`Inspector`** (propiedades y componentes del objeto seleccionado, 100% de la altura!).
   - **`World & Sky`** (atmósfera, ciclo día/noche, niebla, StrataBake GI, Audio Mixer).
   - **`Camera & Post-FX`** (óptica de cámara, exposición EV100, DoF, color grading).
3. **Mode Switcher en la barra superior** (al estilo *Editor Modes*):
   - **`Select`** (edición normal de escena).
   - **`Terrain & Ocean`** (abre las herramientas de terreno, PCG y Océano Matemático).
   - **`Rig & Weight Paint`** (abre las herramientas de Auto-Rig, Control Circles y brocha de pesos).
4. **Content Drawer desplegable (`Ctrl + Space`)**: Puedes ocultarlo con una tecla para tener pantalla completa de Viewport, o fijarlo abajo como hoy.

---

## 3. Asset Editors Dedicados (Doble Clic en el Asset Explorer)

Cuando haces doble clic en cualquier asset en el **Asset Explorer** (o presionas `Open in ...` desde el Inspector), se abre una **pestaña de editor enfocada** (que puedes cerrar con `X` cuando termines):

| Tipo de Asset | Editor que se Abre | Herramientas Integradas |
| :--- | :--- | :--- |
| `.sconstruct.json` | **Construct Editor** | Grafo de lógica visual + Variables + Compilador + Debugger |
| `.sanimconstruct.json` | **Anim Construct Studio** | Máquina de estados + Parámetros en vivo + Cross-Fade + Procedural Rig |
| `.sanim.json` | **Timeline & Curve Studio** | Dope Sheet + Graph Editor (Bézier) + Import `.glb/.fbx/.bvh/.mp4` + Export |
| `.schar.json` / `.sskel.json` | **Rig & Skinning Studio** | Mixamo 13-Pin Front/Side + GVB + Weight Paint + Control Rings |
| `.smat.json` / `.smatinst.json` | **Shader Graph Studio** | Grafo PBR/NPR + Preview Sphere + Parámetros de Instancia |
| `.sgeograph.json` | **Geo Graph Studio** | Nodos PCG + Scatter + Preview de Bioma |
| `.sfx.json` / `.efkefc` | **StrataFX Studio** | Editor de partículas y efectos GPU |

---

## 4. Flujos "Zero-Friction" (Drop & Play en 2 Clics)

Además de los editores avanzados, **las tareas más comunes deben resolverse directo desde el Inspector con drag & drop**:
- **Arrastrar `.glb` / `.fbx` / `.bvh` / `.sanim.json` al Inspector de un personaje** → Agrega `Anim Construct`, auto-enlaza el rig si falta y reproduce la animación en vivo.
- **Arrastrar `.smat.json` al Viewport sobre un objeto** → Aplica el material directamente al mesh bajo el cursor (usando nuestro `PickEntityGpu` pixel-exact!).
- **Arrastrar `.sconstruct.json` a cualquier entidad** → Adjunta el script y lo deja listo para Play.
- **Buscador rápido de comandos (`Ctrl + P` — Quick Palette)**: Escribir `"Ocean"`, `"Anim Construct"`, `"Import Video"` o el nombre de cualquier asset/entidad para saltar a él sin buscar menús.

---

## 5. Identidad Visual Propia ("Strata Design System")

Para mantener diferenciación total de marca y máxima legibilidad:
- **Paleta propia**:
  - Fondo base: **Strata Obsidian (`#12161F`)**
  - Paneles: **Strata Slate (`#1A202C`)**
  - Acento primario (selección / Play / acciones clave): **Strata Cyan (`#26C6DA`)** y **Strata Amber (`#FFB300`)**
  - Estados activos de animación/IK: **Emerald (`#34D399`)**
- **Tipografía y espaciado**: Padding uniforme (8 px), headers con barra lateral de color por categoría (Azul = Transform/Mesh, Verde = Animación, Morado = Material, Ámbar = Gameplay/Física).
- **Undo/Redo contextual por ventana** (ya implementado con `EditorHistoryRouter`) con indicador visual discreto en la barra inferior (`Ctrl+Z: Move RigCtrl_LeftHand`).
