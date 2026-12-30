# StrataEngine — Catálogo Multilingüe de Papers "Joyas Ocultas" para Videojuegos

> **Objetivo:** Reunir papers científicos de alto impacto de **Alemania, Francia, Japón, Suiza, China, República Checa, Canadá y EE. UU.** con técnicas brillantes para motores de videojuegos que rara vez se implementan de forma nativa en motores abiertos, evaluando cuáles darían mayor ventaja técnica y visual a **StrataEngine** (`C++20 / DirectX 12 / EnTT / Jolt / ozz-animation / Geo+PCG Graph`).

---

## 1. Rendering, Transparencia e Iluminación (0% Ray Tracing Hardware)

### 1.1 Moment-Based Order-Independent Transparency (MBOIT)
- **Autores / Origen:** Cedrick Münstermann, Stefan Krumpen, Reinhard Klein, Christoph Peters — **Universität Bonn / KIT Karlsruhe (Alemania 🇩🇪)**
- **Conferencia / Año:** *Proc. ACM Computer Graphics and Interactive Techniques (I3D)*, 2018
- **¿Por qué no se ha masificado?** La mayoría de los motores comerciales siguen ordenando mallas translúcidas en CPU (*back-to-front*), lo cual falla cuando hay múltiples vidrios superpuestos (auto con ventanas delanteras/traseras, cabello, humo, follaje). MBOIT usa reconstrucción matemática por momentos (problema de momentos de Hausdorff), que intimida a equipos pequeños aunque en HLSL son ~120 líneas.
- **Qué propone:** Acumula el logaritmo de la transmitancia en un render target aditivo de 4 o 6 momentos en una primera pasada **sin ordenar ningún triángulo**, y reconstruye la profundidad/oclusión exacta de todas las capas transparentes en la pasada de composición.
- **Beneficio para StrataEngine:** Ventanas de autos superpuestas, cabello, partículas de Effekseer y agua cristalina **100% libres de errores de ordenamiento** (reemplazando o complementando nuestro sort actual).
- **Esfuerzo:** **Medio** *(alternativa más rápida y de esfuerzo **Bajo**: **Weighted Blended OIT**, McGuire & Bavoil, JCGT 2013).*

### 1.2 Moment Shadow Mapping (MSM)
- **Autores / Origen:** Christoph Peters, Reinhard Klein — **Universität Bonn (Alemania 🇩🇪)**
- **Conferencia / Año:** *ACM SIGGRAPH I3D*, 2015
- **¿Por qué no se ha masificado?** Los motores AAA suelen depender de PCF pesado (16–64 muestras por píxel) o Ray Traced Shadows. MSM exige 64 bits por texel (`RGBA16_UNORM`) y una pequeña resolución de sistema 3×3 en el pixel shader.
- **Qué propone:** Almacena 4 momentos de potencia de la profundidad $(z, z^2, z^3, z^4)$ en el shadow map, permitiendo **filtrado lineal/anisotrópico por hardware + MSAA + blur gaussiano directo sobre el shadow map** para obtener sombras suaves cinematográficas casi sin *light leaking* y a costo constante $O(1)$.
- **Beneficio para StrataEngine:** Sombras suaves ultra limpias en `SceneRenderer` y `ShadowCache` con **1 sola lectura de textura** en vez de PCF costoso.
- **Esfuerzo:** **Bajo–Medio**.

### 1.3 Screen-Space Bent Cones (Oclusión Direccional y Especular)
- **Autores / Origen:** Oliver Klehm, Tobias Ritschel, Elmar Eisemann, Hans-Peter Seidel — **Max-Planck-Institut für Informatik, Saarbrücken (Alemania 🇩🇪)**
- **Publicación:** *GPU Pro 3 / MPI Informatik*, 2012
- **¿Por qué no se ha masificado?** La mayoría de motores se quedan en SSAO/GTAO escalar (un solo número de oscurecimiento), lo cual apaga los reflejos HDRI de forma plana y poco realista.
- **Qué propone:** A partir del mismo depth buffer de SSAO, estima para cada píxel un **cono direccional desocluido** (*bent normal* + ángulo de apertura) que recorta tanto la luz difusa ambiental como el **cono de reflexión especular HDRI** en ~0.3 ms.
- **Beneficio para StrataEngine:** Reflejos de autos, metales y vidrio en `LitPBR.hlsl` mucho más creíbles en interiores/esquinas (elimina reflejos de cielo filtrándose debajo de un auto o dentro de una cabina) sin Ray Tracing.
- **Esfuerzo:** **Bajo**.

