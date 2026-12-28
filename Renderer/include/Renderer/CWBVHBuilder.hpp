#pragma once

#include "Renderer/GPUBVHTypes.hpp"
#include "Core/Math.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace StrataEngine::Renderer {

struct CWBVHUploadData {
    std::vector<GPUCWBVHNode>    nodes;
    std::vector<GPUTriangle>     triangles;
    std::vector<GPUBLASInstance> instances;

    bool Empty() const noexcept { return nodes.empty() || triangles.empty(); }
};

// CPU-side CWBVH raycaster (uses tinybvh::BVH8_CWBVH when the tinybvh optional plugin is enabled).
class CWBVHRaycaster {
public:
    CWBVHRaycaster();
    ~CWBVHRaycaster();
    CWBVHRaycaster(const CWBVHRaycaster&) = delete;
    CWBVHRaycaster& operator=(const CWBVHRaycaster&) = delete;

    bool Build(const std::vector<Vec3>& rawVertices) noexcept;
    bool IsReady() const noexcept;
    bool IntersectRay(const Vec3& orig, const Vec3& dir, f32 maxT, f32& outT, uint32_t& outTriIdx) const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class CWBVHBuilder {
public:
    // Builds a CWBVH (8-wide compressed BVH) from raw triangle vertices (3 Vec3s per triangle).
    // Uses TinyBVH (tinybvh::BVH8_CWBVH) when tiny_bvh.h is available and enabled in Plugins Manager,
    // otherwise uses StrataEngine's built-in quantized CWBVH8 builder.
    static CWBVHUploadData BuildFromTriangles(
        const std::vector<Vec3>& rawVertices,
        const std::vector<uint32_t>& materialIds = {}) noexcept;

    // Builds an identity TLAS instance referencing the given BLAS offsets.
    static GPUBLASInstance MakeIdentityInstance(
        uint32_t blasNodeOffset = 0u,
        uint32_t blasTriOffset  = 0u,
        uint32_t materialOverride = 0xFFFFFFFFu,
        uint32_t flags = 0u) noexcept;

    // Builds a dynamic TLAS instance from a 4x4 world matrix (stores its 3x4 affine inverse).
    static GPUBLASInstance MakeInstanceFromTransform(
        const Mat4& worldTransform,
        uint32_t blasNodeOffset = 0u,
        uint32_t blasTriOffset  = 0u,
        uint32_t materialOverride = 0xFFFFFFFFu,
        uint32_t flags = 0u) noexcept;

    // Fast O(N) TLAS refit: updates inverse transforms of moving instances without rebuilding any BLAS.
    static void RefitDynamicTLAS(
        CWBVHUploadData& data,
        const std::vector<Mat4>& worldTransforms) noexcept;
};

} // namespace StrataEngine::Renderer
