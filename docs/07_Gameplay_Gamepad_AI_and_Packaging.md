# 7. Gameplay, Gamepad, AI & Standalone `.exe` Packaging

## Camera-Relative Player Controller
Attach `CharacterControllerComponent` to your Player entity:
- **Camera-Relative Movement**: Pressing `W/A/S/D` or moving the **Left Stick** always moves the character relative to the active camera's horizontal forward/right direction.
- **Physics & Collisions**: Supports jumping (with coyote time), solid horizontal slide collisions against all `ColliderComponent` / static `RigidBody` obstacles, and dynamic grounding on procedural terrains.

---

## Xbox & Generic Gamepad Support
StrataEngine automatically detects **Xbox controllers (XInput)** and **generic USB/Bluetooth gamepads (WinMM)** with hot-plug support and radial deadzones (`0.18`):

| Control | Action |
| :--- | :--- |
| **Left Stick / D-Pad** | Move Player (camera-relative) |
| **Right Stick** | Rotate Camera |
| **A** | Jump |
| **X / RT (Right Trigger)** | Attack |
| **B / LB** | Sprint |
| **Start** | Restart (on Game Over screen) |

---

## Enemy AI, Logic Graph & Audio Mixer
- **Enemy AI (`AIAgentComponent`)**: Built-in patrol, chase, attack, health/damage, level progression, and randomized 2D sprite variant pools.
- **Logic Graph**: Visual node-based scripting for gameplay events, triggers, and state logic.
- **Audio Mixer**: XAudio2-powered audio channels with live click-to-type volume sliders.

---

## Packaging a Standalone `.exe` Game
1. Save your scene (`Ctrl+S`) and test it in **Play Mode**.
2. Go to **File → Package Game (.exe)...**.
3. Choose an output folder and game name, then click **Package**.
4. **StrataPackager** bundles `StrataRuntime.exe`, your startup scene, textures, shaders, sprites, character presets, and procedural terrain parameters into a standalone Windows folder ready to run or share.
