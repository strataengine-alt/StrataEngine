#pragma once

#include "Core/Types.hpp"

namespace StrataEngine {

class ProfilerPanel {
public:
    void Render() noexcept;

private:
    static constexpr int kHistorySize = 120;
    f32 frameTimeHistory_[kHistorySize] = {};
    int historyOffset_ = 0;
};

} // namespace StrataEngine
