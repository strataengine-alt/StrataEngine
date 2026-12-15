#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "Occlusion/OcclusionSettings.hpp"

namespace StrataEngine::Renderer {

class IOcclusionSystem {
public:
    virtual ~IOcclusionSystem() = default;

    virtual const char* GetName() const noexcept = 0;
    virtual OcclusionMode GetMode() const noexcept = 0;

    virtual void BeginFrame(
        const entt::registry& registry,
        const Vec3& cameraPos,
        const Mat4& viewProj,
        const OcclusionSettings& settings) noexcept = 0;

    // Devuelve true si el AABB en espacio mundo es visible (no ocluido)
    virtual bool IsVisibleAABB(const Vec3& boxMinWS, const Vec3& boxMaxWS) const noexcept = 0;
};

} // namespace StrataEngine::Renderer
