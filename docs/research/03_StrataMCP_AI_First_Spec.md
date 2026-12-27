# 03 — `StrataMCP`: Especificación de Servidor MCP Nativo (AI-First Engine Control)

> **Filosofía central:** Una IA **nunca** debería desperdiciar turnos ni tokens haciendo clic en menús de ImGui, arrastrando sliders con el ratón ni "adivinando" dónde está un botón. Un motor diseñado para la era de agentes IA debe exponer una **API semántica, transaccional, por lotes (*batch*) y verificable** directamente sobre su núcleo C++/ECS/Renderer.

---

## 1. Lecciones de los Mejores Repositorios MCP Open-Source para Motores 3D

| Proyecto Open-Source | Arquitectura | Qué debemos adoptar | Qué errores evitar |
| :--- | :--- | :--- | :--- |
| **`hkr04/cpp-mcp`** / **`Neumann-Labs/mcp-cpp`** / **`cppmcp`** | SDK nativo C++17/20 sobre JSON-RPC 2.0 (`stdio` + HTTP/SSE) con `nlohmann::json` | `StrataEngine` ya usa `nlohmann::json` y C++20: podemos compilar el puente MCP en C++ puro **sin requerir Python ni Node.js** al usuario final. | No bloquear el hilo principal de renderizado DX12 esperando I/O de red (usar cola lock-free hacia el main thread). |
| **`blender-mcp`** (`glonorce/Blender_mcp` y forks) | Socket TCP local + ejecución en lote / modo `--background` headless | Modo dual: **Live Editor Bridge** (el usuario ve los cambios en tiempo real en el viewport) + **Headless CI/Batch** (la IA puede construir/validar escenas sin abrir ventana). | Evitar herramientas de 1 objeto por llamada (crear 50 árboles con 50 llamadas MCP quema tokens y latencia). |
| **`IvanMurzak/GameDev-MCP-Server`** (`Unity-MCP`, `Godot-MCP`) | Host agnóstico + plugin nativo con lectura de consola, capturas de viewport y ejecución de pruebas | Leer errores de compilación/consola (`ConsolePanel`) y capturar el viewport como PNG para que la IA **vea y verifique su propio resultado**. | Evitar depender de comandos de menú UI (`ExecuteMenuItem`) frágiles que cambian cuando cambia la interfaz. |
| **`unreal-mcp`** / **RQL Query Layers** | Puente HTTP/JSON directo a subsistemas + consultas compactas | Consultas filtradas (ej. "dame solo entidades con tag `Enemy` y sus campos `transform, health`") para ahorrar 90% de tokens frente a volcar toda la escena. | No exponer cientos de herramientas diminutas (15–20 herramientas bien compuestas superan ampliamente a 200 micro-herramientas). |

---

## 2. Arquitectura Técnica de `StrataMCP`

```mermaid
flowchart LR
    AI["Agente IA (Antigravity / Claude / Cursor / Codex)"] <-->|"MCP JSON-RPC 2.0 (stdio)"| PROXY["StrataMCP.exe (Proxy ligero C++20)"]
    PROXY <-->|"TCP 127.0.0.1:47712 (JSON-RPC)"| BRIDGE["StrataMcpBridge (hilo IO en StrataEditor)"]
    BRIDGE -->|"Lock-Free Command Queue"| MAIN["Main Thread (Tick seguro antes de DX12 BeginFrame)"]
    MAIN --> ECS["EnTT Registry + SceneCodec"]
    MAIN --> GRAPHS["Shader / Logic / Geo / Rig Graphs"]
    MAIN --> RENDER["Offscreen Capture (DX12 Readback PNG) + StrataBake"]
    MAIN --> UNDO["EditorContext::PushUndoSnapshot (1 paso por batch)"]
```

