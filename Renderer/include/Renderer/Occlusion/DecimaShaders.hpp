#pragma once

namespace StrataEngine::Renderer::DecimaShaders {

// Reduce un nivel de profundidad 2x2 de forma conservadora:
// - Standard-Z (0 cerca, 1 lejos): toma MAX (profundidad más lejana del bloque)
// - Reversed-Z (1 cerca, 0 lejos): toma MIN (profundidad más lejana del bloque)
inline constexpr const char* kDecimaHiZDownsampleCS = R"(
cbuffer HiZCB : register(b0) {
    uint gSrcWidth;
    uint gSrcHeight;
    uint gDstWidth;
    uint gDstHeight;
    uint gReversedZ;
    uint3 _pad;
};

Texture2D<float>   gSrcDepth : register(t0);
RWTexture2D<float> gDstDepth : register(u0);

[numthreads(8, 8, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= gDstWidth || tid.y >= gDstHeight) return;

    uint2 base = tid.xy * 2u;
    uint2 maxCoord = uint2(max(gSrcWidth, 1u) - 1u, max(gSrcHeight, 1u) - 1u);

    float d00 = gSrcDepth.Load(int3(min(base + uint2(0, 0), maxCoord), 0));
    float d10 = gSrcDepth.Load(int3(min(base + uint2(1, 0), maxCoord), 0));
    float d01 = gSrcDepth.Load(int3(min(base + uint2(0, 1), maxCoord), 0));
    float d11 = gSrcDepth.Load(int3(min(base + uint2(1, 1), maxCoord), 0));

    float reduced;
    if (gReversedZ != 0u) {
        reduced = min(min(d00, d10), min(d01, d11));
    } else {
        reduced = max(max(d00, d10), max(d01, d11));
    }

    gDstDepth[tid.xy] = reduced;
}
)";

// Evaluación GPU Two-Pass Hi-Z sobre DecimaQueryInstance (16 bytes)
inline constexpr const char* kDecimaTwoPassCullCS = R"(
struct QueryInstance {
    float3 centerWS;
    float  radius;
};

cbuffer CullCB : register(b0) {
    float4x4 gViewProj;
    uint     gHiZWidth;
    uint     gHiZHeight;
    uint     gHiZMipCount;
    uint     gInstanceCount;
    uint     gPassIndex;  // 0 = Pass 1, 1 = Pass 2 Rescue
    uint     gReversedZ;
    uint2    _pad;
};

StructuredBuffer<QueryInstance> gInstances  : register(t0);
Texture2D<float>                gHiZPyramid : register(t1);
RWStructuredBuffer<uint>        gVisibility : register(u0); // 1 = visible, 0 = ocluido
RWStructuredBuffer<uint>        gStats      : register(u1); // [0]=pass1Culled, [1]=pass2Rescued

[numthreads(64, 1, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID) {
    uint idx = tid.x;
    if (idx >= gInstanceCount) return;

    // En Paso 2 solo re-evaluamos candidatos previamente descartados en Paso 1
    if (gPassIndex == 1u && gVisibility[idx] != 0u) return;

    QueryInstance inst = gInstances[idx];
    float3 c = inst.centerWS;
    float  r = max(inst.radius, 0.05f);

    float3 corners[8] = {
        c + float3(-r, -r, -r), c + float3( r, -r, -r),
        c + float3(-r,  r, -r), c + float3( r,  r, -r),
        c + float3(-r, -r,  r), c + float3( r, -r,  r),
        c + float3(-r,  r,  r), c + float3( r,  r,  r)
    };

    float2 uvMin = float2(1.0f, 1.0f);
    float2 uvMax = float2(0.0f, 0.0f);
    float  closestZ = (gReversedZ != 0u) ? 0.0f : 1.0f;

    [unroll]
    for (int i = 0; i < 8; ++i) {
        float4 clip = mul(gViewProj, float4(corners[i], 1.0f));
        if (clip.w <= 0.1f) {
            // Cruza plano cercano: visible conservadoramente
            if (gPassIndex == 1u) InterlockedAdd(gStats[1], 1u);
            gVisibility[idx] = 1u;
            return;
        }
        float3 ndc = clip.xyz / clip.w;
        float2 uv  = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
        uvMin = min(uvMin, uv);
        uvMax = max(uvMax, uv);
        if (gReversedZ != 0u) closestZ = max(closestZ, saturate(ndc.z));
        else                  closestZ = min(closestZ, saturate(ndc.z));
    }

    uvMin = saturate(uvMin);
    uvMax = saturate(uvMax);

    float2 rectPx = (uvMax - uvMin) * float2((float)gHiZWidth, (float)gHiZHeight);
    float  maxSide = max(rectPx.x, rectPx.y);
    uint   mip = (uint)clamp(ceil(log2(max(maxSide, 1.0f))), 0.0f, (float)(max(gHiZMipCount, 1u) - 1u));

    uint mipW = max(gHiZWidth  >> mip, 1u);
    uint mipH = max(gHiZHeight >> mip, 1u);

    int2 p0 = clamp(int2(uvMin * float2((float)mipW, (float)mipH)), int2(0, 0), int2((int)mipW - 1, (int)mipH - 1));
    int2 p1 = clamp(int2(uvMax * float2((float)mipW, (float)mipH)), int2(0, 0), int2((int)mipW - 1, (int)mipH - 1));

    float d00 = gHiZPyramid.Load(int3(p0.x, p0.y, (int)mip));
    float d10 = gHiZPyramid.Load(int3(p1.x, p0.y, (int)mip));
    float d01 = gHiZPyramid.Load(int3(p0.x, p1.y, (int)mip));
    float d11 = gHiZPyramid.Load(int3(p1.x, p1.y, (int)mip));

    bool occluded = false;
    if (gReversedZ != 0u) {
        float hiZFar = min(min(d00, d10), min(d01, d11));
        occluded = (closestZ + 0.0005f < hiZFar);
    } else {
        float hiZFar = max(max(d00, d10), max(d01, d11));
        occluded = (closestZ - 0.0005f > hiZFar);
    }

    if (occluded) {
        gVisibility[idx] = 0u;
        if (gPassIndex == 0u) InterlockedAdd(gStats[0], 1u);
    } else {
        if (gPassIndex == 1u) InterlockedAdd(gStats[1], 1u);
        gVisibility[idx] = 1u;
    }
}
)";

} // namespace StrataEngine::Renderer::DecimaShaders
