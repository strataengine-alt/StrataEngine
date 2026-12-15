#pragma once

#include <imgui.h>
#include <algorithm>
#include <cmath>

namespace StrataEngine::StrataUI {

namespace Detail {
inline ImGuiID& ActiveInputId() noexcept {
    static ImGuiID id = 0;
    return id;
}
inline bool& FocusJustRequested() noexcept {
    static bool req = false;
    return req;
}
inline bool CheckSingleClickToType(ImGuiID id) noexcept {
    if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        const ImVec2 d = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0f);
        if (std::abs(d.x) < 3.0f && std::abs(d.y) < 3.0f) {
            ActiveInputId() = id;
            FocusJustRequested() = true;
            return true;
        }
    }
    return false;
}
} // namespace Detail

// SliderFloat: drag or single-click (or Ctrl+Click) to type an exact value
inline bool SliderFloat(const char* label, float* v, float vMin, float vMax, const char* format = "%.3f", ImGuiSliderFlags flags = 0) {
    const ImGuiID id = ImGui::GetID(label);
    if (Detail::ActiveInputId() == id) {
        if (Detail::FocusJustRequested()) {
            ImGui::SetKeyboardFocusHere();
            Detail::FocusJustRequested() = false;
        }
        const bool changed = ImGui::InputFloat(label, v, 0.0f, 0.0f, format, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (changed) {
            *v = std::clamp(*v, vMin, vMax);
            Detail::ActiveInputId() = 0;
            return true;
        }
        if (ImGui::IsItemDeactivated() || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            *v = std::clamp(*v, vMin, vMax);
            Detail::ActiveInputId() = 0;
        }
        return false;
    }

    const bool changed = ImGui::SliderFloat(label, v, vMin, vMax, format, flags);
    Detail::CheckSingleClickToType(id);
    return changed;
}

// SliderInt: drag or single-click to type an exact integer
inline bool SliderInt(const char* label, int* v, int vMin, int vMax, const char* format = "%d", ImGuiSliderFlags flags = 0) {
    const ImGuiID id = ImGui::GetID(label);
    if (Detail::ActiveInputId() == id) {
        if (Detail::FocusJustRequested()) {
            ImGui::SetKeyboardFocusHere();
            Detail::FocusJustRequested() = false;
        }
        const bool changed = ImGui::InputInt(label, v, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (changed) {
            *v = std::clamp(*v, vMin, vMax);
            Detail::ActiveInputId() = 0;
            return true;
        }
        if (ImGui::IsItemDeactivated() || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            *v = std::clamp(*v, vMin, vMax);
            Detail::ActiveInputId() = 0;
        }
        return false;
    }

    const bool changed = ImGui::SliderInt(label, v, vMin, vMax, format, flags);
    Detail::CheckSingleClickToType(id);
    return changed;
}

// SliderFloat2: drag or single-click to type both components
inline bool SliderFloat2(const char* label, float v[2], float vMin, float vMax, const char* format = "%.3f", ImGuiSliderFlags flags = 0) {
    const ImGuiID id = ImGui::GetID(label);
    if (Detail::ActiveInputId() == id) {
        if (Detail::FocusJustRequested()) {
            ImGui::SetKeyboardFocusHere();
            Detail::FocusJustRequested() = false;
        }
        const bool changed = ImGui::InputFloat2(label, v, format, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (changed) {
            v[0] = std::clamp(v[0], vMin, vMax);
            v[1] = std::clamp(v[1], vMin, vMax);
            Detail::ActiveInputId() = 0;
            return true;
        }
        if (ImGui::IsItemDeactivated() || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            v[0] = std::clamp(v[0], vMin, vMax);
            v[1] = std::clamp(v[1], vMin, vMax);
            Detail::ActiveInputId() = 0;
        }
        return false;
    }

    const bool changed = ImGui::SliderFloat2(label, v, vMin, vMax, format, flags);
    Detail::CheckSingleClickToType(id);
    return changed;
}

// SliderFloat3: drag or single-click to type all 3 components
inline bool SliderFloat3(const char* label, float v[3], float vMin, float vMax, const char* format = "%.3f", ImGuiSliderFlags flags = 0) {
    const ImGuiID id = ImGui::GetID(label);
    if (Detail::ActiveInputId() == id) {
        if (Detail::FocusJustRequested()) {
            ImGui::SetKeyboardFocusHere();
            Detail::FocusJustRequested() = false;
        }
        const bool changed = ImGui::InputFloat3(label, v, format, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (changed) {
            for (int i = 0; i < 3; ++i) v[i] = std::clamp(v[i], vMin, vMax);
            Detail::ActiveInputId() = 0;
            return true;
        }
        if (ImGui::IsItemDeactivated() || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            for (int i = 0; i < 3; ++i) v[i] = std::clamp(v[i], vMin, vMax);
            Detail::ActiveInputId() = 0;
        }
        return false;
    }

    const bool changed = ImGui::SliderFloat3(label, v, vMin, vMax, format, flags);
    Detail::CheckSingleClickToType(id);
    return changed;
}

// SliderFloat4: drag or single-click to type all 4 components
inline bool SliderFloat4(const char* label, float v[4], float vMin, float vMax, const char* format = "%.3f", ImGuiSliderFlags flags = 0) {
    const ImGuiID id = ImGui::GetID(label);
    if (Detail::ActiveInputId() == id) {
        if (Detail::FocusJustRequested()) {
            ImGui::SetKeyboardFocusHere();
            Detail::FocusJustRequested() = false;
        }
        const bool changed = ImGui::InputFloat4(label, v, format, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (changed) {
            for (int i = 0; i < 4; ++i) v[i] = std::clamp(v[i], vMin, vMax);
            Detail::ActiveInputId() = 0;
            return true;
        }
        if (ImGui::IsItemDeactivated() || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            for (int i = 0; i < 4; ++i) v[i] = std::clamp(v[i], vMin, vMax);
            Detail::ActiveInputId() = 0;
        }
        return false;
    }

    const bool changed = ImGui::SliderFloat4(label, v, vMin, vMax, format, flags);
    Detail::CheckSingleClickToType(id);
    return changed;
}

// SliderAngle: drag or single-click to type degrees directly
inline bool SliderAngle(const char* label, float* vRad, float vDegMin = -360.0f, float vDegMax = 360.0f, const char* format = "%.0f deg", ImGuiSliderFlags flags = 0) {
    constexpr float kRadToDeg = 57.2957795f;
    constexpr float kDegToRad = 0.0174532925f;
    float deg = (*vRad) * kRadToDeg;
    if (SliderFloat(label, &deg, vDegMin, vDegMax, format, flags)) {
        *vRad = deg * kDegToRad;
        return true;
    }
    return false;
}

// DragFloat: drag or single-click to type an exact value
inline bool DragFloat(const char* label, float* v, float speed = 0.05f, float vMin = 0.0f, float vMax = 0.0f, const char* format = "%.3f") {
    const ImGuiID id = ImGui::GetID(label);
    if (Detail::ActiveInputId() == id) {
        if (Detail::FocusJustRequested()) {
            ImGui::SetKeyboardFocusHere();
            Detail::FocusJustRequested() = false;
        }
        const bool changed = ImGui::InputFloat(label, v, 0.0f, 0.0f, format, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (changed) {
            if (vMax > vMin) *v = std::clamp(*v, vMin, vMax);
            Detail::ActiveInputId() = 0;
            return true;
        }
        if (ImGui::IsItemDeactivated() || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            if (vMax > vMin) *v = std::clamp(*v, vMin, vMax);
            Detail::ActiveInputId() = 0;
        }
        return false;
    }

    const bool changed = ImGui::DragFloat(label, v, speed, vMin, vMax, format);
    Detail::CheckSingleClickToType(id);
    return changed;
}

} // namespace StrataEngine::StrataUI
