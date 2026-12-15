#pragma once

#include "Core/ECS.hpp"
#include <vector>

namespace StrataEngine::Renderer {

struct DrawCommand {
    Mat4 worldMatrix;
    MeshComponent mesh;
};

class RenderGraph {
public:
    bool Initialize();
    void BeginFrame() noexcept;
    void AddDrawCall(const TransformComponent& transform, const MeshComponent& mesh);
    void Execute() noexcept;

private:
    std::vector<DrawCommand> drawCalls_;
};

} // namespace StrataEngine::Renderer
