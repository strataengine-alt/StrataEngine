# 01 — Mapa de Arquitectura e Interconexiones de Unreal Engine 5.9

Este documento desglosa cómo funciona internamente **Unreal Engine 5.9** (basado en la documentación oficial de Epic Games) y **cómo se interconectan sus subsistemas** desde el núcleo hasta el Editor, sirviendo como plano de referencia conceptual para modernizar **StrataEngine**.

---

## 1. Visión General por Capas (Runtime vs. Editor)

La regla de oro de Unreal Engine es la **separación estricta entre módulos de Runtime y módulos de Editor**:
- **Todo lo que corre en un juego empaquetado** (Mundo, Escena, Física, Animación, Materiales compilados, Audio, IA, Gameplay, Input) vive en módulos **Runtime**.
- **El Editor** es únicamente una capa de herramientas encima del Runtime que **observa, edita, importa y serializa assets**, pero nunca es dueño de la lógica de ejecución del juego.

```mermaid
flowchart TB
    subgraph EditorLayer["Capa Editor (Solo Desarrollo)"]
        LE[Level Editor & Viewport]
        CB[Content Browser]
        AE[Asset Editors Dedicados<br/>Construct / Material / Anim / Rig]
        PIE[Play-In-Editor Manager]
        MCP[Python & MCP Automation]
    end

    subgraph SubsystemsLayer["Programming Subsystems (Ciclo de Vida Automático)"]
        ES[Engine Subsystem]
        WS[World Subsystem]
        GIS[GameInstance Subsystem]
        LPS[LocalPlayer Subsystem]
    end

    subgraph RuntimeCore["Núcleo Runtime (Empaquetable a Win64/Web/VR/Mobile)"]
        AR[Asset Registry & Loader<br/>GUID / Soft References]
        WLD[World / Level / World Partition]
        GF[Gameplay Framework<br/>GameMode / Controller / Pawn]
        EI[Enhanced Input + UI Routing]
        UAF[Animation Runtime - UAF<br/>State Machine / Motion Matching / Control Rig]
        RDG[Render Dependency Graph - RDG<br/>Materials / GI / Post-FX]
        PHY[Physics + Audio + PCG]
    end

    LE --> WLD
    CB --> AR
    AE --> AR
    PIE --> WLD
    MCP --> ES
    WLD --> GF
    GF --> EI
    GF --> UAF
    WLD --> PHY
    WLD --> RDG
    UAF --> RDG
    AR --> RDG
    AR --> UAF
```

---

## 2. Cómo se Interconectan los 6 Pilares de UE 5.9

### Pilar A — Core, Subsystems y Asset Registry
1. **Asset Registry**:
   - Escanea en segundo plano todo el proyecto y mantiene un índice en memoria (`FAssetData`: ruta, tipo, GUID, dependencias, etiquetas) **sin cargar los archivos pesados a RAM/VRAM**.
   - El **Content Browser**, los pickers del **Details Panel** y las búsquedas de la IA consultan el Asset Registry al instante.
   - Si mueves o renombras un archivo, las referencias no se rompen porque se resuelven por identificador/redirector.
2. **Programming Subsystems**:
   - En lugar de crear "God Objects" o singletons globales difíciles de limpiar al cambiar de escena, UE 5.9 divide los servicios por **tiempo de vida automático**:
     - `EngineSubsystem` (vive mientras el motor esté abierto).
     - `EditorSubsystem` (solo en el editor).
     - `WorldSubsystem` (nace al abrir una escena y muere limpiamente al cerrarla o salir de Play-In-Editor).
     - `GameInstanceSubsystem` (persiste entre cambios de nivel).
     - `LocalPlayerSubsystem` (uno por jugador local, ej. input y cámara).

### Pilar B — Gameplay Framework y Enhanced Input (UE 5.9)
En UE5, la lógica del juego **no vive amontonada en un solo archivo**, sino separada por responsabilidad:
- **`GameMode`**: Reglas del juego (qué personaje aparece, condición de victoria/derrota).
- **`PlayerController`**: Traduce entradas del jugador (teclado, ratón, mando Xbox/DualSense) en acciones semánticas (`Move`, `Look`, `Jump`, `Sprint`, `Interact`) mediante **Enhanced Input**.
- **`Pawn / Character`**: El cuerpo físico en el mundo (cápsula de colisión, componente de movimiento, cámara y componente de malla esquelética).
- **Novedad UE 5.9 — Enhanced Input + UI Routing**: Cuando abres un menú o inventario, el widget activo cambia automáticamente el *Input Mapping Context* (pausa controles de combate, activa navegación de UI) sin código espagueti.