### Garantías de Ingeniería
1. **Thread-Safety total con DX12 y EnTT**: El servidor socket recibe JSON en un hilo de fondo, encola una `McpTask` con `std::promise<nlohmann::json>`, y el **Main Thread** de `AppBase.cpp` la ejecuta en un punto seguro **antes de `device.BeginFrame()`** (así crear texturas, meshes o capturar renders nunca provoca race conditions ni `0xc0000005` en DX12).
2. **Transaccionalidad (1 Batch = 1 Undo)**: Cada mutación MCP llama una sola vez a `EditorContext::PushUndoSnapshot()` al inicio del lote. Si la IA genera 40 entidades o 15 nodos y al usuario no le gusta, un solo **`Ctrl + Z`** revierte todo el lote limpiamente.
3. **Cero clics de UI**: La IA nunca abre popups `OPENFILENAMEA` ni hace clic en `ImGui::Button`. Todas las rutas, activos y parámetros pasan por JSON explícito y validado.
4. **Auto-Verificación Visual y Funcional**: La IA puede modificar una escena → correr `playtest_run_and_assert` (simular 3 segundos de juego + verificar colisiones/HP/FPS) → llamar `viewport_capture` (recibe la ruta del PNG renderizado desde la cámara deseada) → inspeccionar el resultado visual real.

---

## 3. Catálogo de 18 Herramientas AI-First (Sin Trabajo Redundante)

### A. Inspección y Contexto (Bajo consumo de tokens)
1. **`engine_status_and_schema`**: Devuelve proyecto activo, escena actual, estado Play/Edit, FPS, GPU, lista de componentes disponibles y catálogo de tipos de nodos válidos para `Shader Graph`, `Logic Graph`, `Geo Graph` y `Rig Graph`.
2. **`scene_query`**: Consulta compacta de entidades con filtros (`tag`, `nameContains`, `hasComponents`, `withinRadius: {center, radius}`) y proyección de campos (`fields: ["transform", "material", "collider"]`).
3. **`asset_catalog`**: Lista assets del proyecto activo (`Scenes/`, `Content/`, `Sprites/`) filtrados por tipo (`.glb`, `.fbx`, `.smat.json`, `.sflip.json`, `.srig.json`, `.sgeo.json`, `.png`) con metadatos (resolución, huesos, clips).
4. **`console_read_logs`**: Devuelve las últimas `N` líneas de `ConsolePanel` filtradas por nivel (`Error`, `Warning`, `Info`) para cerrar el ciclo de depuración automáticamente.

### B. Construcción y Edición Masiva de Escenas (Batch)
5. **`entity_batch_mutate`** *(la herramienta más potente)*: En una sola llamada atómica crea, actualiza, re-emparenta, duplica o elimina `N` entidades y sus componentes (`transform`, `mesh`, `material`, `light`, `camera`, `collider`, `rigidBody`, `sprite2d`, `characterController`, `aiAgent`, `skeletalAnimation`), devolviendo el mapa `tempId -> entityId` real.
6. **`asset_import_pipeline`**: Importa `.fbx`/`.glb`/`.gltf`/`.png` sin diálogo Win32, corre optimización (`meshoptimizer`), extrae materiales `.smat.json`, auto-mapea `StrataHumanoid` si tiene esqueleto y opcionalmente instancia el modelo en la escena.
7. **`terrain_and_scatter`**: Genera/actualiza `procedural://terrain?...` (resolución, tamaño, altura, frecuencia, seed, material) y opcionalmente corre PCG scatter en una llamada.
8. **`lighting_and_sky_configure`**: Configura cielo físico, hora del día, sincronización con `DirectionalLight`, niebla atmosférica, HDRI, Exposure, Tone Mapping ACES/AgX y Post-FX en un único objeto JSON.

