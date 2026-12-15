#pragma once

#include "Core/Types.hpp"
#include <array>

namespace StrataEngine {

class Input {
public:
    enum class KeyCode : u32 {
        None = 0,
        Backspace = 0x08, Tab = 0x09, Enter = 0x0D,
        Shift = 0x10, Ctrl = 0x11, Alt = 0x12,
        Escape = 0x1B, Space = 0x20,
        Left = 0x25, Up = 0x26, Right = 0x27, Down = 0x28,
        Insert = 0x2D, Delete = 0x2E,

        Num0 = 0x30, Num1 = 0x31, Num2 = 0x32, Num3 = 0x33, Num4 = 0x34,
        Num5 = 0x35, Num6 = 0x36, Num7 = 0x37, Num8 = 0x38, Num9 = 0x39,

        A = 0x41, B = 0x42, C = 0x43, D = 0x44, E = 0x45, F = 0x46, G = 0x47,
        H = 0x48, I = 0x49, J = 0x4A, K = 0x4B, L = 0x4C, M = 0x4D, N = 0x4E,
        O = 0x4F, P = 0x50, Q = 0x51, R = 0x52, S = 0x53, T = 0x54, U = 0x55,
        V = 0x56, W = 0x57, X = 0x58, Y = 0x59, Z = 0x5A,

        F1 = 0x70, F2 = 0x71, F3 = 0x72, F4  = 0x73, F5  = 0x74, F6  = 0x75,
        F7 = 0x76, F8 = 0x77, F9 = 0x78, F10 = 0x79, F11 = 0x7A, F12 = 0x7B,

        MouseLeft = 0x100, MouseRight = 0x101, MouseMiddle = 0x102,
    };

    enum class GamepadButton : u16 {
        DPadUp    = 0x0001, DPadDown   = 0x0002, DPadLeft   = 0x0004, DPadRight  = 0x0008,
        Start     = 0x0010, Back       = 0x0020, LeftThumb  = 0x0040, RightThumb = 0x0080,
        LB        = 0x0100, RB         = 0x0200,
        A         = 0x1000, B          = 0x2000, X          = 0x4000, Y          = 0x8000
    };

    enum class GamepadAxis : u8 {
        LeftX = 0, LeftY = 1, RightX = 2, RightY = 3, LeftTrigger = 4, RightTrigger = 5
    };

    static void Initialize();
    static void Shutdown();

    static void BeginFrame();
    static void EndFrame();
    static void ResetAll();

    static void ProcessWin32Message(u32 msg, u64 wParam, i64 lParam);

    static bool IsKeyPressed(KeyCode key);
    static bool IsKeyHeld(KeyCode key);
    static bool IsKeyReleased(KeyCode key);

    static bool IsMouseButtonPressed(KeyCode button);
    static bool IsMouseButtonHeld(KeyCode button);
    static bool IsMouseButtonReleased(KeyCode button);

    static Vec2 GetMousePosition();
    static Vec2 GetMouseDelta();
    static f32 GetMouseWheel();
    static f32 GetMouseWheelDelta();

    static void SetMousePosition(i32 x, i32 y);
    static void ShowCursor(bool show);
    static void SetCursorLock(bool lock);

    // XInput Gamepad API (up to 4 controllers, zero extra link dependencies)
    static void PollGamepads();
    static bool IsGamepadConnected(u32 index = 0);
    static bool IsGamepadButtonHeld(GamepadButton btn, u32 index = 0);
    static bool IsGamepadButtonPressed(GamepadButton btn, u32 index = 0);
    static bool IsGamepadButtonReleased(GamepadButton btn, u32 index = 0);
    static f32  GetGamepadAxis(GamepadAxis axis, u32 index = 0);

private:
    static constexpr u32 MAX_KEYS = 256;
    static constexpr u32 MAX_MOUSE_BUTTONS = 8;
    static constexpr u32 MAX_GAMEPADS = 4;

    struct GamepadState {
        bool connected = false;
        u16  currentButtons = 0;
        u16  previousButtons = 0;
        f32  axes[6] = {};
    };

    struct InputState {
        std::array<bool, MAX_KEYS> currentKeys{};
        std::array<bool, MAX_KEYS> previousKeys{};
        std::array<bool, MAX_MOUSE_BUTTONS> currentMouse{};
        std::array<bool, MAX_MOUSE_BUTTONS> previousMouse{};
        std::array<GamepadState, MAX_GAMEPADS> gamepads{};

        Vec2 mousePosition{};
        Vec2 mouseDelta{};
        Vec2 lastMousePosition{};
        bool hasMousePos = false;
        f32 mouseWheel = 0.0f;
        f32 mouseWheelDelta = 0.0f;
        bool cursorLocked = false;
        bool cursorVisible = true;
    };

    static InputState s_state;
};

} // namespace StrataEngine
