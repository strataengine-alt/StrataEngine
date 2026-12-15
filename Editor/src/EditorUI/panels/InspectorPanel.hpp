#pragma once

namespace StrataEngine {

class InspectorPanel {
public:
    void Render() noexcept;
private:
    char filterBuffer_[64] = {};
};

} // namespace StrataEngine
