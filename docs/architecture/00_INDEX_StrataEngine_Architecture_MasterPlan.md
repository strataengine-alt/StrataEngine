# 00 — Plan Maestro de Arquitectura y Reajuste de StrataEngine (Inspiración Clean-Room UE 5.9)

Este directorio contiene la investigación completa de **Unreal Engine 5.9**, la auditoría real del código fuente de **StrataEngine** (`~61,129` líneas de C++20), el análisis de riesgos legales/técnicos *Clean-Room*, el rediseño de la UI/UX y el roadmap ejecutable por fases.

---

## Índice de Documentos

1. **[01_UE59_Architecture_and_Interconnection_Map.md](01_UE59_Architecture_and_Interconnection_Map.md)**  
   Cómo funcionan y se interconectan los 6 pilares de Unreal Engine 5.9 (Core/Subsystems, Asset Registry, Gameplay Framework + Enhanced Input, UAF/Animation Blueprint/Control Rig, RDG/Materials, World Partition/PCG y Editor UI/MCP).
2. **[02_StrataEngine_Current_Audit_and_Gap_Analysis.md](02_StrataEngine_Current_Audit_and_Gap_Analysis.md)**  
   Auditoría cuantitativa real de `E:\StrataEngine`, los 6 acoplamientos críticos detectados (`Editor/` = 42.5% del código), fortalezas actuales y **Tabla Oficial de Equivalencia UE 5.9 → StrataEngine**.
3. **[03_Legal_and_Technical_Risk_Analysis_CleanRoom.md](03_Legal_and_Technical_Risk_Analysis_CleanRoom.md)**  
   Respuesta clara sobre qué sí y qué no genera problemas legales (marcas registradas, macros, trade dress) y por qué **NO** copiar la deuda técnica histórica de UE5 (`UObject`/UHT, `.uasset` opacos, 50 GB de peso).
4. **[04_StrataEngine_Target_Core_Asset_and_Runtime_Architecture.md](04_StrataEngine_Target_Core_Asset_and_Runtime_Architecture.md)**  
   Arquitectura objetivo del Runtime 100% desacoplado del Editor, `StrataSubsystemManager`, `AssetRegistry` por GUID (`.smeta.json`), `InputContextStack` y tabla de reubicación de archivos.
5. **[05_StrataEngine_Animation_Rendering_and_Procedural_Pipelines.md](05_StrataEngine_Animation_Rendering_and_Procedural_Pipelines.md)**  
   Pipeline de Animación multi-personaje (`AnimConstruct` + `ProceduralRig` + DQS/Compute), Render Graph modular + Material Instances + HLSL externo, y Mundos Procedurales (`Terrain + Geo Graph + Ocean + World Partition`).
6. **[06_StrataEngine_Editor_UI_UX_Redesign.md](06_StrataEngine_Editor_UI_UX_Redesign.md)**  
   Rediseño completo de la interfaz: Level Editor limpio (70% Viewport), Mode Switcher, Asset Editors dedicados al hacer doble clic, Content Drawer (`Ctrl+Space`), Drop & Play en 2 clics e identidad visual propia **Strata Design System**.
7. **[07_Refactor_Roadmap_Phased_Execution_Plan.md](07_Refactor_Roadmap_Phased_Execution_Plan.md)**  
   Plan de ejecución en **6 fases incrementales** sin romper lo que ya funciona, con criterios claros de verificación en Release.

---

## Resumen Ejecutivo (1 Minuto)

- **¿Se puede usar una estructura tan lógica e interconectada como UE 5.9 con nombres propios de Strata?**  
  **Sí, 100%**, siempre que sea implementación *clean-room* en C++20/EnTT, sin marcas registradas de Epic, sin macros/código de Unreal y con identidad visual propia.
- **¿Cuál es el mayor problema actual de StrataEngine?**  
  El **42.5% del código (26,000 líneas)** vive dentro de `Editor/`, incluyendo sistemas que deben ser Runtime (GPU Skinning, `AnimConstructRuntime`, `NodeCodeVM`, `MaterialGraphCompiler`), además de la saturación visual de 11+ pestañas simultáneas en el Level Editor.
- **¿Por dónde empezar?**  
  **Fase 1 (UI/UX limpia + Level Editor enfocado)** y **Fase 2 (Asset Registry por GUID + Serialización de `AnimConstruct` y `Ocean`)** dan el mayor salto de calidad inmediato con riesgo casi cero.
