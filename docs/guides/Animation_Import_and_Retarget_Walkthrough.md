# Guía Visual Verificada: Importar, Retargetear y Crear Animaciones en StrataEngine

Este documento registra una **prueba real end-to-end ejecutada directamente en `StrataEditor.exe`** utilizando tu archivo **`caminar.glb`** sobre el personaje **`crush_dummy_UE4_skinned.fbx` (`cd_body_LOD0`)**, incluyendo los bugs reales encontrados durante la prueba, sus correcciones y capturas reales de cada paso.

---

## 1. Diagnóstico Real: Por Qué No Funcionaba Antes (y Qué se Corrigió)

Al auditar `caminar.glb` y ejecutar el pipeline completo en vivo se detectaron y corrigieron **3 bugs reales**:

1. **Huesos en español dentro de `caminar.glb`**:
   - Al inspeccionar el chunk JSON de `caminar.glb`, sus 54 nodos tenían nombres en español (`cadera`, `columna`, `columna2`, `pecho`, `cuello`, `cabeza`, `clavicula.L`, `brazo.L`, `antebrazo.L`, `mano.L`, `muslo.L`, `pierna.L`, `pie.L`, `dedos_pie.L` y `.R`).
   - `StrataRetargeter::GuessHumanoidRole()` solo reconocía nombres en inglés, devolviendo **0 huesos mapeados**.
   - **Fix aplicado** (`Assets/include/Assets/StrataRetargeter.hpp`): Mapeo multilingüe completo (Español + Inglés + Blender/Rigify + Mixamo + UE4/UE5 + VRM) con filtro de dedos para que nunca roben el rol de la mano/brazo.
   - **Resultado verificado en `Walking.sanim.json`**: **`20 / 21` huesos con rotación real**, `1.41 s`, `30 FPS`.
2. **Desplazamiento/teletransporte de `Hips` al reproducir en `AnimationRuntimeSystem`**:
   - `EvaluateToLocalBoneArrays()` sobrescribía las posiciones absolutas del clip sobre el personaje destino.
   - **Fix aplicado** (`Core/include/Animation/StrataAnimConstruct.hpp`): Se preservan las longitudes exactas de los huesos del personaje destino y en `Hips` se aplica únicamente el delta relativo (`posB - pos0`), manteniendo siempre al personaje en su sitio.
3. **Auto-enlace inmediato al importar desde `Timeline`**:
   - Al importar un `.glb`/`.fbx`/`.bvh` desde `Timeline` sin controles `RigCtrl_*` activos, el clip se guardaba pero no se conectaba al personaje seleccionado.
   - **Fix aplicado** (`Editor/src/EditorUI/panels/TimelinePanel.cpp`): Ahora conecta automáticamente `AnimConstructComponent` al personaje seleccionado y comienza a reproducir de inmediato.

---

## 2. Prueba Real Paso a Paso (Con Capturas en Vivo)

### Paso 1 — Abrir el Proyecto en `StrataEditor.exe`
Al abrir `Bin/StrataEditor.exe`, haz clic en tu proyecto **`StrataMiniGame`** en el Project Launcher.

![Paso 1 - Project Launcher](images/01_project_launcher.png)

---

### Paso 2 — Escena Nueva Limpia con el Personaje Listo (A-Pose)
En una **escena nueva vacía** (`File → New Scene`), importa únicamente el personaje **`crush_dummy_UE4_skinned` (`cd_body_LOD0`)**:
1. Selecciona el personaje en el Viewport o en **Scene Tree**.
2. En el **Inspector** (derecha) → **`+ Add Component`** → **`Anim Construct (GLB / FBX / BVH / State Machine)`**.

![Paso 2 - Personaje listo en A-Pose](images/02_character_ready.png)

---

