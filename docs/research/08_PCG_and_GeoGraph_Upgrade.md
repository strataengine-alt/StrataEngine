# 08 — Investigación: UE5 PCG, Blender Geometry Nodes y Repositorios Open-Source para `Strata Geo+PCG Graph`

> **Objetivo:** Comparar el sistema **PCG (Procedural Content Generation)** de Unreal Engine 5 y **Geometry Nodes** de Blender, identificar las mejores librerías open-source en C++ (licencia comercial permisiva) y proponer la arquitectura exacta para evolucionar `Core/include/Procedural/GeoGraph.hpp` + `Editor/src/EditorUI/panels/GeoGraphPanel.hpp` para trabajar con **objetos reales de la escena, duplicación, splines, CSG y biomas**.

---

## 1. Qué hace el Sistema PCG de Unreal Engine 5 (y su Mapeo 1:1 en StrataEngine)

En UE5, **PCG** opera sobre flujos de **Point Data** (nubes de puntos con atributos: `Position`, `Rotation`, `Scale`, `Bounds`, `Density`, `Seed`, `Tags`) que pasan por nodos de muestreo, filtrado y spawneo en escena:

| Capacidad UE5 PCG | Para qué sirve en producción | Equivalente / Integración en `StrataEngine` |
| :--- | :--- | :--- |
| **1. Surface Sampler** | Genera puntos sobre terrenos o mallas 3D con control de densidad y normal de superficie. | Evolucionar `Distribute Points on Faces` + nuevo **`Terrain Surface Sampler`** usando `SampleSceneGroundHeight(...)`. |
| **2. Spline / Curve Sampler** | Coloca puntos a lo largo de caminos, ríos, vallas, postes o dentro de áreas cerradas (*interior spline*). | Nuevo nodo **`Spline / Curve Sampler`** (Catmull-Rom 3D) para caminos, cercas, cables y ríos. |
| **3. Volume / Bounds Sampler** | Llena una caja/volumen 3D con puntos en rejilla o aleatorios. | Nuevo nodo **`Volume / Grid Sampler`** (3D / 2D). |
| **4. Self-Pruning** | Elimina puntos cuyos bounds/radios se solapan para que árboles o rocas nunca se atraviesen entre sí. | Nuevo nodo **`Self-Pruning (Poisson / Bounds)`** usando radio mínimo o `bounds` del objeto fuente. |
| **5. Difference (Exclusion)** | Resta un conjunto de puntos o volúmenes de otro (ej. **borrar árboles donde pasa un camino o hay edificios**). | Nuevo nodo **`Bounds / Tag Exclusion (Difference)`** leyendo entidades de la escena por `Tag` (ej. `"Road"`, `"Building"`). |
| **6. Density / Noise Filter** | Filtra puntos usando ruido FBM/Voronoi/Perlin para crear parches orgánicos de bosques o flores. | Nuevo nodo **`Density / Noise Filter`** (potenciado con **`FastNoiseLite`**). |
| **7. Slope & Altitude Filter** | Filtra por pendiente (ej. rocas solo en acantilados >30°, pasto solo en zonas planas <25° y altitud media). | Nuevo nodo **`Slope & Altitude Filter`** evaluando normales del terreno/malla. |
| **8. Transform Points (Randomizer)** | Aplica variaciones deterministas por `Seed` de posición, rotación (alinear a normal o Yaw libre) y escala. | Nuevo nodo **`Randomize Transform`** (Pos / Rot / Scale + *Align to Normal*). |
| **9. Static Mesh / Actor Spawner** | Convierte puntos en instancias reales de objetos de la escena con selección ponderada por pesos. | **`Object Info` / `Scene Tag Info`** + **`Instance on Points`** + **`Realize Instances`** (crea entidades hijas limpias en `entt::registry` con 1 Undo). |
| **10. Grammar / Shape Rules & Partitioned Gen** | Genera edificios/vallas/dungeons por reglas modulares y particiona la generación por celdas en mundos abiertos. | Integración futura con **WFC** + celdas 2D de **`WorldPartitionSystem`** (`WorldPartition.hpp`). |

---

## 2. Repositorios Open-Source C++ Recomendados (Licencia Comercial Permisiva)

