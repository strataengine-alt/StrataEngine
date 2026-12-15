#pragma once

#include "Core/Types.hpp"

namespace StrataEngine::Gameplay {

class ScriptManager {
public:
    bool Initialize() noexcept { return true; }
    void Update(f32 deltaTime) noexcept { (void)deltaTime; }
};

} // namespace StrataEngine::Gameplay