### 1.4 Spherical Fibonacci Point Sets for Illumination Integrals
- **Autores / Origen:** Benjamin Keinert, Matthias Innmann, Michael Sänger, Marc Stamminger — **FAU Erlangen-Nürnberg (Alemania 🇩🇪)**
- **Conferencia / Año:** *Computer Graphics Forum*, 2013
- **¿Por qué no se ha masificado?** Muchos bakers de GI siguen usando muestreo aleatorio o estratificado en latitud-longitud, que acumula rayos en los polos y genera ruido en las sondas.
- **Qué propone:** Distribución determinista casi óptima de $N$ rayos uniformes sobre la esfera en $O(1)$ usando la razón áurea, logrando convergencia mucho más rápida y sin ruido en *light probes*.
- **Beneficio para StrataEngine:** Mejora directa en **StrataBake (DDGI)** con menos rayos por sonda y mayor calidad de iluminación indirecta en menos segundos de bakeo.
- **Esfuerzo:** **Muy Bajo** (~15 líneas de C++/HLSL).

### 1.5 NeLiF / NeLiF+: Neural Lighting Function Generation for Real-Time Indoor Rendering
- **Autores / Origen:** **Zhejiang University — State Key Lab of CAD & CG (China 🇨🇳)**
- **Conferencia / Año:** *SIGGRAPH / SIGGRAPH Asia*, 2023–2024
- **¿Por qué no se ha masificado?** Es tecnología reciente de investigación neuronal; pocos motores independientes han integrado MLPs diminutos en compute shaders.
- **Qué propone:** Comprime funciones de iluminación indirecta compleja en interiores en micro-redes neuronales evaluables en tiempo real en GPU sin requerir hardware RT.
- **Beneficio para StrataEngine:** Futuro módulo opcional de GI neuronal de ultra baja memoria para escenas de interiores complejos y WebGPU/móvil.
- **Esfuerzo:** **Alto**.

---

## 2. Animación, Rigging, Skinning y Física de Personajes

### 2.1 Implicit Skinning & Elastic Implicit Skinning (Cero colapso y contacto real de piel)
- **Autores / Origen:** Rodolphe Vaillant, Loïc Barthe, Gaël Guennebaud, Marie-Paule Cani, Damien Rohmer et al. — **INRIA Bordeaux / LJK Grenoble / IRIT Toulouse (Francia 🇫🇷)**
- **Conferencia / Año:** *ACM SIGGRAPH 2013* & *SIGGRAPH Asia 2014*
- **¿Por qué no se ha masificado?** Los motores comerciales (Unity/Unreal/Godot) se quedaron en **LBS** (Linear Blend Skinning) o **DQS** (Dual Quaternion Skinning), obligando a los artistas a esculpir docenas de *corrective blendshapes* manuales para codos, rodillas y axilas.
- **Qué propone:** Aproxima cada extremidad con un campo implícito volumétrico (HRBF) que se mueve con el esqueleto y se mezcla en tiempo real; tras el skinning inicial, proyecta los vértices a lo largo del gradiente del campo implícito para producir **pliegues de piel naturales, abultamiento muscular y autocontacto sin atravesarse** (brazos vs. torso, muslo vs. pantorrilla) **sin simulación física pesada**.
- **Beneficio para StrataEngine:** Diferenciador brutal para **Strata Auto-Rigger**: cualquier personaje riggeado automáticamente doblaría codos, rodillas y hombros sin aplastarse ni interpenetrarse.
- **Esfuerzo:** **Medio–Alto**.

