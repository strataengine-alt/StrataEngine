#include "Renderer/RenderGraph.hpp"

namespace StrataEngine::Renderer {

bool RenderGraph::Initialize() {
    drawCalls_.reserve(1024);
    return true;
}

void RenderGraph::BeginFrame() noexcept {
    drawCalls_.clear();
}

void RenderGraph::AddDrawCall(const TransformComponent& transform, const MeshComponent& mesh) {
    drawCalls_.push_back(DrawCommand{ transform.GetWorldMatrix(), mesh });
}

void RenderGraph::Execute() noexcept {
    // Render passes consume drawCalls_ here
}

} // namespace StrataEngine::Renderer
