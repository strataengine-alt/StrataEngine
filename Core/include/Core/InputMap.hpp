#pragma once

#include "Core/Input.hpp"
#include "Core/Types.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine {

struct ActionBinding {
    std::vector<Input::KeyCode>       keys;
    std::vector<Input::GamepadButton> gamepadButtons;
};

struct AxisBinding {
    std::vector<Input::KeyCode> positiveKeys;
    std::vector<Input::KeyCode> negativeKeys;
    bool                        useGamepadAxis = false;
    Input::GamepadAxis          gamepadAxis    = Input::GamepadAxis::LeftX;
    f32                         scale          = 1.0f;
};

class InputMap {
public:
    static InputMap& Get() noexcept {
        static InputMap inst;
        return inst;
    }

    InputMap() { ResetDefaults(); }

    void ResetDefaults() {
        actions_.clear();
        axes_.clear();

        actions_["Jump"]     = { { Input::KeyCode::Space }, { Input::GamepadButton::A } };
        actions_["Sprint"]   = { { Input::KeyCode::Shift }, { Input::GamepadButton::LB, Input::GamepadButton::LeftThumb } };
        actions_["Attack"]   = { { Input::KeyCode::MouseLeft, Input::KeyCode::F }, { Input::GamepadButton::X, Input::GamepadButton::RB } };
        actions_["Interact"] = { { Input::KeyCode::E }, { Input::GamepadButton::Y } };
        actions_["Pause"]    = { { Input::KeyCode::Escape }, { Input::GamepadButton::Start } };

        axes_["MoveForward"] = { { Input::KeyCode::W, Input::KeyCode::Up },   { Input::KeyCode::S, Input::KeyCode::Down }, true, Input::GamepadAxis::LeftY,  1.0f };
        axes_["MoveRight"]   = { { Input::KeyCode::D, Input::KeyCode::Right },{ Input::KeyCode::A, Input::KeyCode::Left }, true, Input::GamepadAxis::LeftX,  1.0f };
        axes_["LookX"]       = { {}, {}, true, Input::GamepadAxis::RightX, 1.0f };
        axes_["LookY"]       = { {}, {}, true, Input::GamepadAxis::RightY, 1.0f };
    }

    bool IsActionHeld(const std::string& name, u32 gamepadIdx = 0) const noexcept {
        auto it = actions_.find(name);
        if (it == actions_.end()) return false;
        for (auto k : it->second.keys) {
            if (static_cast<u32>(k) >= 0x100u ? Input::IsMouseButtonHeld(k) : Input::IsKeyHeld(k)) return true;
        }
        for (auto b : it->second.gamepadButtons) {
            if (Input::IsGamepadButtonHeld(b, gamepadIdx)) return true;
        }
        return false;
    }

    bool IsActionPressed(const std::string& name, u32 gamepadIdx = 0) const noexcept {
        auto it = actions_.find(name);
        if (it == actions_.end()) return false;
        for (auto k : it->second.keys) {
            if (static_cast<u32>(k) >= 0x100u ? Input::IsMouseButtonPressed(k) : Input::IsKeyPressed(k)) return true;
        }
        for (auto b : it->second.gamepadButtons) {
            if (Input::IsGamepadButtonPressed(b, gamepadIdx)) return true;
        }
        return false;
    }

    f32 GetAxis(const std::string& name, u32 gamepadIdx = 0) const noexcept {
        auto it = axes_.find(name);
        if (it == axes_.end()) return 0.0f;
        f32 v = 0.0f;
        for (auto k : it->second.positiveKeys) {
            if (Input::IsKeyHeld(k)) { v += 1.0f; break; }
        }
        for (auto k : it->second.negativeKeys) {
            if (Input::IsKeyHeld(k)) { v -= 1.0f; break; }
        }
        if (it->second.useGamepadAxis) {
            f32 gv = Input::GetGamepadAxis(it->second.gamepadAxis, gamepadIdx);
            if (std::abs(gv) > std::abs(v)) v = gv;
        }
        return std::clamp(v * it->second.scale, -1.0f, 1.0f);
    }

    bool SaveToFile(const std::string& path) const {
        nlohmann::json j;
        for (const auto& [name, b] : actions_) {
            nlohmann::json ks = nlohmann::json::array();
            for (auto k : b.keys) ks.push_back(static_cast<u32>(k));
            nlohmann::json gbs = nlohmann::json::array();
            for (auto g : b.gamepadButtons) gbs.push_back(static_cast<u16>(g));
            j["actions"][name] = { {"keys", ks}, {"gamepadButtons", gbs} };
        }
        for (const auto& [name, a] : axes_) {
            nlohmann::json pk = nlohmann::json::array();
            for (auto k : a.positiveKeys) pk.push_back(static_cast<u32>(k));
            nlohmann::json nk = nlohmann::json::array();
            for (auto k : a.negativeKeys) nk.push_back(static_cast<u32>(k));
            j["axes"][name] = {
                {"positiveKeys", pk}, {"negativeKeys", nk},
                {"useGamepadAxis", a.useGamepadAxis},
                {"gamepadAxis", static_cast<u8>(a.gamepadAxis)},
                {"scale", a.scale}
            };
        }
        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << j.dump(2);
        return true;
    }

    bool LoadFromFile(const std::string& path) {
        std::ifstream in(path);
        if (!in.is_open()) return false;
        try {
            nlohmann::json j;
            in >> j;
            if (j.contains("actions") && j["actions"].is_object()) {
                for (auto& [name, val] : j["actions"].items()) {
                    ActionBinding b{};
                    if (val.contains("keys")) for (auto& k : val["keys"]) b.keys.push_back(static_cast<Input::KeyCode>(k.get<u32>()));
                    if (val.contains("gamepadButtons")) for (auto& g : val["gamepadButtons"]) b.gamepadButtons.push_back(static_cast<Input::GamepadButton>(g.get<u16>()));
                    actions_[name] = std::move(b);
                }
            }
            if (j.contains("axes") && j["axes"].is_object()) {
                for (auto& [name, val] : j["axes"].items()) {
                    AxisBinding a{};
                    if (val.contains("positiveKeys")) for (auto& k : val["positiveKeys"]) a.positiveKeys.push_back(static_cast<Input::KeyCode>(k.get<u32>()));
                    if (val.contains("negativeKeys")) for (auto& k : val["negativeKeys"]) a.negativeKeys.push_back(static_cast<Input::KeyCode>(k.get<u32>()));
                    a.useGamepadAxis = val.value("useGamepadAxis", false);
                    a.gamepadAxis    = static_cast<Input::GamepadAxis>(val.value("gamepadAxis", 0u));
                    a.scale          = val.value("scale", 1.0f);
                    axes_[name] = std::move(a);
                }
            }
            return true;
        } catch (...) {
            return false;
        }
    }

private:
    std::unordered_map<std::string, ActionBinding> actions_;
    std::unordered_map<std::string, AxisBinding>   axes_;
};

} // namespace StrataEngine