### Paso 3 — Importar y Retargetear `caminar.glb` (Frame A de la caminata)
En el componente **`Anim Construct`** del Inspector (o desde el panel **`Timeline`**):
- Haz clic en **`Quick Pick Anim (Content/)...`** → elige **`caminar.glb`** (o clic en **`Assign / Import Anim (.glb/.fbx/.bvh/.sanim)`** y selecciona `caminar.glb`).
- StrataEngine automáticamente:
  - Mapea los **20 huesos en español** al esqueleto `StrataHumanoid`,
  - Aplica el filtro anti-jitter **One-Euro**,
  - Guarda el clip listo en `Content/Projects/StrataMiniGame/Animations/Walking.sanim.json`,
  - Ejecuta Dual Quaternion Skinning + **Foot-Lock IK** + **Spring Inertia** en tiempo real en el Viewport.

Observa al personaje en la escena nueva limpia ya en plena zancada (brazos y piernas articulados con `caminar.glb`):

![Paso 3 - caminar.glb retargeteado Frame A](images/03_caminar_glb_walk_frameA.png)

---

### Paso 4 — Verificación de Movimiento Continuo (Frame B, +0.5 s después)
Medio segundo después, el ciclo de caminata avanza a la fase opuesta de la zancada a **60 FPS** estables:

![Paso 4 - caminar.glb retargeteado Frame B](images/04_caminar_glb_walk_frameB.png)

### Resultado Técnico Verificado de `Walking.sanim.json`
- **Archivo generado**: `E:/StrataEngine/Content/Projects/StrataMiniGame/Animations/Walking.sanim.json`
- **Duración**: `1.41 s` a `30.0 FPS`
- **Tracks generados**: `21` tracks (`20` huesos con rotación animada real):
  `Hips`, `Spine`, `Neck`, `Head`, `LeftShoulder`, `LeftUpperArm`, `LeftLowerArm`, `LeftHand`, `RightShoulder`, `RightUpperArm`, `RightLowerArm`, `RightHand`, `LeftUpperLeg`, `LeftLowerLeg`, `LeftFoot`, `LeftToes`, `RightUpperLeg`, `RightLowerLeg`, `RightFoot`, `RightToes`.

---

## 3. Cómo Crear una Animación Propia desde Cero (Sin Importar Archivo)

1. Selecciona tu personaje → clic en **`Rig & Paint`** (barra superior) → **`1. Auto-Detect (13 Pins)`** → **`3. Generate Rig & Auto-Weights (GVB)`** → **`4. Bind & Spawn Control Circles (W/E/R)`**.
2. Abre la pestaña **`Timeline`** abajo.
3. En `Time = 0.00 s`, posa los aros de control en el Viewport con **`W` / `E` / `R`** y haz clic en **`Key All Bones`**.
4. Mueve el slider `Time (s)` a `0.50 s`, cambia la pose del personaje y vuelve a hacer clic en **`Key All Bones`**.
5. Cambia a la pestaña **`Graph Editor (Timing & Spacing)`** para arrastrar las tangentes Bézier (`Auto-Smooth`, `Flat (Ease)`, `Linear`, `Stepped`).
6. Presiona **`Play`** y guarda con **`Save .sanim.json`** (o exporta a Blender/Unreal con **`Export .glb`** / **`Export .fbx`**).

---

## 4. Cómo Combinar Varias Animaciones en `Anim Construct` (Idle → Walk → Run → Jump)

1. Clic en **`Anim Studio`** en la barra superior → pestaña **`Anim Construct (.sanimconstruct.json)`**.
2. Haz clic en el nodo **`Walk`** → clic en **`Import .glb/.fbx/.bvh -> State`** (o **`Assign .sanim.json Clip`** → `Walking.sanim.json`).
3. Repite para **`Idle`**, **`Run`** y **`Jump`**.
4. Haz clic en **`Save .sanimconstruct.json`** y conéctalo en el Inspector de tu personaje (`Quick Pick Anim Construct...`).
5. Al presionar **`Play`**, moverte con **`WASD` / `Gamepad`** cambiará automáticamente entre `Idle`, `Walk`, `Run` y `Jump` con cross-fade suave.
