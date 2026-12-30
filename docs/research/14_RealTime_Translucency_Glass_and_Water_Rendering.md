# 14 — Renderizado de Materiales Translúcidos en Tiempo Real (Vidrio, Cristal Esmerilado y Agua AAA)

Investigación de papers académicos (SIGGRAPH, EGSR, I3D, JCGT), arquitecturas AAA (**UE5 Substrate**, **EA Frostbite**, **Google Filament**, **Alan Wake 2**) y auditoría directa del pase translúcido actual de **StrataEngine** (`Shaders/LitPBR.hlsl` + `Renderer/include/Renderer/SceneRenderer.hpp`).

---

## 1. Diagnóstico Real: Por Qué los Translúcidos de StrataEngine Aún No Se Ven AAA

Al auditar las líneas `782–794` de `Shaders/LitPBR.hlsl` y las líneas `1205–1215` de `SceneRenderer.hpp`, encontramos **4 causas técnicas exactas**:

1. **Sin copia de `SceneColor` previa al pase translúcido**:
   - Hoy el pase translúcido solo escribe `float4(premulCol, effAlpha)` sobre el render target mediante *Premultiplied Alpha*.
   - Al no poder leer el fondo opaco (`SceneColorCopy`), es físicamente imposible hacer **refracción por IOR (Ley de Snell)**, **vidrio esmerilado (*Rough Refraction*)** o **dispersión cromática**.
2. **Sin lectura de `SceneDepth` (Reversed-Z) en el pase translúcido**:
   - El pixel shader no conoce la distancia entre la superficie translúcida y el objeto opaco que hay detrás ($\Delta z = \text{depth}_{\text{scene}} - \text{depth}_{\text{surface}}$).
   - Sin $\Delta z$, no se puede aplicar la **Ley de Beer-Lambert** ($e^{-\sigma \cdot \Delta z}$) para oscurecer/teñir el agua según su profundidad ni generar **espuma automática de costa (*Shoreline Foam*)** donde el océano toca el terreno o las rocas.
3. **Difuso y Especular acoplados en el mismo `finalCol`**:
   - En `LitPBR.hlsl:792`, `finalCol` ya contiene `diffuse + directSpec + envSpec`. Al multiplicarlo por `baseAlpha`, un vidrio muy claro (`opacity = 0.08`) pierde contraste en sus reflejos del sol/cielo y en vez de **teñir multiplicativamente** el fondo (como un cristal real), le suma "neblina gris" (efecto plástico).
4. **Sin distinción entre Vidrio Delgado (*Thin-Walled*) y Dieléctrico Sólido**:
   - Una ventana de coche o edificio refleja por sus 2 caras (frontal + interna): la reflectancia efectiva es $R_{\text{thin}} = F + \frac{(1-F)^2 F}{1 - F^2} = \frac{2F}{1+F}$, casi el doble de Fresnel en incidencia normal que una sola cara, con refracción mínima.

---

## 2. Estado del Arte: Papers y Técnicas AAA Investigadas

### Técnica 1 — Separación Física de Reflexión Especular y Transmisión Multiplicativa (Google Filament / Frostbite)
- **Referencia**: *Google Filament Physically Based Rendering Guide (Transmission & Thin-Walled Glass)*; Lagarde & de Rousiers (*Moving Frostbite to PBR*, SIGGRAPH 2014).
- **Física**:
  - La luz que llega al ojo desde un vidrio es:
    $$L_{\text{out}} = \underbrace{F(\theta) \cdot (L_{\text{spec,direct}} + L_{\text{spec,env}})}_{\text{100\% opaco en energía, nunca atenuado por opacity}} + \underbrace{(1 - F(\theta)) \cdot T_{\text{tint}} \cdot L_{\text{background}}}_{\text{Transmisión teñida del fondo}}$$
  - **Impacto visual**: Incluso con `opacity = 0.05`, el parabrisas de un coche conserva reflejos del sol y del cielo 100% nítidos y brillantes, mientras deja ver el interior oscuro y limpio (sin lavado gris).
- **Costo GPU**: **0.0 ms** (solo matemática de shader en `LitPBR.hlsl`).

---

