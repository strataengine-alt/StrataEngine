// =============================================================================
// StrataEngine - CWBVH (Compressed Wide BVH) Compute Shader Traversal (HLSL)
// Shared acceleration structure for Real-Time GI & Software Path Tracing
// Compatible with DX12 (DXIL) and Vulkan (SPIR-V via DXC) on 4GB-6GB GPUs.
// =============================================================================

struct GPUTriangle {
    float3 v0;
    uint   material_id;
    float3 e1;
    uint   pad0;
    float3 e2;
    uint   pad1;
};

struct GPUBLASInstance {
    float4 invRow0;
    float4 invRow1;
    float4 invRow2;
    uint   blas_node_offset;
    uint   blas_tri_offset;
    uint   material_override;
    uint   flags;
};

StructuredBuffer<float4>          g_CWBVHNodes  : register(t0); // 5 float4 per CWBVH node (80 bytes)
StructuredBuffer<GPUTriangle>     g_Triangles   : register(t1); // 48 bytes per triangle
StructuredBuffer<GPUBLASInstance> g_Instances   : register(t2); // 64 bytes per TLAS instance

RWTexture2D<float4>               g_OutRadiance : register(u0);

cbuffer CWBVHTraceParams : register(b0) {
    float3 g_CameraPos;
    uint   g_InstanceCount;
    float3 g_CameraForward;
    uint   g_FrameIndex;
    float3 g_CameraRight;
    float  g_TanHalfFov;
    float3 g_CameraUp;
    float  g_Aspect;
};

struct Ray {
    float3 origin;
    float3 dir;
    float3 invDir;
    float  tMax;
};

struct HitInfo {
    float  t;
    float2 uv;
    uint   triIdx;
    uint   matId;
    bool   hit;
};

float3 SafeInvDir(float3 d) {
    return float3(
        rcp(abs(d.x) < 1e-7f ? (d.x < 0.0f ? -1e-7f : 1e-7f) : d.x),
        rcp(abs(d.y) < 1e-7f ? (d.y < 0.0f ? -1e-7f : 1e-7f) : d.y),
        rcp(abs(d.z) < 1e-7f ? (d.z < 0.0f ? -1e-7f : 1e-7f) : d.z)
    );
}

float UnpackByte(uint packed, uint byteIdx) {
    return (float)((packed >> (byteIdx * 8u)) & 0xFFu);
}

bool IntersectTriangle(Ray ray, uint triIdx, uint matOverride, inout HitInfo hit) {
    GPUTriangle tri = g_Triangles[triIdx];
    float3 h = cross(ray.dir, tri.e2);
    float a = dot(tri.e1, h);
    if (abs(a) < 1e-7f) return false;

    float f = rcp(a);
    float3 s = ray.origin - tri.v0;
    float u = f * dot(s, h);
    if (u < 0.0f || u > 1.0f) return false;

    float3 q = cross(s, tri.e1);
    float v = f * dot(ray.dir, q);
    if (v < 0.0f || u + v > 1.0f) return false;

    float t = f * dot(tri.e2, q);
    if (t > 1e-4f && t < hit.t) {
        hit.t      = t;
        hit.uv     = float2(u, v);
        hit.triIdx = triIdx;
        hit.matId  = (matOverride != 0xFFFFFFFFu) ? matOverride : tri.material_id;
        hit.hit    = true;
        return true;
    }
    return false;
}