| Librería | Repositorio GitHub | Licencia | Disponibilidad | Qué aporta a `Geo Graph` + `PCG` | Recomendación |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **FastNoiseLite** | [Auburn/FastNoiseLite](https://github.com/Auburn/FastNoiseLite) | **MIT** ✅ | Single-header (`FastNoiseLite.h`, 0 deps) | Perlin, OpenSimplex2, Cellular/Voronoi, Value, Domain Warp, FBM/Ridged/PingPong en 2D y 3D. Ideal para `Set Position (Noise)`, `Density Filter` y terreno. | **Core Nativo (Integrar YA)** |
| **Manifold (CSG)** | [elalish/manifold](https://github.com/elalish/manifold) | **Apache-2.0** ✅ | **Ya en `vcpkg` (`manifold`)** | Booleanas 3D ultrarrápidas y topológicamente exactas (**Union, Difference, Intersection**), extrusión y *revolve* sin mallas rotas (*watertight*). | **Core Nativo o Plugin Opcional (`geo_csg`)** |
| **Clipper2** | [AngusJohnson/Clipper2](https://github.com/AngusJohnson/Clipper2) | **BSL-1.0** ✅ | **Ya en `vcpkg` (`clipper2`)** | Booleanas y *offsetting* 2D exactos para huellas de edificios, banquetas, caminos y zonas de exclusión de biomas. | **Plugin Opcional / Core ligero** |
| **earcut.hpp** | [mapbox/earcut.hpp](https://github.com/mapbox/earcut.hpp) | **ISC (MIT-like)** ✅ | **Ya en `vcpkg` (`earcut-hpp`)** | Triangulación 2D ultrarrápida header-only para convertir polígonos/splines cerrados en mallas 3D (techos, pisos, plazas, lagos). | **Core Nativo (header-only)** |
| **FastNoise2** | [Auburn/FastNoise2](https://github.com/Auburn/FastNoise2) | **MIT** ✅ | CMake / GitHub | Generador SIMD (SSE/AVX2/NEON) basado en grafo de nodos de ruido para terrenos gigantes. | **Opcional** (cuando `FastNoiseLite` no alcance en mundos enormes) |
| **fast-wfc** | [math-fehr/fast-wfc](https://github.com/math-fehr/fast-wfc) | **MIT** ✅ | C++17 ligero | **Wave Function Collapse (WFC)** para generar niveles, dungeons y ciudades modulares a partir de reglas de adyacencia. | **Plugin Opcional (`pcg_wfc`)** |
| **PCGEx (Referencia)** | [PCGEx/PCGExtendedToolkit](https://github.com/PCGEx/PCGExtendedToolkit) | **MIT** ✅ | Referencia arquitectónica (UE5) | Excelente catálogo de patrones de diseño de nodos PCG (grafos, *Valency* / WFC, clusters, atributos y conectividad). | **Referencia de diseño** |

---

## 3. Arquitectura Propuesta: `Strata Geo+PCG Graph` (Unificado)

Unificar **Blender Geometry Nodes** (mallas + campos) y **UE5 PCG** (puntos + atributos + objetos reales de escena) sobre nuestro `GeoSet` existente en `Core/include/Procedural/GeoGraph.hpp`:

```mermaid
flowchart LR
    subgraph INPUT["1. Entradas de Escena y Primitivas"]
        O1["Object Info<br/>(Entidad real de la escena)"]
        O2["Scene Tag Info<br/>(Grupo por Tag: Road / Building)"]
        O3["Terrain Surface Sampler<br/>/ Spline Sampler / Primitivas"]
    end

    subgraph PCG["2. Flujo PCG de Puntos"]
        P1["Distribute Points"] --> P2["Noise / Slope / Altitude Filter"]
        P2 --> P3["Difference (Exclusion)"]
        P3 --> P4["Self-Pruning (Poisson)"]
        P4 --> P5["Randomize Transform"]
    end

    subgraph GEO["3. Geometría e Instanciación Real"]
        G1["Set Position (FastNoiseLite)<br/>/ CSG Boolean (Manifold)<br/>/ Array Duplicate"]
        G2["Instance on Points<br/>(duplica Object Info)"]
        G3["Realize Instances to Scene<br/>(Entidades hijas + 1 Undo)"]
    end

    O3 --> P1
    O2 --> P3
    O1 --> G2
    P5 --> G2
    G1 --> G2
    G2 --> G3
```

### Plan de ejecución sugerido (en 2 pasos limpios)
1. **Paso 1 — Upgrade completo de `Geo Graph` + `FastNoiseLite` (MIT, 1 header)**:
   - Nodos de escena reales: **`Object Info`**, **`Scene Tag Exclusion (Difference)`**, **`Terrain Surface Sampler`**, **`Spline Sampler`**.
   - Nodos PCG: **`Self-Pruning (Poisson)`**, **`Noise Density Filter`** (`FastNoiseLite`), **`Slope & Altitude Filter`**, **`Randomize Transform`**, **`Array Duplicate (Linear/Radial)`**.
   - **`Instance on Points` → `Realize Instances`**: duplica cualquier objeto real de la escena (con su `MeshComponent`, `MaterialComponent` y `RigidBodyComponent` opcional) bajo un contenedor `GeoGraph_Output` regenerable en vivo y con **1 solo Undo**.
   - Menú categorizado en `GeoGraphPanel.hpp` + actualización de `geo_graph_build` en `StrataMCP`.
2. **Paso 2 (Opcional) — CSG Booleans (`Manifold`) + Polígonos (`earcut.hpp`) + WFC**:
   - Agregar `manifold` y `earcut-hpp` vía `vcpkg.json` para nodos `Mesh Boolean (Union / Difference / Intersect)` y `Fill Curve / Extrude Polygon`.
