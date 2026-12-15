#include "Core/Input.hpp"

#if STRATA_PLATFORM_WINDOWS
    #include <Windows.h>
    #include <windowsx.h>
    #include <Xinput.h>
#endif
#include <cmath>

namespace StrataEngine {

namespace {
#if STRATA_PLATFORM_WINDOWS
using FnXInputGetState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
FnXInputGetState g_xinputGetState = nullptr;
bool g_xinputLoaded = false;

void EnsureXInputLoaded() noexcept {
    if (g_xinputLoaded) return;
    g_xinputLoaded = true;
    HMODULE mod = LoadLibraryA("xinput1_4.dll");
    if (!mod) mod = LoadLibraryA("xinput9_1_0.dll");
    if (!mod) mod = LoadLibraryA("xinput1_3.dll");
    if (mod) {
        g_xinputGetState = reinterpret_cast<FnXInputGetState>(GetProcAddress(mod, "XInputGetState"));
    }
}

f32 NormalizeStick(SHORT val, SHORT deadzone) noexcept {
    const f32 v = static_cast<f32>(val);
    const f32 dz = static_cast<f32>(deadzone);
    if (std::abs(v) <= dz) return 0.0f;
    const f32 sign = (v >= 0.0f) ? 1.0f : -1.0f;
    return sign * std::min((std::abs(v) - dz) / (32767.0f - dz), 1.0f);
}
#endif
} // namespace

Input::InputState Input::s_state;

void Input::Initialize() {
    s_state = InputState{};
#if STRATA_PLATFORM_WINDOWS
    EnsureXInputLoaded();
#endif
}
void Input::Shutdown()   { s_state = InputState{}; }

void Input::BeginFrame() {
    s_state.previousKeys  = s_state.currentKeys;
    s_state.previousMouse = s_state.currentMouse;
    s_state.mouseWheelDelta = 0.0f;
    s_state.mouseDelta = Vec2::Zero();
    PollGamepads();
}

void Input::EndFrame() {
    s_state.lastMousePosition = s_state.mousePosition;
}

void Input::ResetAll() {
    s_state = InputState{};
}

void Input::ProcessWin32Message(u32 msg, u64 wParam, i64 lParam) {
#if STRATA_PLATFORM_WINDOWS
    switch (msg) {
        case WM_KILLFOCUS:
            s_state.currentKeys.fill(false);
            s_state.currentMouse.fill(false);
            s_state.hasMousePos = false;
            break;

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (wParam < MAX_KEYS) {
                s_state.currentKeys[static_cast<size_t>(wParam)] = true;
            }
            break;

        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (wParam < MAX_KEYS) {
                s_state.currentKeys[static_cast<size_t>(wParam)] = false;
            }
            break;

        case WM_MOUSEMOVE: {
            f32 x = static_cast<f32>(GET_X_LPARAM(static_cast<LPARAM>(lParam)));
            f32 y = static_cast<f32>(GET_Y_LPARAM(static_cast<LPARAM>(lParam)));
            if (s_state.hasMousePos) {
                s_state.mouseDelta.x += x - s_state.mousePosition.x;
                s_state.mouseDelta.y += y - s_state.mousePosition.y;
            }
            s_state.mousePosition = Vec2(x, y);
            s_state.hasMousePos = true;
            break;
        }

        case WM_LBUTTONDOWN: s_state.currentMouse[0] = true;  break;
        case WM_LBUTTONUP:   s_state.currentMouse[0] = false; break;
        case WM_RBUTTONDOWN: s_state.currentMouse[1] = true;  break;
        case WM_RBUTTONUP:   s_state.currentMouse[1] = false; break;
        case WM_MBUTTONDOWN: s_state.currentMouse[2] = true;  break;
        case WM_MBUTTONUP:   s_state.currentMouse[2] = false; break;

        case WM_MOUSEWHEEL: {
            f32 delta = static_cast<f32>(GET_WHEEL_DELTA_WPARAM(static_cast<WPARAM>(wParam))) /
                        static_cast<f32>(WHEEL_DELTA);
            s_state.mouseWheelDelta += delta;
            s_state.mouseWheel += delta;
            break;
        }
        default:
            break;
    }
#else
    (void)msg; (void)wParam; (void)lParam;
#endif
}

bool Input::IsKeyPressed(KeyCode key) {
    u32 idx = static_cast<u32>(key);
    return idx < MAX_KEYS && s_state.currentKeys[idx] && !s_state.previousKeys[idx];
}

bool Input::IsKeyHeld(KeyCode key) {
    u32 idx = static_cast<u32>(key);
    return idx < MAX_KEYS && s_state.currentKeys[idx];
}

bool Input::IsKeyReleased(KeyCode key) {
    u32 idx = static_cast<u32>(key);
    return idx < MAX_KEYS && !s_state.currentKeys[idx] && s_state.previousKeys[idx];
}

bool Input::IsMouseButtonPressed(KeyCode button) {
    u32 idx = static_cast<u32>(button);
    if (idx < 0x100u || (idx - 0x100u) >= MAX_MOUSE_BUTTONS) return false;
    u32 m = idx - 0x100u;
    return s_state.currentMouse[m] && !s_state.previousMouse[m];
}

bool Input::IsMouseButtonHeld(KeyCode button) {
    u32 idx = static_cast<u32>(button);
    if (idx < 0x100u || (idx - 0x100u) >= MAX_MOUSE_BUTTONS) return false;
    return s_state.currentMouse[idx - 0x100u];
}

bool Input::IsMouseButtonReleased(KeyCode button) {
    u32 idx = static_cast<u32>(button);
    if (idx < 0x100u || (idx - 0x100u) >= MAX_MOUSE_BUTTONS) return false;
    u32 m = idx - 0x100u;
    return !s_state.currentMouse[m] && s_state.previousMouse[m];
}

Vec2 Input::GetMousePosition()   { return s_state.mousePosition; }
Vec2 Input::GetMouseDelta()      { return s_state.mouseDelta; }
f32  Input::GetMouseWheel()      { return s_state.mouseWheel; }
f32  Input::GetMouseWheelDelta() { return s_state.mouseWheelDelta; }

void Input::SetMousePosition(i32 x, i32 y) {
#if STRATA_PLATFORM_WINDOWS
    ::SetCursorPos(x, y);
#endif
    s_state.mousePosition = Vec2(static_cast<f32>(x), static_cast<f32>(y));
}

void Input::ShowCursor(bool show) {
#if STRATA_PLATFORM_WINDOWS
    ::ShowCursor(show ? TRUE : FALSE);
#endif
    s_state.cursorVisible = show;
}

void Input::SetCursorLock(bool lock) {
    s_state.cursorLocked = lock;
}

void Input::PollGamepads() {
#if STRATA_PLATFORM_WINDOWS
    EnsureXInputLoaded();
    if (!g_xinputGetState) return;
    for (u32 i = 0; i < MAX_GAMEPADS; ++i) {
        auto& gp = s_state.gamepads[i];
        gp.previousButtons = gp.currentButtons;
        XINPUT_STATE st{};
        if (g_xinputGetState(i, &st) == ERROR_SUCCESS) {
            gp.connected      = true;
            gp.currentButtons = st.Gamepad.wButtons;
            gp.axes[0]        = NormalizeStick(st.Gamepad.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
            gp.axes[1]        = NormalizeStick(st.Gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
            gp.axes[2]        = NormalizeStick(st.Gamepad.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
            gp.axes[3]        = NormalizeStick(st.Gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
            gp.axes[4]        = (st.Gamepad.bLeftTrigger  > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) ? (static_cast<f32>(st.Gamepad.bLeftTrigger)  / 255.0f) : 0.0f;
            gp.axes[5]        = (st.Gamepad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) ? (static_cast<f32>(st.Gamepad.bRightTrigger) / 255.0f) : 0.0f;
        } else {
            gp.connected = false;
            gp.currentButtons = 0;
            for (f32& a : gp.axes) a = 0.0f;
        }
    }
#endif
}

bool Input::IsGamepadConnected(u32 index) {
    return index < MAX_GAMEPADS && s_state.gamepads[index].connected;
}

bool Input::IsGamepadButtonHeld(GamepadButton btn, u32 index) {
    return index < MAX_GAMEPADS && s_state.gamepads[index].connected &&
           ((s_state.gamepads[index].currentButtons & static_cast<u16>(btn)) != 0);
}

bool Input::IsGamepadButtonPressed(GamepadButton btn, u32 index) {
    if (index >= MAX_GAMEPADS || !s_state.gamepads[index].connected) return false;
    const u16 mask = static_cast<u16>(btn);
    return (s_state.gamepads[index].currentButtons & mask) != 0 &&
           (s_state.gamepads[index].previousButtons & mask) == 0;
}

bool Input::IsGamepadButtonReleased(GamepadButton btn, u32 index) {
    if (index >= MAX_GAMEPADS || !s_state.gamepads[index].connected) return false;
    const u16 mask = static_cast<u16>(btn);
    return (s_state.gamepads[index].currentButtons & mask) == 0 &&
           (s_state.gamepads[index].previousButtons & mask) != 0;
}

f32 Input::GetGamepadAxis(GamepadAxis axis, u32 index) {
    if (index >= MAX_GAMEPADS || !s_state.gamepads[index].connected) return 0.0f;
    const u32 a = static_cast<u32>(axis);
    return (a < 6u) ? s_state.gamepads[index].axes[a] : 0.0f;
}

} // namespace StrataEngine
