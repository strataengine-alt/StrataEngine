#pragma once

#include <cstdint>

namespace StrataEngine::Renderer {

// Shared CPU/GPU CWBVH (Compressed Wide BVH, 8-wide) memory layout.
// 16-byte aligned for DX12 StructuredBuffer / Vulkan std430 SSBO compatibility.

// Each CWBVH node occupies exactly 80 bytes (5 x float4).
struct alignas(16) GPUCWBVHNode {
    // vec4 0: xyz = quantized origin (p), w = packed exponents (ex, ey, ez) + imask (8 bits each)
    float    px, py, pz;
    uint32_t e_imask;

    // vec4 1: child base index, triangle base index, 8 bytes of child metadata (meta[0..7])
    uint32_t child_base_idx;
    uint32_t tri_base_idx;
    uint32_t meta_0_3;
    uint32_t meta_4_7;

    // vec4 2: quantized X bounds (lo_x[0..7], hi_x[0..7]) packed in uint32
    uint32_t qlox_0_3, qlox_4_7;
    uint32_t qhix_0_3, qhix_4_7;

    // vec4 3: quantized Y bounds
    uint32_t qloy_0_3, qloy_4_7;
    uint32_t qhiy_0_3, qhiy_4_7;

    // vec4 4: quantized Z bounds
    uint32_t qloz_0_3, qloz_4_7;
    uint32_t qhiz_0_3, qhiz_4_7;
};
static_assert(sizeof(GPUCWBVHNode) == 80, "GPUCWBVHNode must be exactly 80 bytes (5 float4s)");

// Compact triangle for fast Moller-Trumbore intersection (48 bytes = 3 x float4).
// Stores v0 and edges (e1 = v1 - v0, e2 = v2 - v0) to avoid per-ray subtractions.
struct alignas(16) GPUTriangle {
    float    v0x, v0y, v0z;
    uint32_t material_id;

    float    e1x, e1y, e1z;
    uint32_t pad0;

    float    e2x, e2y, e2z;
    uint32_t pad1;
};
static_assert(sizeof(GPUTriangle) == 48, "GPUTriangle must be exactly 48 bytes (3 float4s)");

// TLAS instance to share static BLAS geometry in VRAM (64 bytes = 4 x float4).
struct alignas(16) GPUBLASInstance {
    float    inv_transform[12]; // Row-major 3x4 inverse matrix (World -> Object Space)
    uint32_t blas_node_offset;
    uint32_t blas_tri_offset;
    uint32_t material_override;
    uint32_t flags;
};
static_assert(sizeof(GPUBLASInstance) == 64, "GPUBLASInstance must be exactly 64 bytes (4 float4s)");

} // namespace StrataEngine::Renderer
