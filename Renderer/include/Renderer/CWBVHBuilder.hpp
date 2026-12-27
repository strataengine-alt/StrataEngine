#pragma once

#include "Renderer/GPUBVHTypes.hpp"
#include "Core/Math.hpp"

#include <cstdint>
#include <vector>

namespace StrataEngine::Renderer {

struct CWBVHUploadData {
    std::vector<GPUCWBVHNode>    nodes;
    std::vector<GPUTriangle>     triangles;
    std::vector<GPUBLASInstance> instances;

    bool Empty() const noexcept { return nodes.empty() || triangles.empty(); }
};

class CWBVHBuilder {
public:
    // Builds a CWBVH (8-wide compressed BVH) from raw triangle vertices (3 Vec3s per triangle).
    // Uses TinyBVH (tinybvh::BVH8_CWBVH) when tiny_bvh.h is available, otherwise uses
    // StrataEngine's built-in quantized CWBVH8 builder.
    static CWBVHUploadData BuildFromTriangles(
        const std::vector<Vec3>& rawVertices,
        const std::vector<uint32_t>& materialIds = {}) noexcept;

    // Builds an identity TLAS instance referencing the given BLAS offsets.
    static GPUBLASInstance MakeIdentityInstance(
        uint32_t blasNodeOffset = 0u,
        uint32_t blasTriOffset  = 0u,
        uint32_t materialOverride = 0xFFFFFFFFu,
        uint32_t flags = 0u) noexcept;
};

} // namespace StrataEngine::Renderer