### C. Autoría Directa de Grafos Visuales (JSON Declarativo)
9. **`shader_graph_build`**: Crea o modifica un material `.smat.json` declarando nodos y conexiones por ID simbólico, lo compila, valida errores HLSL y lo aplica a una lista de entidades.
10. **`logic_graph_build`**: Crea/parchea un `Logic Graph` (nodos, variables, pines, señales), lo compila con `NodeCodeCompiler` a bytecode `StrataGameplayVM` y reporta cualquier error de tipos o pines desconectados al instante.
11. **`geo_graph_build`**: Construye/actualiza un `.sgeo.json` (`MeshGrid`, `SetPositionNoise`, `DistributePointsOnFaces`, `InstanceOnPoints`), lo evalúa y sincroniza las instancias en la escena.
12. **`rig_graph_build`**: Configura un esqueleto `.sskel.json` (auto-map Mixamo/VRM + `chainTag`s) y un `Rig Graph` `.srig.json` (`TwoBoneIK`, `FABRIK`, `AimLookAt`, `FootPlacement`, `SpringBone`).
13. **`sprite2d_and_anim_build`**: Crea/edita flipbooks `.sflip.json` (con hojas por clip, `autoPixelScale`, `pixelPerfect`) y máquinas de estado S2D (`.sanimsrc.json` / `.sanimbp.json` / `.schar2d.json`).

### D. Validación, Visión, Baking y Exportación
14. **`viewport_capture`**: Coloca una cámara temporal (o usa `MainCamera` / cámara del editor), renderiza un frame limpio (con `gameView: true` por defecto) y guarda un PNG offscreen (ej. 1280×720) devolviendo la ruta para inspección visual por la IA.
15. **`playtest_run_and_assert`**: Entra en Play Mode, inyecta una secuencia determinista de inputs (ej. `hold W 1.5s`, `press Space`, `press Attack`), avanza `N` frames y devuelve aserciones estructuradas: posición final del Player, HP, enemigos vivos, errores en consola, FPS mínimo y si cayó fuera del mapa.
16. **`gi_bake_control`**: Lanza **StrataBake** o cambia `strataGiMode` (Cascades / CWBVH), consulta progreso y guarda `.sbake`.
17. **`project_and_scene_io`**: Abre/crea proyectos `.sproject.json`, abre/guarda escenas `.strata.json` y ejecuta `history_undo` / `history_redo`.
18. **`package_export`**: Ejecuta `StrataPackager` (`.exe` Windows) o `StrataWebExporter` (WebGPU) con reporte de archivos generados y tamaño final.

---

## 4. Ejemplo Real: Esquema JSON de `entity_batch_mutate`

```json
{
  "name": "entity_batch_mutate",
  "description": "Create, update, reparent, or delete multiple entities and components in a single transactional Undo step.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "transactionLabel": { "type": "string", "default": "MCP Batch Edit" },
      "operations": {
        "type": "array",
        "items": {
          "type": "object",
          "properties": {
            "op": { "type": "string", "enum": ["create", "update", "delete", "duplicate"] },
            "tempId": { "type": "string" },
            "target": { "type": "string", "description": "Entity ID or exact TagComponent name" },
            "parent": { "type": "string", "description": "Optional parent entity ID or tempId" },
            "components": {
              "type": "object",
              "properties": {
                "tag": { "type": "object" },
                "transform": { "type": "object" },
                "material": { "type": "object" },
                "mesh": { "type": "object" },
                "light": { "type": "object" },
                "camera": { "type": "object" },
                "collider": { "type": "object" },
                "rigidBody": { "type": "object" },
                "sprite2d": { "type": "object" },
                "aiAgent": { "type": "object" }
              }
            }
          },
          "required": ["op"]
        }
      }
    },
    "required": ["operations"]
  }
}
```

### Por qué esto cambia radicalmente la velocidad de trabajo con IA
- **Antes (sin MCP)**: Para construir un nivel con 15 obstáculos, luces, cámara y probarlo, la IA tiene que editar JSON crudo en disco (arriesgándose a romper IDs/rutas), pedir al usuario que recargue la escena, pedirle capturas de pantalla y guiarle por 8 menús.
- **Con `StrataMCP`**: En **3 llamadas** (`terrain_and_scatter` → `entity_batch_mutate` → `viewport_capture` + `playtest_run_and_assert`), la IA construye el nivel en vivo, verifica visualmente el encuadre e iluminación, prueba que el Player no atraviesa paredes ni se hunde en el terreno, y deja todo en **1 paso de Undo** listo para que el humano siga editando.