### Pilar C — Pipeline de Animación y UAF (Unreal Animation Framework en UE 5.9)
Esta es una de las interconexiones más elegantes de UE 5.9 y la que más nos interesa para StrataEngine:

```mermaid
flowchart LR
    SK[Skeleton Asset<br/>Jerarquía + Roles] --> SM[Skeletal Mesh<br/>Geometría + Skin Weights]
    SK --> IK[IK Rig<br/>Cadenas + Efectores]
    IK --> RET[IK Retargeter<br/>Transferencia entre Esqueletos]
    RET --> CLIP[Anim Sequences<br/>Clips Retargeteados]
    CLIP --> ABP[Anim Blueprint / UAF Graph<br/>State Machine + Motion Matching + BlendSpaces]
    ABP --> CR[Control Rig Node<br/>Foot-Lock IK + Spring Inertia + Look-At]
    CR --> SMC[SkeletalMeshComponent<br/>Pose Final -> GPU Skinning]
    SM --> SMC
```

- **Clave de UE 5.9 (UAF)**: El motor de animación es un **grafo multi-hilo desacoplado de la UI**. Las máquinas de estados, *BlendSpaces*, *Motion Matching* y *Control Rig* (Foot-Locking, Spring-Damper) corren sobre el mismo grafo de evaluación antes de mandar las matrices finales al renderer.
- **Separación de datos vs. instancia**: Un `SkeletalMesh` y un `AnimBlueprint` son **assets compartidos** en disco; cada personaje en escena tiene solo una **instancia ligera** de estado (tiempo actual, estado activo, parámetros `Speed`/`IsGrounded`). Así puedes tener 50 personajes usando el mismo Anim Construct sin duplicar código ni memoria.

### Pilar D — Render Dependency Graph (RDG) y Sistema de Materiales
- **RDG (Render Graph)**: Cada frame declara pases de renderizado (Shadow Pass → G-Buffer/Forward Lit → Sky/Atmosphere → Translucency/OIT → Ocean → Post-Process/Bloom/Tonemap → UI). El grafo resuelve automáticamente barreras DX12, memoria temporal de render targets y descarta pases que no se usen.
- **Material vs. Material Instance**:
  - Un **Material Maestro** compila el shader HLSL.
  - Una **Material Instance** solo cambia parámetros numéricos y texturas (`Albedo`, `Roughness`, `Opacity`, `IOR`) en microsegundos **sin recompilar shaders**.

### Pilar E — World Partition, Landscape y PCG Framework (UE 5.9)
- **World Partition**: Divide mundos grandes en celdas espaciales que se cargan/descargan dinámicamente según la posición de la cámara/jugador, eliminando la gestión manual de subniveles.
- **PCG (Procedural Content Generation)**: Grafo nodal de reglas que muestrea terreno, splines y volúmenes para instanciar rocas, vegetación y props en tiempo real. En UE 5.9 se conecta directamente con World Partition y reacciona en vivo cuando editas el terreno.

### Pilar F — Arquitectura UI/UX del Editor y Automatización (UE 5.9)
- **Level Editor limpio y enfocado**: Por defecto solo muestra 4 zonas claras (**Viewport central**, **Outliner** arriba-derecha, **Details/Inspector** abajo-derecha, y **Content Drawer** desplegable abajo).
- **Asset Editors dedicados**: Cuando haces doble clic en un Material, un Construct, un Anim Construct o un Rig en el Content Browser, **se abre una pestaña de editor especializada con su propio Viewport de previsualización**, en lugar de llenar la pantalla principal con 18 pestañas abiertas a la vez.
- **Automatización Python + MCP (UE 5.9)**: Todas las acciones del editor pasan por una capa de comandos/subsistemas ejecutable tanto por botones de UI como por scripts/IA (MCP) sin simular clics de ratón.
