#include "Renderer/CWBVHBuilder.hpp"
#include "Core/PluginSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#if defined(__has_include)
    #if __has_include("tiny_bvh.h")
        #define STRATA_USE_TINYBVH 1
        #define TINYBVH_IMPLEMENTATION
        #include "tiny_bvh.h"
    #endif
#endif

namespace StrataEngine::Renderer {

namespace {

inline uint8_t FloatExponentByte(float extent) noexcept {
    if (extent <= 1e-12f) return 0u;
    const float step = extent / 255.0f;
    uint32_t bits = 0u;
    std::memcpy(&bits, &step, sizeof(bits));
    uint32_t exp = (bits >> 23u) & 0xFFu;
    if ((bits & 0x007FFFFFu) != 0u && exp < 254u) ++exp;
    return static_cast<uint8_t>(exp);
}

inline float ExpByteToScale(uint8_t expByte) noexcept {
    if (expByte == 0u) return 0.0f;
    uint32_t bits = static_cast<uint32_t>(expByte) << 23u;
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

inline uint8_t QuantizeLo(float v, float origin, float invScale) noexcept {
    if (invScale <= 0.0f) return 0u;
    float q = std::floor((v - origin) * invScale);
    return static_cast<uint8_t>(std::clamp(q, 0.0f, 255.0f));
}

inline uint8_t QuantizeHi(float v, float origin, float invScale) noexcept {
    if (invScale <= 0.0f) return 255u;
    float q = std::ceil((v - origin) * invScale);
    return static_cast<uint8_t>(std::clamp(q, 0.0f, 255.0f));
}

inline void PackByte(uint32_t& lo03, uint32_t& lo47, uint32_t slot, uint8_t val) noexcept {
    if (slot < 4u) lo03 |= (static_cast<uint32_t>(val) << (slot * 8u));
    else           lo47 |= (static_cast<uint32_t>(val) << ((slot - 4u) * 8u));
}

} // namespace

GPUBLASInstance CWBVHBuilder::MakeIdentityInstance(
    uint32_t blasNodeOffset,
    uint32_t blasTriOffset,
    uint32_t materialOverride,
    uint32_t flags) noexcept
{
    GPUBLASInstance inst{};
    inst.inv_transform[0] = 1.0f; inst.inv_transform[5] = 1.0f; inst.inv_transform[10] = 1.0f;
    inst.blas_node_offset  = blasNodeOffset;
    inst.blas_tri_offset   = blasTriOffset;
    inst.material_override = materialOverride;
    inst.flags             = flags;
    return inst;
}

CWBVHUploadData CWBVHBuilder::BuildFromTriangles(
    const std::vector<Vec3>& rawVertices,
    const std::vector<uint32_t>& materialIds) noexcept
{
    CWBVHUploadData out{};
    const uint32_t triCount = static_cast<uint32_t>(rawVertices.size() / 3u);
    if (triCount == 0u) return out;

#if defined(STRATA_USE_TINYBVH)
    if (Core::PluginManager::Get().IsEnabled("tinybvh")) {
    std::vector<tinybvh::bvhvec4> tinyVerts(static_cast<size_t>(triCount) * 3u);
    for (size_t i = 0; i < tinyVerts.size(); ++i) {
        tinyVerts[i] = tinybvh::bvhvec4(rawVertices[i].x, rawVertices[i].y, rawVertices[i].z, 0.0f);
    }

    tinybvh::BVH8_CWBVH bvh;
    bvh.Build(tinyVerts.data(), triCount);

    const size_t nodeCount = (static_cast<size_t>(bvh.usedBlocks) * sizeof(tinybvh::bvhvec4)) / sizeof(GPUCWBVHNode);
    out.nodes.resize(nodeCount);
    if (nodeCount > 0 && bvh.bvh8Data) {
        std::memcpy(out.nodes.data(), bvh.bvh8Data, nodeCount * sizeof(GPUCWBVHNode));
    }

    out.triangles.reserve(triCount);
    const uint32_t* primIndices = bvh.bvh8.bvh.primIdx;
    for (uint32_t i = 0; i < triCount; ++i) {
        const uint32_t origIdx = primIndices ? primIndices[i] : i;
        const Vec3& v0 = rawVertices[static_cast<size_t>(origIdx) * 3u + 0u];
        const Vec3& v1 = rawVertices[static_cast<size_t>(origIdx) * 3u + 1u];
        const Vec3& v2 = rawVertices[static_cast<size_t>(origIdx) * 3u + 2u];

        GPUTriangle tri{};
        tri.v0x = v0.x; tri.v0y = v0.y; tri.v0z = v0.z;
        tri.material_id = (origIdx < materialIds.size()) ? materialIds[origIdx] : 0u;
        tri.e1x = v1.x - v0.x; tri.e1y = v1.y - v0.y; tri.e1z = v1.z - v0.z;
        tri.e2x = v2.x - v0.x; tri.e2y = v2.y - v0.y; tri.e2z = v2.z - v0.z;
        out.triangles.push_back(tri);
    }
        out.instances.push_back(MakeIdentityInstance(0u, 0u));
        return out;
    }
#endif
    // Built-in quantized CWBVH8 builder (packs triangles into 8-wide quantized leaf groups).
    out.triangles.reserve(triCount);
    Vec3 rootMin( std::numeric_limits<float>::max(),  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max());
    Vec3 rootMax(-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max());

    for (uint32_t i = 0; i < triCount; ++i) {
        const Vec3& v0 = rawVertices[static_cast<size_t>(i) * 3u + 0u];
        const Vec3& v1 = rawVertices[static_cast<size_t>(i) * 3u + 1u];
        const Vec3& v2 = rawVertices[static_cast<size_t>(i) * 3u + 2u];

        rootMin.x = std::min({rootMin.x, v0.x, v1.x, v2.x});
        rootMin.y = std::min({rootMin.y, v0.y, v1.y, v2.y});
        rootMin.z = std::min({rootMin.z, v0.z, v1.z, v2.z});
        rootMax.x = std::max({rootMax.x, v0.x, v1.x, v2.x});
        rootMax.y = std::max({rootMax.y, v0.y, v1.y, v2.y});
        rootMax.z = std::max({rootMax.z, v0.z, v1.z, v2.z});

        GPUTriangle tri{};
        tri.v0x = v0.x; tri.v0y = v0.y; tri.v0z = v0.z;
        tri.material_id = (i < materialIds.size()) ? materialIds[i] : 0u;
        tri.e1x = v1.x - v0.x; tri.e1y = v1.y - v0.y; tri.e1z = v1.z - v0.z;
        tri.e2x = v2.x - v0.x; tri.e2y = v2.y - v0.y; tri.e2z = v2.z - v0.z;
        out.triangles.push_back(tri);
    }

    GPUCWBVHNode root{};
    root.px = rootMin.x;
    root.py = rootMin.y;
    root.pz = rootMin.z;

    const uint8_t ex = FloatExponentByte(rootMax.x - rootMin.x);
    const uint8_t ey = FloatExponentByte(rootMax.y - rootMin.y);
    const uint8_t ez = FloatExponentByte(rootMax.z - rootMin.z);
    root.e_imask = static_cast<uint32_t>(ex) |
                  (static_cast<uint32_t>(ey) << 8u) |
                  (static_cast<uint32_t>(ez) << 16u);
    root.child_base_idx = 0u;
    root.tri_base_idx   = 0u;

    const float invSx = (ex > 0u) ? (1.0f / ExpByteToScale(ex)) : 0.0f;
    const float invSy = (ey > 0u) ? (1.0f / ExpByteToScale(ey)) : 0.0f;
    const float invSz = (ez > 0u) ? (1.0f / ExpByteToScale(ez)) : 0.0f;

    // Pack up to 8 leaf slots (up to 3 triangles per slot -> 24 triangles per node).
    const uint32_t slots = std::min(8u, (triCount + 2u) / 3u);
    uint32_t triOffset = 0u;
    for (uint32_t c = 0; c < slots && triOffset < triCount; ++c) {
        const uint32_t count = std::min(3u, triCount - triOffset);
        Vec3 cMin( std::numeric_limits<float>::max(),  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max());
        Vec3 cMax(-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max());
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t ti = triOffset + k;
            const Vec3& v0 = rawVertices[static_cast<size_t>(ti) * 3u + 0u];
            const Vec3& v1 = rawVertices[static_cast<size_t>(ti) * 3u + 1u];
            const Vec3& v2 = rawVertices[static_cast<size_t>(ti) * 3u + 2u];
            cMin.x = std::min({cMin.x, v0.x, v1.x, v2.x});
            cMin.y = std::min({cMin.y, v0.y, v1.y, v2.y});
            cMin.z = std::min({cMin.z, v0.z, v1.z, v2.z});
            cMax.x = std::max({cMax.x, v0.x, v1.x, v2.x});
            cMax.y = std::max({cMax.y, v0.y, v1.y, v2.y});
            cMax.z = std::max({cMax.z, v0.z, v1.z, v2.z});
        }

        // Leaf meta: low 5 bits = tri offset in node, high 3 bits = unary triangle bitmask.
        const uint8_t triMask = static_cast<uint8_t>((1u << count) - 1u);
        const uint8_t meta    = static_cast<uint8_t>((triMask << 5u) | (triOffset & 0x1Fu));
        PackByte(root.meta_0_3, root.meta_4_7, c, meta);

        PackByte(root.qlox_0_3, root.qlox_4_7, c, QuantizeLo(cMin.x, rootMin.x, invSx));
        PackByte(root.qhix_0_3, root.qhix_4_7, c, QuantizeHi(cMax.x, rootMin.x, invSx));
        PackByte(root.qloy_0_3, root.qloy_4_7, c, QuantizeLo(cMin.y, rootMin.y, invSy));
        PackByte(root.qhiy_0_3, root.qhiy_4_7, c, QuantizeHi(cMax.y, rootMin.y, invSy));
        PackByte(root.qloz_0_3, root.qloz_4_7, c, QuantizeLo(cMin.z, rootMin.z, invSz));
        PackByte(root.qhiz_0_3, root.qhiz_4_7, c, QuantizeHi(cMax.z, rootMin.z, invSz));

        triOffset += count;
    }

    out.nodes.push_back(root);

    out.instances.push_back(MakeIdentityInstance(0u, 0u));
    return out;
}

} // namespace StrataEngine::Renderer