### Técnica 2 — Refracción Screen-Space Física + Dispersión Cromática RGB (Ley de Snell)
- **Referencia**: Sousa (*Generic Refraction Simulation*, GPU Gems 2); UE5 *Substrate Refraction*; Filament *Screen-Space Refraction*.
- **Cómo funciona en DX12**:
  1. Terminado el **Pass 1 (Opacos)** y el **Skybox**, hacemos un `CopyResource` rápido del HDR Render Target (`R11G11B10F`) a una textura **`sceneColorCopy_`** (toma `< 0.08 ms` en DX12).
  2. En el pixel shader translúcido (`blendMode == 2`), calculamos la normal en espacio de vista `N_vs` y desplazamos las coordenadas UV de pantalla:
     $$\Delta \text{uv} = \text{refractOffset}(N_{\text{vs}}, \text{IOR}, \text{thickness})$$
  3. **Dispersión Cromática (opcional para cristales/gemas)**: muestreamos R, G y B con desplazamientos ligeramente distintos ($\text{IOR}_R = \text{IOR} - 0.015$, $\text{IOR}_G = \text{IOR}$, $\text{IOR}_B = \text{IOR} + 0.015$) para producir ese sutil borde prismático de cristal real.
  4. **Protección de bordes**: verificamos la profundidad en `uv + \Delta uv` para evitar que objetos en primer plano "se sangren" dentro del vidrio.
- **Costo GPU**: **~0.15 ms** (1 copia de RT + 1–3 lecturas de textura).

---

### Técnica 3 — Vidrio Esmerilado (*Rough Refraction* por Mipmaps / Kawase Blur)
- **Referencia**: *UE5 Substrate Rough Refraction* (SIGGRAPH 2023); *Google Filament Transmission Roughness*; Walter et al. (*Microfacet Models for Refraction through Rough Surfaces*, EGSR 2007).
- **Problema**: Un vidrio con `Roughness = 0.45` (esmerilado / baño / hielo / plástico traslúcido) no solo distorsiona el fondo, **lo desenfoca progresivamente**.
- **Solución en tiempo real**:
  - Generar una cadena de **4–5 mipmaps filtrados con Dual-Kawase Blur** sobre `sceneColorCopy_` (compute shader de ~0.15 ms) antes del pase translúcido.
  - En `LitPBR.hlsl`, muestrear `gSceneColorCopy.SampleLevel(gLinearClamp, refractedUV, roughness * 4.5f)`.
- **Impacto visual**: Permite crear **vidrio esmerilado, hielo, acrílico mate y agua turbia** fotorrealistas con un solo slider de `Roughness`!

---

### Técnica 4 — Ley de Beer-Lambert (Absorción Volumétrica por Profundidad) + Espuma de Costa
- **Referencia**: *UE5 Substrate Mean Free Path*; Tessendorf / Horvath Ocean Rendering; *Depth-Based Water Absorption*.
- **Ecuación**:
  $$T_{\text{vol}}(d) = e^{-\sigma_a \cdot d}, \qquad d = \text{LinearDepth}(\text{SceneDepth}) - \text{LinearDepth}(\text{PixelDepth})$$
- **Aplicaciones inmediatas en StrataEngine**:
  1. **Océano Matemático (`StrataOceanSystem`)**:
     - Donde $d < 0.4\text{ m}$ (orilla, rocas, cajas flotantes): agua cristalina turquesa + **espuma blanca animada** (`foam = smoothstep(0.45, 0.0, d)`).
     - Donde $d > 4.0\text{ m}$ (mar abierto): absorción exponencial hacia azul marino profundo.
  2. **Subsurface Scattering (SSS) en crestas de olas**: Cuando el sol ilumina desde atrás (`dot(-V, L) > 0`) y la ola es delgada/alta, se añade un brillo verde-esmeralda translúcido en la cresta.
  3. **Vidrio grueso / botellas / gemas**: Tinte físico verde/ámbar más intenso en bordes gruesos que en el centro.

---

### Técnica 5 — Comparativa de OIT (Transparencia Independiente del Orden) en DX12

