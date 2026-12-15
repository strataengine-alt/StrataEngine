#pragma once

namespace StrataEngine {

class SceneHierarchyPanel {
public:
    void Render() noexcept;
private:
    char searchBuffer_[128] = {};
};

} // namespace StrataEngine