### 2.2 Skinning with Dual Quaternions (DQS)
- **Autores / Origen:** Ladislav Kavan, Steven Collins, Jiří Žára, Carol O'Sullivan — **Czech Technical University (República Checa 🇨🇿) / Trinity College Dublin**
- **Conferencia / Año:** *ACM SIGGRAPH I3D 2007* / *ACM TOG*
- **¿Por qué no se ha masificado por defecto?** Aunque es conocidísimo en papers, muchísimos motores siguen usando solo LBS por costumbre.
- **Qué propone:** Reemplaza la mezcla lineal de matrices $4\times 4$ por mezcla lineal normalizada de **cuaterniones duales** (transformaciones rígidas exactas), eliminando el famoso efecto *"candy-wrapper"* (colapso de volumen al girar muñecas, hombros y cintura) con un costo computacional mínimo.
- **Beneficio para StrataEngine:** Mejora inmediata en `StrataAutoRigger::EvaluateLinearBlendSkinning` (**toggle `LBS / Dual Quaternion Skinning`**) para que al girar la muñeca o el brazo del dummy el volumen jamás se aplaste.
- **Esfuerzo:** **Muy Bajo** (~50 líneas de C++20).

### 2.3 XPBD: Extended Position Based Dynamics (Tela, Cuerdas, Músculos y Cuerpos Blandos)
- **Autores / Origen:** Miles Macklin, Matthias Müller, Nuttapong Chentanez — **ETH Zürich / NVIDIA Zürich (Suiza 🇨🇭)**
- **Conferencia / Año:** *ACM SIGGRAPH Motion in Games (MIG)*, 2016
- **¿Por qué no se ha masificado en motores indie?** Muchos implementan PBD clásico cuya rigidez cambia según los FPS; XPBD añade el término de *compliance* ($\alpha = 1/k$) con multiplicadores de Lagrange en solo unas líneas más.
- **Qué propone:** Simulación física incondicionalmente estable e **independiente del framerate y número de iteraciones**, con parámetros físicos reales (módulo de Young), válida para **capas, ropa, cabello, cables, cadenas, neumáticos deformables y músculos**.
- **Beneficio para StrataEngine:** Unificar `ClothComponent`, cuerdas/cables y *secondary motion* de personajes bajo un solo solver XPBD rápido y estable en CPU/Compute.
- **Esfuerzo:** **Bajo–Medio**.

### 2.4 Learned Motion Matching
- **Autores / Origen:** Daniel Holden, Oussama Kanoun, Maksym Perepichka, Tiberiu Popa — **Ubisoft La Forge, Montreal (Canadá 🇨🇦)**
- **Conferencia / Año:** *ACM SIGGRAPH*, 2020
- **¿Por qué no se ha masificado?** El Motion Matching clásico requiere cientos de MB de mocap crudo en RAM y búsquedas complejas.
- **Qué propone:** Reemplaza la base de datos gigante y la búsqueda por tres redes neuronales minúsculas (*Stepper, Decompressor, Projector*) que ocupan pocos megabytes y generan locomoción AAA hiper-responsiva.
- **Beneficio para StrataEngine:** Evolución natural de nuestro plugin `MotionMatchingPlugin.hpp` para animar decenas de NPCs con memoria mínima.
- **Esfuerzo:** **Alto**.

### 2.5 Proxy Asset Generation for Cloth Simulation in Games
- **Autores / Origen:** **Tencent Lightspeed Studios (China 🇨🇳)**
- **Conferencia / Año:** *ACM SIGGRAPH*, 2023–2024
- **¿Por qué no se ha masificado?** Normalmente los artistas deben modelar a mano una malla proxy de baja resolución para simular tela en juegos.
- **Qué propone:** Genera automáticamente una malla proxy ligera y limpia a partir de ropa compleja de alta resolución y transfiere la deformación en tiempo real mediante coordenadas baricéntricas.
- **Beneficio para StrataEngine:** Permitiría que cualquier ropa importada (`.fbx`/`.glb`) se simule automáticamente con XPBD en 1 click.
- **Esfuerzo:** **Medio**.

---

## 3. Estilización Japonesa (CEDEC), Geometría y Mundos Procedurales