| Técnica | Ordenamiento | Calidad en Múltiples Capas de Vidrio | Costo VRAM / RTs | Veredicto para StrataEngine |
| :--- | :---: | :---: | :---: | :--- |
| **Back-to-Front Sort + SceneColorCopy** | Por objeto | **Excelente** (permite refracción real + frosted glass + Beer-Lambert) | 1 RT copia | **Ideal para vidrio, autos y agua (Recomendado como modo principal)** |
| **Dual-Source Blending (DSB)** | Por objeto | Muy buena en transmisión teñida, pero **no** soporta MRT ni refracción | 0 RTs extra | Útil solo si no hubiera `SceneColorCopy` |
| **Weighted Blended OIT (WBOIT — McGuire & Bavoil, JCGT 2013)** | Independiente | Regular en vidrio (lava reflejos finos y no refracta) | 2 RTs (FP16 + R8) | Mejor reservarlo para **partículas/humo/foliage** |
| **Moment-Based OIT (MBOIT — Münstermann et al., HPG 2018)** | Independiente | **Excelente** en vidrio superpuesto complejo (ej. *Alan Wake 2*) | 2–3 RTs RGBA16F | Fase futura opcional para escenas arquitectónicas con 10+ capas de vidrio |
| **Stochastic / Hashed Alpha (McGuire & Wyman, I3D 2017)** | Independiente | Buena con TAA, ruidosa con solo FXAA | 0 RTs extra | Útil para vegetación/foliage, no para vidrio liso |

---

## 3. Propuesta Priorizada para StrataEngine (Máximo Salto Visual en Menos Tiempo)

### Tier 1 — Mejora Inmediata de Alto Impacto (100% compatible con DX12 actual, ~1–2 horas)
1. **Desacoplar Reflexión Especular vs. Transmisión en `LitPBR.hlsl`**:
   - Mantener `directSpec + envSpec` con energía física completa según `Fresnel(IOR)` + modelo **Thin-Walled Double-Bounce Fresnel** ($\frac{2F}{1+F}$) para ventanas/parabrisas.
   - Mejorar la reflexión del cielo/horizonte analítico + **GGX Sun Glint** para que el vidrio y el agua tengan brillos nítidos de cámara real.
2. **Pass `SceneColorCopy` + `SceneDepthCopy` en `SceneRenderer.hpp`**:
   - Copiar el buffer opaco (`sceneColorCopy_`) y la profundidad Reversed-Z (`sceneDepthCopy_`) justo antes del **Pass 2 (Translúcidos)**.
   - Enlazar ambas texturas como SRVs (`t4`, `t5`) en `LitPBR.hlsl`.
3. **Refracción Física Screen-Space + Dispersión Cromática + Beer-Lambert en `LitPBR.hlsl`**:
   - Desplazamiento UV por `N_vs` y `IOR` (Ley de Snell) con protección contra sangrado de primer plano.
   - Absorción exponencial **Beer-Lambert** usando `LinearDepth(sceneDepth) - LinearDepth(pixelDepth)`.
   - **Espuma automática de costa (*Shoreline Foam*) + SSS verde-esmeralda** en crestas del **Océano Matemático**.

### Tier 2 — Vidrio Esmerilado Real (*Frosted / Rough Refraction*)
4. **Cadena de Mipmaps Kawase Blur (4 niveles) sobre `sceneColorCopy_`**:
   - Compute shader `Shaders/KawaseDownsample.hlsl` (~0.15 ms) antes del pase translúcido.
   - Muestreo `SampleLevel(..., roughness * 4.0f)` en `LitPBR.hlsl` → vidrio esmerilado y hielo fotorrealistas en tiempo real.

### Tier 3 — Opcional Futuro (Múltiples Capas Complejas)
5. **Moment-Based OIT (MBOIT)** opcional para escenas con 5+ capas de vidrio solapadas + **Cáusticas proyectadas** bajo el agua.

---

## 4. Diagrama del Nuevo Pase Translúcido DX12 Propuesto

```mermaid
flowchart LR
    P1["Pass 1: Opaques + Skybox<br/>(HDR Color + Reversed-Z Depth)"] --> CPY["CopyResource (<0.08 ms)<br/>sceneColorCopy + sceneDepthCopy"]
    CPY --> MIP["Tier 2: 4-Level Kawase Mip Chain<br/>(Para Frosted / Rough Refraction)"]
    MIP --> P2["Pass 2: Translucent & Ocean<br/>1. Snell Refraction + Chromatic<br/>2. Roughness Mip Sample<br/>3. Beer-Lambert Depth Absorption<br/>4. Thin-Walled Fresnel + GGX Spec<br/>5. Ocean Shoreline Foam + SSS"]
    P2 --> POST["Post-Process (Bloom / EV100 / DoF / FXAA)"]
```
