#pragma once

#include "Core/Types.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <xinput.h>
#pragma comment(lib, "winmm.lib")
#ifdef PlaySound
#undef PlaySound
#endif
#endif

namespace StrataEngine::Core {

struct GamepadState {
    bool connected     = false;
    bool isXInput      = false;
    u32  padIndex      = 0;
    std::string name   = "None";

    // Normalized [-1, 1] sticks after radial deadzone
    f32 leftX          = 0.0f;
    f32 leftY          = 0.0f; // +1 = Up / Forward
    f32 rightX         = 0.0f;
    f32 rightY         = 0.0f; // +1 = Up
    f32 leftTrigger    = 0.0f; // [0, 1]
    f32 rightTrigger   = 0.0f; // [0, 1]

    // Buttons
    bool btnA          = false; // Jump
    bool btnB          = false; // Sprint / Dash
    bool btnX          = false; // Attack
    bool btnY          = false;
    bool btnLB         = false;
    bool btnRB         = false;
    bool btnStart      = false;
    bool dpadUp        = false;
    bool dpadDown      = false;
    bool dpadLeft      = false;
    bool dpadRight     = false;

    // Edge-triggered presses
    bool btnAPressed     = false;
    bool btnXPressed     = false;
    bool btnStartPressed = false;
    bool rtPressed       = false;
};

class GamepadInput {
public:
    static GamepadInput& Get() noexcept {
        static GamepadInput instance;
        return instance;
    }

    const GamepadState& GetState() const noexcept { return state_; }
    bool IsConnected() const noexcept { return state_.connected; }

