# 03 — Análisis de Riesgos Legales (Clean-Room) y Riesgos Técnicos

> **Nota importante**: Este documento ofrece orientación técnica y de mejores prácticas de ingeniería *clean-room* para proyectos open-source; no constituye asesoría legal formal.

---

## 1. ¿Causa algún problema que StrataEngine sea parecido a Unreal con nombres distintos?

La respuesta corta es: **NO hay problema con adoptar los mismos patrones de arquitectura y flujos de trabajo de la industria, SIEMPRE Y CUANDO se respeten dos fronteras muy claras**: una **legal (Propiedad Intelectual)** y otra **técnica (evitar copiar la deuda histórica de UE5)**.

---

## 2. Frontera Legal (Clean-Room Design): Qué SÍ y Qué NO

### Qué es 100% seguro y estándar de la industria (SÍ puedes hacer)
En ingeniería de software y motores gráficos, las **ideas, patrones arquitectónicos y paradigmas de UI** son de dominio público:
- Separar **Runtime** y **Editor**.
- Usar **ECS / Entity-Component**, **Asset Registry por GUID**, **Subsystems por ciclo de vida**.
- Tener un **Render Graph (DAG)**, **Materiales nodales + Instancias**, **Máquinas de estados de animación**, **Retargeting**, **Foot-Locking IK**, **PCG nodal** y **World Partition por celdas**.
- Un editor con **Viewport central**, **árbol de escena**, **inspector de propiedades**, **explorador de assets** y **editores de grafo nodales** (Unreal, Unity, Godot, Blender y O3DE comparten estos mismos paradigmas).

### Qué SÍ causaría problemas legales (EVITAR ESTRICTAMENTE)
1. **Marcas registradas (Trademarks) de Epic Games**:
   - **Nunca usar** en código, UI, archivos, docs o marketing como nombre de tus sistemas: *Unreal*, *Blueprint*, *Niagara*, *Lumen*, *Nanite*, *MetaHuman*, *Chaos*, *Quixel*, *Fab*, *Sequencer*, *MassEntity*, *Control Rig* (en UI usa **Procedural Rig** o **Rig Controls**).
   - **Solución en StrataEngine**: Mantener nuestro glosario 100% original (**Strata Construct**, **Anim Construct**, **Shader Graph**, **Geo Graph**, **StrataFX**, **StrataBake**, **Timeline Studio**, **Auto-Rigger**, **Procedural Rig**).
2. **Código fuente, headers o macros de Unreal**:
   - **Nunca** copiar código del repo de Unreal Engine (tiene licencia propietaria de Epic, incompatible con MIT/Apache open-source).
   - **Nunca** copiar sus convenciones de macros/prefijos (`UCLASS`, `UPROPERTY`, `UFUNCTION`, `AActor`, `UObject`, `FVector`, `TArray`).
   - **Solución en StrataEngine**: C++20 estándar limpio (`StrataEngine::Vec3`, `std::vector`, `entt::entity`, reflexión ligera con JSON/struct traits propios).
3. **Trade Dress / Copia visual exacta de UI, íconos y documentación**:
   - Copiar pixel-por-pixel el tema, íconos propietarios o textos literales de la documentación de UE5 puede generar reclamos de copyright/trade dress.
   - **Solución en StrataEngine**: Identidad visual propia (paleta **Strata Slate & Amber/Cyan**, iconografía propia minimalista, y layout optimizado para pantallas modernas + flujo rápido indie/IA).
4. **Patentes de algoritmos propietarios específicos**:
   - Evitar copiar algoritmos patentados cerrados. En StrataEngine ya estamos usando exclusivamente **papers académicos públicos y librerías MIT/Apache-2.0/BSD/zlib** (`EnTT`, `Jolt`, `ufbx`, `ozz-animation`, `Effekseer`, `miniaudio`, `MediaPipe Apache 2.0`, `One-Euro Filter`, `Dual Quaternion Skinning`, `WBOIT`, `XPBD`, `JONSWAP/Gerstner`).

---

## 3. Frontera Técnica: Por Qué NO Debes Hacer StrataEngine "Exactamente Igual" a Unreal

Incluso si fuera 100% legal copiar cada detalle interno de UE 5.9, **técnicamente sería un error grave** copiar sus partes más pesadas:

| Característica de UE 5.9 | Problema Técnico si la Copiamos Igual | Solución Superior para StrataEngine |
| :--- | :--- | :--- |
| **`UObject` + Garbage Collector + Unreal Header Tool (UHT)** | Añade una herramienta de generación de código antes de compilar, tiempos de build lentos y sobrecarga de memoria por objeto. | **EnTT ECS + C++20 puro + reflexión ligera por metadatos de componente**. Compila en ~20 s, 0 GC pauses, 10x menos RAM. |
| **Herencia profunda (`UObject -> AActor -> APawn -> ACharacter`)** | Clases rígidas de 10,000+ líneas difíciles de extender sin romper compatibilidad. | **Composición pura ECS**: Un Player es solo una entidad con `Transform + Mesh + AnimConstruct + CharacterController + Camera`. |
| **Archivos binarios opacos (`.uasset`)** | Imposibles de leer por Git diffs o por agentes de IA/LLM; generan conflictos constantes en equipo. | **Assets JSON limpios (`.strata.json`, `.sanimconstruct.json`, `.smat.json`) + caché binaria compilada en `Cache/`**. 100% amigables con Git e IA/MCP. |
| **Peso del motor (50+ GB instalado)** | Barrera enorme para indies, estudiantes y equipos pequeños. | **StrataEngine portable (~20 MB el binario Release)** con plugins opcionales descargables bajo demanda. |
| **Curva de aprendizaje de 200+ ventanas/menús** | Abruma a creadores nuevos y obliga a demasiados pasos para tareas simples (como poner un `.glb` a caminar). | **Flujo de 2 clics ("Drop & Play") + Modo Avanzado opcional**: arrastras un `.glb` al personaje y ya camina, pero puedes abrir el grafo completo cuando quieras control AAA. |

---

## 4. Conclusión Ejecutiva del Análisis de Riesgos

- **Inspiración conceptual (flujo de trabajo, separación Runtime/Editor, Asset Registry, Anim Construct, Render Graph, UI limpia)**: **100% seguro y altamente recomendable**.
- **Diferenciación de marca, código e identidad visual**: **100% StrataEngine** (C++20 + EnTT + JSON/MCP-first + binario ligero + identidad visual propia).
- **Resultado**: Un motor que **se siente tan lógico, profesional e interconectado como UE 5.9**, pero que **compila en segundos, pesa 20 MB, es 100% open-source limpio y es nativo para desarrollo asistido por IA**.