### 3.1 Trazos Vectoriales y Contornos NPR Invariantes a Distancia (CEDEC / Visual Computing Japón)
- **Autores / Origen:** Estudios AAA japoneses (**Square Enix, Capcom, Arc System Works, Cygames** — **Japón 🇯🇵**)
- **Conferencia:** *CEDEC (Computer Entertainment Developers Conference) / Visual Computing*, 2019–2025
- **¿Por qué no se ha masificado fuera de Japón?** Los motores occidentales (UE/Unity) están optimizados casi exclusivamente para PBR fotorrealista; lograr estética anime/cel-shading nivel *Guilty Gear* o *Zelda* requiere normales suavizadas personalizadas, máscaras de sombra facial (*SDF Face Shadow Maps*) y contornos vectoriales que no se engrosan ni desaparecen con la distancia de cámara.
- **Qué propone:** Combinar **SDF Face Shadow Maps** (sombra facial artística controlada por ángulo de luz sin artefactos de poligonaje), **normal-guided cel shading** y contornos adaptativos por profundidad en pantalla.
- **Beneficio para StrataEngine:** Un modo de material **`Stylized Anime / NPR`** nativo en `LitPBR.hlsl` + `Inspector` — enorme atractivo para desarrolladores indie y creadores VRM (ya tenemos soporte VRM 1.0 nativo!).
- **Esfuerzo:** **Bajo–Medio**.

### 3.2 3D Extended Wave Function Collapse (WFC) para Niveles Modulares
- **Autores / Origen:** Maxim Gumin (open-source) + *Large-Scale WFC* (2023)
- **¿Por qué no se ha masificado en editores 3D?** La mayoría de los motores solo ofrecen *scatter* aleatorio (como PCG básico), no ensamblado arquitectónico con reglas de adyacencia 3D (puertas, pasillos, techos, escaleras que siempre conectan sin errores).
- **Qué propone:** Propagación de restricciones por entropía mínima sobre una grilla 3D de piezas modulares (*sockets*), generando edificios, mazmorras y ciudades infinitas 100% coherentes y navegables.
- **Beneficio para StrataEngine:** Un nuevo nodo **`WFC 3D Solver`** dentro de nuestro **`Geo Graph (Geometry Nodes + PCG)`** que construya edificios y niveles enteros en segundos.
- **Esfuerzo:** **Bajo–Medio**.

---

## 4. Top 5 Recomendado para Implementar Primero en StrataEngine (Mayor Impacto vs. Esfuerzo)

| Prioridad | Paper / Técnica | Origen | Esfuerzo | Impacto Directo en StrataEngine |
| :---: | :--- | :---: | :---: | :--- |
| **1** | **Dual Quaternion Skinning (DQS)** *(Kavan et al.)* | 🇨🇿 | **Muy Bajo** | Elimina el colapso de volumen (*candy-wrapper*) al rotar brazos, muñecas y torso en `StrataAutoRigger` y `Timeline`. |
| **2** | **Weighted Blended OIT / MBOIT** *(McGuire / Peters)* | 🇩🇪 / 🇺🇸 | **Bajo–Medio** | Transparencia perfecta sin errores de ordenamiento en múltiples ventanas de auto, vidrio, cabello y partículas. |
| **3** | **Screen-Space Bent Cones** *(Klehm et al., MPI)* | 🇩🇪 | **Bajo** | Mejora radicalmente reflejos metálicos, pintura automotriz y oclusión ambiental en `LitPBR.hlsl` (~0.3 ms, 0% RT). |
| **4** | **XPBD Unified Cloth / Rope / Secondary Motion** *(Macklin & Müller, ETH Zürich)* | 🇨🇭 | **Bajo–Medio** | Simulación estable independiente de FPS para ropa, capas, cabello, cables y colisiones con personajes riggeados. |
| **5** | **Japanese CEDEC NPR / Anime Shader (SDF Face + Distance-Invariant Outlines)** | 🇯🇵 | **Bajo–Medio** | Convierte a StrataEngine en un motor espectacular también para juegos anime/estilizados y avatares VRM 1.0. |

*(Bonus de muy bajo esfuerzo: **Spherical Fibonacci** 🇩🇪 en `StrataBake` y **3D WFC Node** en `Geo Graph`.)*