    void Poll() noexcept {
        const GamepadState prev = state_;
        GamepadState cur{};

#ifdef _WIN32
        EnsureXInputLoaded();

        // 1. Try XInput (Xbox Series / One / 360 controllers)
        if (fnXInputGetState_) {
            for (DWORD i = 0; i < 4; ++i) {
                XINPUT_STATE xs{};
                if (fnXInputGetState_(i, &xs) == ERROR_SUCCESS) {
                    cur.connected = true;
                    cur.isXInput  = true;
                    cur.padIndex  = static_cast<u32>(i);
                    cur.name      = "Xbox Controller (XInput #" + std::to_string(i) + ")";

                    ApplyRadialDeadzone(
                        static_cast<f32>(xs.Gamepad.sThumbLX) / 32767.0f,
                        static_cast<f32>(xs.Gamepad.sThumbLY) / 32767.0f,
                        0.18f, cur.leftX, cur.leftY);
                    ApplyRadialDeadzone(
                        static_cast<f32>(xs.Gamepad.sThumbRX) / 32767.0f,
                        static_cast<f32>(xs.Gamepad.sThumbRY) / 32767.0f,
                        0.18f, cur.rightX, cur.rightY);

                    cur.leftTrigger  = (xs.Gamepad.bLeftTrigger  > 30) ? (static_cast<f32>(xs.Gamepad.bLeftTrigger)  / 255.0f) : 0.0f;
                    cur.rightTrigger = (xs.Gamepad.bRightTrigger > 30) ? (static_cast<f32>(xs.Gamepad.bRightTrigger) / 255.0f) : 0.0f;

                    const WORD b = xs.Gamepad.wButtons;
                    cur.btnA      = (b & XINPUT_GAMEPAD_A) != 0;
                    cur.btnB      = (b & XINPUT_GAMEPAD_B) != 0;
                    cur.btnX      = (b & XINPUT_GAMEPAD_X) != 0;
                    cur.btnY      = (b & XINPUT_GAMEPAD_Y) != 0;
                    cur.btnLB     = (b & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
                    cur.btnRB     = (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0;
                    cur.btnStart  = (b & XINPUT_GAMEPAD_START) != 0;
                    cur.dpadUp    = (b & XINPUT_GAMEPAD_DPAD_UP) != 0;
                    cur.dpadDown  = (b & XINPUT_GAMEPAD_DPAD_DOWN) != 0;
                    cur.dpadLeft  = (b & XINPUT_GAMEPAD_DPAD_LEFT) != 0;
                    cur.dpadRight = (b & XINPUT_GAMEPAD_DPAD_RIGHT) != 0;
                    break;
                }
            }
        }

        // 2. Fallback: WinMM joyGetPosEx for generic USB / Bluetooth / DirectInput controllers
        if (!cur.connected) {
            JOYINFOEX ji{};
            ji.dwSize  = sizeof(JOYINFOEX);
            ji.dwFlags = JOY_RETURNALL;
            for (UINT id = 0; id < 4; ++id) {
                if (joyGetPosEx(id, &ji) == JOYERR_NOERROR) {
                    cur.connected = true;
                    cur.isXInput  = false;
                    cur.padIndex  = id;
                    cur.name      = "Generic Gamepad (USB #" + std::to_string(id) + ")";

                    const f32 lx = (static_cast<f32>(ji.dwXpos) / 32767.5f) - 1.0f;
                    const f32 ly = 1.0f - (static_cast<f32>(ji.dwYpos) / 32767.5f);
                    const f32 rx = (static_cast<f32>(ji.dwZpos) / 32767.5f) - 1.0f;
                    const f32 ry = 1.0f - (static_cast<f32>(ji.dwRpos) / 32767.5f);

                    ApplyRadialDeadzone(lx, ly, 0.20f, cur.leftX, cur.leftY);
                    ApplyRadialDeadzone(rx, ry, 0.20f, cur.rightX, cur.rightY);

                    cur.btnA     = (ji.dwButtons & JOY_BUTTON1) != 0;
                    cur.btnB     = (ji.dwButtons & JOY_BUTTON2) != 0;
                    cur.btnX     = (ji.dwButtons & JOY_BUTTON3) != 0;
                    cur.btnY     = (ji.dwButtons & JOY_BUTTON4) != 0;
                    cur.btnLB    = (ji.dwButtons & JOY_BUTTON5) != 0;
                    cur.btnRB    = (ji.dwButtons & JOY_BUTTON6) != 0;
                    cur.btnStart = (ji.dwButtons & JOY_BUTTON8) != 0 || (ji.dwButtons & JOY_BUTTON10) != 0;
                    break;
                }
            }
        }
#endif

        // D-Pad fallback into Left Stick if stick is idle
        if (cur.connected && std::abs(cur.leftX) < 0.01f && std::abs(cur.leftY) < 0.01f) {
            if (cur.dpadRight) cur.leftX += 1.0f;
            if (cur.dpadLeft)  cur.leftX -= 1.0f;
            if (cur.dpadUp)    cur.leftY += 1.0f;
            if (cur.dpadDown)  cur.leftY -= 1.0f;
        }

        cur.btnAPressed     = cur.btnA     && !prev.btnA;
        cur.btnXPressed     = cur.btnX     && !prev.btnX;
        cur.btnStartPressed = cur.btnStart && !prev.btnStart;
        cur.rtPressed       = (cur.rightTrigger > 0.5f) && (prev.rightTrigger <= 0.5f);

        state_ = std::move(cur);
    }

private:
    static void ApplyRadialDeadzone(f32 x, f32 y, f32 deadzone, f32& outX, f32& outY) noexcept {
        const f32 mag = std::sqrt(x * x + y * y);
        if (mag < deadzone) {
            outX = 0.0f;
            outY = 0.0f;
            return;
        }
        const f32 scaled = std::min(1.0f, (mag - deadzone) / (1.0f - deadzone));
        outX = (x / mag) * scaled;
        outY = (y / mag) * scaled;
    }

#ifdef _WIN32
    using PFN_XInputGetState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
    PFN_XInputGetState fnXInputGetState_ = nullptr;
    bool xinputChecked_ = false;

    void EnsureXInputLoaded() noexcept {
        if (xinputChecked_) return;
        xinputChecked_ = true;
        HMODULE mod = LoadLibraryW(L"xinput1_4.dll");
        if (!mod) mod = LoadLibraryW(L"xinput9_1_0.dll");
        if (!mod) mod = LoadLibraryW(L"xinput1_3.dll");
        if (mod) {
            fnXInputGetState_ = reinterpret_cast<PFN_XInputGetState>(GetProcAddress(mod, "XInputGetState"));
        }
    }
#endif

    GamepadState state_{};
};

} // namespace StrataEngine::Core