void TraceBLAS(Ray ray, uint nodeOffset, uint triOffset, uint matOverride, inout HitInfo hit) {
    uint2 stack[24];
    int stackPtr = 0;

    uint2 nodeGroup = uint2(nodeOffset, 0x80000000u);

    [loop]
    while (true) {
        if (nodeGroup.y > 0x00FFFFFFu) {
            uint hits = nodeGroup.y;
            uint imask = hits;
            uint childBitIndex = firstbithigh(hits);
            uint childNodeBaseIndex = nodeGroup.x;

            nodeGroup.y ^= (1u << childBitIndex);

            if (nodeGroup.y > 0x00FFFFFFu && stackPtr < 24) {
                stack[stackPtr++] = nodeGroup;
            }

            uint slotIndex = (childBitIndex == 31u)
                ? nodeOffset
                : (childNodeBaseIndex + countbits(imask & ((1u << childBitIndex) - 1u)));
            uint offset = slotIndex * 5u;

            float4 n0 = g_CWBVHNodes[offset + 0u];
            float4 n1 = g_CWBVHNodes[offset + 1u];
            float4 n2 = g_CWBVHNodes[offset + 2u];
            float4 n3 = g_CWBVHNodes[offset + 3u];
            float4 n4 = g_CWBVHNodes[offset + 4u];

            float3 p = n0.xyz;
            uint e_imask = asuint(n0.w);

            float3 e = float3(
                asfloat((e_imask & 0x000000FFu) << 23u),
                asfloat((e_imask & 0x0000FF00u) << 15u),
                asfloat((e_imask & 0x00FF0000u) << 7u)
            );

            uint childBase = nodeOffset + asuint(n1.x);
            uint triBase   = triOffset  + asuint(n1.y);
            uint meta03    = asuint(n1.z);
            uint meta47    = asuint(n1.w);

            uint hitmask = 0u;
            float3 adjustedOrigin = (p - ray.origin) * ray.invDir;
            float3 scaledInvDir   = e * ray.invDir;

            [unroll]
            for (uint c = 0u; c < 8u; ++c) {
                uint meta = (c < 4u)
                    ? ((meta03 >> (c * 8u)) & 0xFFu)
                    : ((meta47 >> ((c - 4u) * 8u)) & 0xFFu);
                if (meta == 0u) continue;

                uint b = c & 3u;
                float3 qlo = float3(
                    UnpackByte(asuint(c < 4u ? n2.x : n2.y), b),
                    UnpackByte(asuint(c < 4u ? n3.x : n3.y), b),
                    UnpackByte(asuint(c < 4u ? n4.x : n4.y), b)
                );
                float3 qhi = float3(
                    UnpackByte(asuint(c < 4u ? n2.z : n2.w), b),
                    UnpackByte(asuint(c < 4u ? n3.z : n3.w), b),
                    UnpackByte(asuint(c < 4u ? n4.z : n4.w), b)
                );

                float3 t0 = adjustedOrigin + qlo * scaledInvDir;
                float3 t1 = adjustedOrigin + qhi * scaledInvDir;

                float3 tmin3 = min(t0, t1);
                float3 tmax3 = max(t0, t1);

                float tmin = max(max(tmin3.x, tmin3.y), max(tmin3.z, 0.0f));
                float tmax = min(min(tmax3.x, tmax3.y), min(tmax3.z, hit.t));

                if (tmin <= tmax) {
                    if ((meta & 0x1Fu) >= 24u) {
                        hitmask |= (1u << (24u + c));
                    } else {
                        hitmask |= ((meta & 0xE0u) >> 5u) << (meta & 0x1Fu);
                    }
                }
            }

            nodeGroup = uint2(childBase, hitmask & 0xFF000000u);
            uint triGroup = hitmask & 0x00FFFFFFu;

            [loop]
            while (triGroup != 0u) {
                uint triBit = firstbitlow(triGroup);
                triGroup ^= (1u << triBit);
                IntersectTriangle(ray, triBase + triBit, matOverride, hit);
            }
        } else {
            if (stackPtr == 0) break;
            nodeGroup = stack[--stackPtr];
        }
    }
}

HitInfo TraceTLAS(Ray worldRay) {
    HitInfo hit;
    hit.t      = worldRay.tMax;
    hit.uv     = float2(0.0f, 0.0f);
    hit.triIdx = 0u;
    hit.matId  = 0u;
    hit.hit    = false;

    for (uint i = 0u; i < g_InstanceCount; ++i) {
        GPUBLASInstance inst = g_Instances[i];
        Ray objRay;
        objRay.origin = float3(
            dot(inst.invRow0, float4(worldRay.origin, 1.0f)),
            dot(inst.invRow1, float4(worldRay.origin, 1.0f)),
            dot(inst.invRow2, float4(worldRay.origin, 1.0f))
        );
        objRay.dir = float3(
            dot(inst.invRow0.xyz, worldRay.dir),
            dot(inst.invRow1.xyz, worldRay.dir),
            dot(inst.invRow2.xyz, worldRay.dir)
        );
        objRay.invDir = SafeInvDir(objRay.dir);
        objRay.tMax   = hit.t;

        TraceBLAS(objRay, inst.blas_node_offset, inst.blas_tri_offset, inst.material_override, hit);
    }

    return hit;
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID) {
    uint width, height;
    g_OutRadiance.GetDimensions(width, height);
    if (dtid.x >= width || dtid.y >= height) return;

    float2 ndc = (float2(dtid.xy) + 0.5f) / float2(width, height) * 2.0f - 1.0f;
    ndc.y = -ndc.y;

    Ray ray;
    ray.origin = g_CameraPos;
    ray.dir    = normalize(g_CameraForward + g_CameraRight * (ndc.x * g_Aspect * g_TanHalfFov) + g_CameraUp * (ndc.y * g_TanHalfFov));
    ray.invDir = SafeInvDir(ray.dir);
    ray.tMax   = 1e30f;

    HitInfo hit = TraceTLAS(ray);
    float3 color = hit.hit ? float3(hit.uv, saturate(1.0f - hit.uv.x - hit.uv.y)) : float3(0.05f, 0.07f, 0.12f);
    g_OutRadiance[dtid.xy] = float4(color, 1.0f);
}
