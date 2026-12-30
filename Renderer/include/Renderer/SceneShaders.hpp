#pragma once

namespace StrataEngine::ViewportShaders {

inline constexpr const char* kBuildClustersCS = R"(
struct ClusterAABB {
    float4 minPoint;
    float4 maxPoint;
};

cbuffer ClusterCB : register(b0) {
    float4 gCamPosAndNear;
    float4 gCamRightAndFar;
    float4 gCamUpAndTanHalfFov;
    float4 gCamForwardAndAspect;
    uint4  gClusterDimsAndLightCount;
    uint4  gExtraParams;
};

RWStructuredBuffer<ClusterAABB> gClusterAABBs : register(u0);

[numthreads(4, 4, 4)]
void CSMain(uint3 tid : SV_DispatchThreadID) {
    uint3 dims = gClusterDimsAndLightCount.xyz;
    if (tid.x >= dims.x || tid.y >= dims.y || tid.z >= dims.z) return;

    float zNear      = gCamPosAndNear.w;
    float zFar       = gCamRightAndFar.w;
    float tanHalfFov = gCamUpAndTanHalfFov.w;
    float aspect     = gCamForwardAndAspect.w;

    float2 uvMin = float2(tid.x,     tid.y)     / float2(dims.xy);
    float2 uvMax = float2(tid.x + 1, tid.y + 1) / float2(dims.xy);

    float ndcMinX = uvMin.x * 2.0f - 1.0f;
    float ndcMaxX = uvMax.x * 2.0f - 1.0f;
    float ndcTopY = 1.0f - uvMin.y * 2.0f;
    float ndcBotY = 1.0f - uvMax.y * 2.0f;

    float zRatio    = zFar / zNear;
    float sliceNear = zNear * pow(zRatio, (float)tid.z       / (float)dims.z);
    float sliceFar  = zNear * pow(zRatio, (float)(tid.z + 1) / (float)dims.z);

    float3 c0 = float3(ndcMinX * aspect * tanHalfFov * sliceNear, ndcBotY * tanHalfFov * sliceNear, sliceNear);
    float3 c1 = float3(ndcMaxX * aspect * tanHalfFov * sliceNear, ndcTopY * tanHalfFov * sliceNear, sliceNear);
    float3 c2 = float3(ndcMinX * aspect * tanHalfFov * sliceFar,  ndcBotY * tanHalfFov * sliceFar,  sliceFar);
    float3 c3 = float3(ndcMaxX * aspect * tanHalfFov * sliceFar,  ndcTopY * tanHalfFov * sliceFar,  sliceFar);

    ClusterAABB box;
    box.minPoint = float4(min(min(c0, c1), min(c2, c3)), 0.0f);
    box.maxPoint = float4(max(max(c0, c1), max(c2, c3)), 0.0f);

    uint idx = tid.x + tid.y * dims.x + tid.z * (dims.x * dims.y);
    gClusterAABBs[idx] = box;
}
)";

inline constexpr const char* kCullLightsCS = R"(
static const uint kBatchSize           = 64;
static const uint kMaxLightsPerCluster = 32;

struct ClusterAABB {
    float4 minPoint;
    float4 maxPoint;
};

struct ClusterGridEntry {
    uint offset;
    uint count;
};

struct GpuLight {
    float4 posOrDirAndType;
    float4 colorAndIntensity;
    float4 spotDirAndRadius;
    float4 spotAnglesAndShadowIdx;
};

struct SharedLight {
    float3 posVS;
    float  radius;
    uint   type;
};

cbuffer ClusterCB : register(b0) {
    float4 gCamPosAndNear;
    float4 gCamRightAndFar;
    float4 gCamUpAndTanHalfFov;
    float4 gCamForwardAndAspect;
    uint4  gClusterDimsAndLightCount;
    uint4  gExtraParams;
};

StructuredBuffer<ClusterAABB>        gClusterAABBs  : register(t0);
StructuredBuffer<GpuLight>           gLights        : register(t1);
RWStructuredBuffer<ClusterGridEntry> gClusterGrid   : register(u0);
RWStructuredBuffer<uint>             gLightIndices  : register(u1);
RWByteAddressBuffer                  gGlobalCounter : register(u2);

groupshared SharedLight gsLights[kBatchSize];

bool TestSphereAABB(float3 center, float radius, float3 bMin, float3 bMax) {
    float3 closest = clamp(center, bMin, bMax);
    float3 diff = center - closest;
    return dot(diff, diff) <= (radius * radius);
}

[numthreads(4, 4, 4)]
void CSMain(uint3 tid : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex) {
    uint3 dims = gClusterDimsAndLightCount.xyz;
    uint activeLightCount = gClusterDimsAndLightCount.w;
    bool valid = (tid.x < dims.x && tid.y < dims.y && tid.z < dims.z);

    uint clusterIdx = 0;
    float3 bMin = 0.0f;
    float3 bMax = 0.0f;
    if (valid) {
        clusterIdx = tid.x + tid.y * dims.x + tid.z * (dims.x * dims.y);
        ClusterAABB box = gClusterAABBs[clusterIdx];
        bMin = box.minPoint.xyz;
        bMax = box.maxPoint.xyz;
    }

    uint localIndices[kMaxLightsPerCluster];
    uint visibleCount = 0;
    uint batchCount = (activeLightCount + kBatchSize - 1u) / kBatchSize;

    for (uint batch = 0; batch < batchCount; ++batch) {
        uint lightIdx = batch * kBatchSize + groupIndex;
        if (lightIdx < activeLightCount) {
            GpuLight l = gLights[lightIdx];
            SharedLight sl;
            sl.type   = (uint)(l.posOrDirAndType.w + 0.5f);
            sl.radius = max(l.spotDirAndRadius.w, 0.1f);
            float3 rel = l.posOrDirAndType.xyz - gCamPosAndNear.xyz;
            sl.posVS = float3(
                dot(rel, gCamRightAndFar.xyz),
                dot(rel, gCamUpAndTanHalfFov.xyz),
                dot(rel, gCamForwardAndAspect.xyz)
            );
            gsLights[groupIndex] = sl;
        }

        GroupMemoryBarrierWithGroupSync();

        if (valid) {
            uint itemsInBatch = min(kBatchSize, activeLightCount - batch * kBatchSize);
            for (uint i = 0; i < itemsInBatch; ++i) {
                if (visibleCount >= kMaxLightsPerCluster) break;
                SharedLight sl = gsLights[i];
                if (sl.type == 2u || TestSphereAABB(sl.posVS, sl.radius, bMin, bMax)) {
                    localIndices[visibleCount++] = batch * kBatchSize + i;
                }
            }
        }

        GroupMemoryBarrierWithGroupSync();
    }

    if (!valid) return;

    uint writeOffset = 0;
    uint maxGlobal = gExtraParams.x;
    if (visibleCount > 0) {
        gGlobalCounter.InterlockedAdd(0, visibleCount, writeOffset);
        uint safeCount = (writeOffset < maxGlobal) ? min(visibleCount, maxGlobal - writeOffset) : 0;
        for (uint k = 0; k < safeCount; ++k) {
            gLightIndices[writeOffset + k] = localIndices[k];
        }
        visibleCount = safeCount;
    }

    ClusterGridEntry entry;
    entry.offset = writeOffset;
    entry.count  = visibleCount;
    gClusterGrid[clusterIdx] = entry;
}
)";

inline constexpr const char* kShadowShaderHLSL = R"(
cbuffer PerObject : register(b0) {
    float4x4 gMVP;
    float4x4 gWorld;
    float4   gBaseColorAndMetallic;
    float4   gEmissiveAndIntensity;
    float4   gCameraPosAndMode;
    float4   gCamForwardAndNear;
    float4   gGlobalParams;
    float4   gClusterParams;
    float4   gLobeParams0;
    float4   gLobeParams1;
    float4   gWeatherParams;
    float4   gEnvParams;
    float4x4 gLightViewProj[16];
    float4   gUvTilingOffset;
    float4   gUvAndMatParams;
    float4   gColorGrade0;
    float4   gColorGrade1;
};

Texture2D<float4> gAlbedoMap  : register(t6);
SamplerState      gLinearWrap : register(s2);
SamplerState      gPointClamp : register(s3);

struct VSIn {
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float2 uv     : TEXCOORD0;
};

struct PSIn {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

PSIn VSMain(VSIn input) {
    PSIn o;
    o.pos = mul(gMVP, float4(input.pos, 1.0f));
    o.uv  = input.uv;
    return o;
}

void PSMain(PSIn input) {
    float alphaCutoff = 0.0f;
    if (gUvAndMatParams.w < -0.001f) {
        alphaCutoff = -gUvAndMatParams.w;
    } else if (gUvAndMatParams.w > 1.5f) {
        alphaCutoff = gUvAndMatParams.w - 2.0f;
    }
    if (alphaCutoff > 0.001f) {
        float2 uvTiling = (abs(gUvTilingOffset.x) > 1e-5f || abs(gUvTilingOffset.y) > 1e-5f) ? gUvTilingOffset.xy : float2(1.0f, 1.0f);
        int    packedLobe = (int)(gLobeParams0.x + 0.5f);
    int    uvProj     = (packedLobe >> 4) & 7;
    float2 baseUv     = input.uv;
    if (uvProj == 1) {
        baseUv = input.worldPos.xz * 0.25f;
    } else if (uvProj == 2) {
        float3 an = abs(N);
        if (an.x >= an.y && an.x >= an.z)      baseUv = input.worldPos.zy * 0.5f;
        else if (an.y >= an.x && an.y >= an.z) baseUv = input.worldPos.xz * 0.5f;
        else                                   baseUv = input.worldPos.xy * 0.5f;
    } else if (uvProj == 3) {
        float3 lp = input.worldPos - float3(gWorld[0][3], gWorld[1][3], gWorld[2][3]);
        baseUv = float2(atan2(lp.x, lp.z) / 6.2831853f + 0.5f, lp.y * 0.5f);
    } else if (uvProj == 4) {
        float3 d = normalize(input.worldPos - float3(gWorld[0][3], gWorld[1][3], gWorld[2][3]) + float3(0.0f, 1e-5f, 0.0f));
        baseUv = float2(atan2(d.x, d.z) / 6.2831853f + 0.5f, asin(clamp(d.y, -1.0f, 1.0f)) / 3.14159265f + 0.5f);
    }
    float2 uv = baseUv * uvTiling + gUvTilingOffset.zw;
        float a = (gUvAndMatParams.z < -0.01f) ? gAlbedoMap.Sample(gPointClamp, uv).a : gAlbedoMap.Sample(gLinearWrap, uv).a;
        clip(a - alphaCutoff);
    }
}
)";

inline constexpr const char* kSkyboxShaderHLSL = R"(
static const float PI = 3.14159265359f;

cbuffer PerObject : register(b0) {
    float4x4 gMVP;
    float4x4 gWorld;
    float4   gBaseColorAndMetallic;
    float4   gEmissiveAndIntensity;
    float4   gCameraPosAndMode;   // xyz = camRight, w = aspect
    float4   gCamForwardAndNear;  // xyz = camForward, w = tanHalfFov
    float4   gGlobalParams;       // xyz = camUp
    float4   gClusterParams;
    float4   gLobeParams0;
    float4   gLobeParams1;
    float4   gWeatherParams;
    float4   gEnvParams;          // x=intensity, y=rotationRad, z=showSkybox, w=hasHdr
    float4x4 gLightViewProj[16];
};

Texture2D<float4> gEnvHdrMap   : register(t5);
SamplerState      gLinearClamp : register(s1);

struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    o.uv  = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(o.uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
    return o;
}

float2 DirToEquirectUV(float3 dir, float rotY) {
    float s, c;
    sincos(rotY, s, c);
    float3 d = float3(dir.x * c - dir.z * s, dir.y, dir.x * s + dir.z * c);
    float u = atan2(d.z, d.x) / (2.0f * PI) + 0.5f;
    float v = acos(clamp(d.y, -1.0f, 1.0f)) / PI;
    return float2(frac(u), clamp(v, 0.001f, 0.999f));
}

float4 PSMain(VSOut input) : SV_TARGET {
    float2 ndc = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);
    float aspect     = gCameraPosAndMode.w;
    float tanHalfFov = gCamForwardAndNear.w;
    float3 camRight   = gCameraPosAndMode.xyz;
    float3 camForward = gCamForwardAndNear.xyz;
    float3 camUp      = gGlobalParams.xyz;

    float3 rayDir = normalize(camForward + camRight * (ndc.x * aspect * tanHalfFov) + camUp * (ndc.y * tanHalfFov));
    float2 envUV = DirToEquirectUV(rayDir, gEnvParams.y);
    float3 hdrCol = gEnvHdrMap.SampleLevel(gLinearClamp, envUV, 0).rgb * gEnvParams.x;
    return float4(max(hdrCol, 0.0f), 1.0f);
}
)";

inline constexpr const char* kLitShaderHLSL = R"(
static const float PI     = 3.14159265359f;
static const float INV_PI = 0.31830988618f;

struct GpuLight {
    float4 posOrDirAndType;
    float4 colorAndIntensity;
    float4 spotDirAndRadius;
    float4 spotAnglesAndShadowIdx;
};

struct ClusterGridEntry {
    uint offset;
    uint count;
};

struct AnisoFrame {
    float3 T;
    float3 B;
    float  alphaT;
    float  alphaB;
    float  ToV;
    float  BoV;
};

cbuffer PerObject : register(b0) {
    float4x4 gMVP;
    float4x4 gWorld;
    float4   gBaseColorAndMetallic;
    float4   gEmissiveAndIntensity;
    float4   gCameraPosAndMode;
    float4   gCamForwardAndNear;
    float4   gGlobalParams;
    float4   gClusterParams;
    float4   gLobeParams0;
    float4   gLobeParams1;
    float4   gWeatherParams;
    float4   gEnvParams;
    float4x4 gLightViewProj[16];
    float4   gUvTilingOffset; // x=uTiling, y=vTiling, z=uOffset, w=vOffset
    float4   gUvAndMatParams; // x=uvRotRad, y=ambientOcclusion, z=specular, w=unlitFlag
    float4   gColorGrade0;    // x=hueShift, y=saturation, z=brightness, w=contrast
    float4   gColorGrade1;    // x=gamma, y=temperature, z=tint, w=invertFactor
    float4   gTranslucencyParams; // x=opacity (0..1), y=ior (1..2.5), z=opacityMaskClip, w=blendMode (0=Opaque,1=Masked,2=Translucent,3=Additive)
};

Texture2D<float>                   gStaticShadowMap   : register(t0);
Texture2D<float>                   gDynamicShadowMap  : register(t1);
StructuredBuffer<GpuLight>         gLights            : register(t2);
StructuredBuffer<ClusterGridEntry> gClusterGrid       : register(t3);
StructuredBuffer<uint>             gLightIndices      : register(t4);
Texture2D<float4>                  gEnvHdrMap         : register(t5);
Texture2D<float4>                  gAlbedoMap         : register(t6);
Texture2D<float4>                  gNormalMap         : register(t7);
Texture2D<float4>                  gRoughnessMetalMap : register(t8);
Texture2D<float4>                  gSceneColorCopy    : register(t10);
Texture2D<float>                   gSceneDepthCopy    : register(t11);

SamplerComparisonState             gShadowSampler     : register(s0);
SamplerState                       gLinearClamp       : register(s1);
SamplerState                       gLinearWrap        : register(s2);
SamplerState                       gPointClamp        : register(s3);

struct VSIn {
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float2 uv     : TEXCOORD0;
};

struct PSIn {
    float4 pos      : SV_POSITION;
    float3 normal   : NORMAL;
    float3 worldPos : TEXCOORD0;
    float2 uv       : TEXCOORD1;
};

PSIn VSMain(VSIn input) {
    PSIn output;
    float4 wp = mul(gWorld, float4(input.pos, 1.0f));
    output.pos = mul(gMVP, float4(input.pos, 1.0f));
    output.normal = normalize(mul((float3x3)gWorld, input.normal));
    output.worldPos = wp.xyz;
    output.uv = input.uv;
    return output;
}

float2 DirToEquirectUV(float3 dir, float rotY) {
    float s, c;
    sincos(rotY, s, c);
    float3 d = float3(dir.x * c - dir.z * s, dir.y, dir.x * s + dir.z * c);
    float u = atan2(d.z, d.x) / (2.0f * PI) + 0.5f;
    float v = acos(clamp(d.y, -1.0f, 1.0f)) / PI;
    return float2(frac(u), clamp(v, 0.001f, 0.999f));
}

float3 SanitizeHdr(float3 c, float maxVal) {
    return all(isfinite(c)) ? clamp(c, 0.0f, maxVal) : float3(0.0f, 0.0f, 0.0f);
}

float3 SampleEnvHdrLod(float3 dir, float rotY, float mipLevel) {
    float3 raw = gEnvHdrMap.SampleLevel(gLinearClamp, DirToEquirectUV(normalize(dir), rotY), mipLevel).rgb;
    return SanitizeHdr(raw, 24.0f);
}

float3 F_SchlickRoughness(float cosTheta, float3 f0, float roughness) {
    float r = 1.0f - roughness;
    return f0 + (max(float3(r, r, r), f0) - f0) * pow(saturate(1.0f - cosTheta), 5.0f);
}
float InterleavedGradientNoise(float2 pixelPos) {
    float3 magic = float3(0.06711056f, 0.00583715f, 52.9829189f);
    return frac(magic.z * frac(dot(pixelPos, magic.xy)));
}

float2 VogelDiskSample(int sampleIndex, int samplesCount, float phi) {
    const float GoldenAngle = 2.39996323f;
    float r = sqrt(((float)sampleIndex + 0.5f) / (float)samplesCount);
    float theta = (float)sampleIndex * GoldenAngle + phi;
    float s, c;
    sincos(theta, s, c);
    return float2(r * c, r * s);
}

float3 PerturbNormalScreenSpace(float3 N, float3 worldPos, float2 uv, float3 mapN) {
    float3 dp1 = ddx(worldPos);
    float3 dp2 = ddy(worldPos);
    float2 duv1 = ddx(uv);
    float2 duv2 = ddy(uv);

    float3 dp2perp = cross(dp2, N);
    float3 dp1perp = cross(N, dp1);
    float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    float3 B = dp2perp * duv1.y + dp1perp * duv2.y;

    float invmax = rsqrt(max(dot(T, T), dot(B, B)) + 1e-8f);
    float3x3 TBN = float3x3(T * invmax, B * invmax, N);
    return normalize(mul(mapN, TBN));
}

void BuildOrthonormalBasis(float3 N, out float3 T0, out float3 B0) {
    float s = (N.z >= 0.0f) ? 1.0f : -1.0f;
    float a = -1.0f / (s + N.z);
    float b = N.x * N.y * a;
    T0 = float3(1.0f + s * N.x * N.x * a, s * b, -s * N.x);
    B0 = float3(b, s + N.y * N.y * a, -N.y);
}

AnisoFrame PrepareAnisoFrame(float3 N, float3 V, float roughness, float anisotropy, float angleRad) {
    AnisoFrame af;
    float3 T0, B0;
    BuildOrthonormalBasis(N, T0, B0);

    float sinA, cosA;
    sincos(angleRad, sinA, cosA);
    af.T = normalize(T0 * cosA + B0 * sinA);
    af.B = cross(N, af.T);

    float a = max(roughness * roughness, 0.002f);
    af.alphaT = max(a * (1.0f + anisotropy), 0.002f);
    af.alphaB = max(a * (1.0f - anisotropy), 0.002f);
    af.ToV    = dot(af.T, V);
    af.BoV    = dot(af.B, V);
    return af;
}

float D_GGX(float NoH, float a2) {
    float d = (NoH * a2 - NoH) * NoH + 1.0f;
    return a2 * INV_PI * rcp(max(d * d, 1e-6f));
}

float V_SmithGGXCorrelated(float NoV, float NoL, float a2) {
    float lambdaV = NoL * sqrt(max((NoV - NoV * a2) * NoV + a2, 1e-6f));
    float lambdaL = NoV * sqrt(max((NoL - NoL * a2) * NoL + a2, 1e-6f));
    return 0.5f * rcp(max(lambdaV + lambdaL, 1e-5f));
}

float3 F_Schlick(float VoH, float3 f0) {
    float f = pow(1.0f - VoH, 5.0f);
    return f0 + (1.0f - f0) * f;
}

float D_Charlie(float roughness, float NoH) {
    float invR  = rcp(max(roughness * roughness, 0.04f));
    float sin2H = max(1.0f - NoH * NoH, 1e-4f);
    return (2.0f + invR) * pow(sin2H, invR * 0.5f) * (0.5f * INV_PI);
}

float V_Neubelt(float NoV, float NoL) {
    return rcp(max(4.0f * (NoL + NoV - NoL * NoV), 1e-4f));
}

float3 EvaluateGGX_KullaConty(float3 N, float3 V, float3 L, float3 albedo, float roughness, float metallic, float3 f0) {
    float NoL = saturate(dot(N, L));
    if (NoL <= 0.0f) return 0.0f;
    float NoV = max(dot(N, V), 1e-4f);
    float3 H  = normalize(V + L);
    float NoH = saturate(dot(N, H));
    float VoH = saturate(dot(V, H));

    float a  = max(roughness * roughness, 0.002f);
    float a2 = a * a;
    float D  = D_GGX(NoH, a2);
    float Vis = V_SmithGGXCorrelated(NoV, NoL, a2);
    float3 F  = F_Schlick(VoH, f0);

    float3 spec = (D * Vis) * F;
    float3 energyComp = 1.0f + f0 * (roughness * 0.35f);
    float3 kD = (1.0f - F) * (1.0f - metallic);
    float3 diffuse = kD * albedo * INV_PI;
    return (diffuse + spec * energyComp) * NoL;
}

float3 EvaluateCharlieSheen(float3 N, float3 V, float3 L, float3 albedo, float sheenRough, float3 sheenCol, float sheenMask) {
    float NoL = saturate(dot(N, L));
    if (NoL <= 0.0f) return 0.0f;
    float NoV = max(dot(N, V), 1e-4f);
    float3 H  = normalize(V + L);
    float NoH = saturate(dot(N, H));

    float D   = D_Charlie(sheenRough, NoH);
    float Vis = V_Neubelt(NoV, NoL);
    float3 sheenSpec = sheenCol * (D * Vis * sheenMask);

    float maxSheen  = max(sheenCol.r, max(sheenCol.g, sheenCol.b)) * sheenMask;
    float baseAtten = saturate(1.0f - 0.157f * maxSheen);
    float3 diffuse  = albedo * INV_PI * baseAtten;
    return (diffuse + sheenSpec) * NoL;
}

float3 EvaluateClearcoatLayer(float3 baseBRDF, float NoH, float VoH, float NoL, float coatRough, float coatWeight, float coatF0) {
    if (coatWeight <= 0.005f || NoL <= 0.0f) return baseBRDF;
    float a  = max(coatRough * coatRough, 0.002f);
    float a2 = a * a;
    float D   = D_GGX(NoH, a2);
    float Vis = 0.25f * rcp(max(VoH * VoH, 1e-4f));
    float Fc  = F_Schlick(VoH, float3(coatF0, coatF0, coatF0)).r * coatWeight;
    float3 coatSpec = (D * Vis * Fc) * NoL;
    return baseBRDF * (1.0f - Fc) + coatSpec;
}

float3 EvaluateGGX_Anisotropic(float3 N, float3 V, float3 L, AnisoFrame af, float3 albedo, float metallic, float3 f0) {
    float NoL = saturate(dot(N, L));
    if (NoL <= 0.0f) return 0.0f;
    float NoV = max(dot(N, V), 1e-4f);
    float3 H  = normalize(V + L);
    float NoH = saturate(dot(N, H));
    float VoH = saturate(dot(V, H));

    float ToH = dot(af.T, H);
    float BoH = dot(af.B, H);
    float ToL = dot(af.T, L);
    float BoL = dot(af.B, L);

    float  a2 = af.alphaT * af.alphaB;
    float3 v  = float3(af.alphaB * ToH, af.alphaT * BoH, a2 * NoH);
    float  v2 = dot(v, v);
    float  w2 = a2 * rcp(max(v2, 1e-6f));
    float  D  = a2 * w2 * w2 * INV_PI;

    float lambdaV = NoL * length(float3(af.alphaT * af.ToV, af.alphaB * af.BoV, NoV));
    float lambdaL = NoV * length(float3(af.alphaT * ToL,    af.alphaB * BoL,    NoL));
    float Vis     = 0.5f * rcp(max(lambdaV + lambdaL, 1e-5f));

    float3 F = F_Schlick(VoH, f0);
    float3 spec = (D * Vis) * F;
    float avgRough = sqrt(saturate(af.alphaT * af.alphaB));
    float3 kD = (1.0f - F) * (1.0f - metallic);
    float3 diffuse = kD * albedo * INV_PI;
    return (diffuse + spec * (1.0f + avgRough * 0.25f)) * NoL;
}

)"
R"(float ComputeDifferentialAtlasShadow(int slot, float3 worldPos, float ndotl, float2 screenPos, int pcfSamples) {
    if (slot < 0 || slot >= 16) return 1.0f;

    float4 shadowPos = mul(gLightViewProj[slot], float4(worldPos, 1.0f));
    if (shadowPos.w <= 0.0001f) return 1.0f;

    float3 proj = shadowPos.xyz / shadowPos.w;
    float2 uv = float2(proj.x * 0.5f + 0.5f, -proj.y * 0.5f + 0.5f);
    if (uv.x < 0.002f || uv.x > 0.998f || uv.y < 0.002f || uv.y > 0.998f || proj.z > 1.0f || proj.z < 0.0f) {
        return 1.0f;
    }

    float tileX = (float)(slot & 3) * 0.25f;
    float tileY = (float)(slot >> 2) * 0.25f;
    float2 atlasUV = uv * 0.25f + float2(tileX, tileY);

    float bias = max(0.0030f * (1.0f - ndotl), 0.0010f);
    float currentDepth = proj.z - bias;
    float texel = 1.0f / 2048.0f;
    float filterRadius = texel * 1.85f;

    float2 minUV = float2(tileX + texel, tileY + texel);
    float2 maxUV = float2(tileX + 0.25f - texel, tileY + 0.25f - texel);

    int samples = clamp(pcfSamples, 4, 25);
    float phi = InterleavedGradientNoise(screenPos) * 6.2831853f;

    float staticLit  = 0.0f;
    float dynamicLit = 0.0f;
    [loop]
    for (int i = 0; i < samples; ++i) {
        float2 offset = VogelDiskSample(i, samples, phi) * filterRadius;
        float2 sampleUV = clamp(atlasUV + offset, minUV, maxUV);
        staticLit  += gStaticShadowMap.SampleCmpLevelZero(gShadowSampler, sampleUV, currentDepth);
        dynamicLit += gDynamicShadowMap.SampleCmpLevelZero(gShadowSampler, sampleUV, currentDepth);
    }
    return min(staticLit, dynamicLit) / (float)samples;
}
)"
R"(
float3 EvaluateSingleLight(
    GpuLight l, float3 worldPos, float3 N, float3 V, float2 screenPos, int pcfSamples,
    float3 albedo, float metallic, float roughness, float3 f0,
    int lobeModel, float secRough, float coatWeight, float coatF0, float3 sheenCol, AnisoFrame anisoFrame)
{
    int type = (int)(l.posOrDirAndType.w + 0.5f);
    float3 L = float3(0.0f, 1.0f, 0.0f);
    float atten = 1.0f;

    if (type == 2) {
        L = normalize(l.posOrDirAndType.xyz);
    } else {
        float3 toLight = l.posOrDirAndType.xyz - worldPos;
        float dist = length(toLight);
        float radius = max(l.spotDirAndRadius.w, 0.1f);
        if (dist >= radius) return 0.0f;

        L = toLight / max(dist, 0.0001f);
        float d = saturate(1.0f - dist / radius);
        atten = d * d;

        if (type == 1) {
            float3 spotDir = normalize(l.spotDirAndRadius.xyz);
            float theta = dot(-L, spotDir);
            float cosInner = l.spotAnglesAndShadowIdx.x;
            float cosOuter = l.spotAnglesAndShadowIdx.y;
            float spotFactor = saturate((theta - cosOuter) / max(cosInner - cosOuter, 0.001f));
            atten *= spotFactor;
            if (atten <= 0.0001f) return 0.0f;
        }
    }

    float ndotl = max(dot(N, L), 0.0f);
    if (ndotl <= 0.0f) return 0.0f;

    int shadowSlot = (int)round(l.spotAnglesAndShadowIdx.z);
    float shadow = (shadowSlot >= 0) ? ComputeDifferentialAtlasShadow(shadowSlot, worldPos, ndotl, screenPos, pcfSamples) : 1.0f;

    float3 brdf = 0.0f;
    if (lobeModel == 1) {
        brdf = EvaluateCharlieSheen(N, V, L, albedo, secRough, sheenCol, coatWeight);
    } else if (lobeModel == 3) {
        brdf = EvaluateGGX_Anisotropic(N, V, L, anisoFrame, albedo, metallic, f0);
    } else {
        brdf = EvaluateGGX_KullaConty(N, V, L, albedo, roughness, metallic, f0);
        if (lobeModel == 2) {
            float3 H  = normalize(V + L);
            float NoH = saturate(dot(N, H));
            float VoH = saturate(dot(V, H));
            brdf = EvaluateClearcoatLayer(brdf, NoH, VoH, ndotl, secRough, coatWeight, coatF0);
        }
    }

    float3 lightCol = l.colorAndIntensity.rgb * l.colorAndIntensity.w * atten * shadow * PI;
    return brdf * lightCol;
}

float3 EvaluateHdrIBL(float3 N, float3 V, float3 albedo, float metallic, float roughness, float3 f0, float envIntensity, float envRot) {
    uint envW, envH, numMips;
    gEnvHdrMap.GetDimensions(0, envW, envH, numMips);
    float maxMip = max((float)numMips - 1.0f, 0.0f);

    // Specular Anti-Aliasing geometrico (elimina fireflies en mallas densas como parrillas y llantas)
    float3 dndu = ddx(N);
    float3 dndv = ddy(N);
    float normalVar = saturate(dot(dndu, dndu) + dot(dndv, dndv));
    float specRough = sqrt(saturate(roughness * roughness + normalVar * 0.45f));

    // Irradiancia difusa suave desde mip bajo (~16x8)
    float diffMip = max(maxMip - 3.0f, 0.0f);
    float3 irradiance = SampleEnvHdrLod(N, envRot, diffMip);

    float NoV = saturate(dot(N, V));
    float3 F  = F_SchlickRoughness(NoV, f0, specRough);
    float3 kD = (1.0f - F) * (1.0f - metallic);
    float3 diffuseIBL = kD * albedo * irradiance;

    // Reflexion especular prefiltrada por mip segun roughness + Specular AA
    float3 R = reflect(-V, N);
    float specMip = specRough * max(maxMip - 1.0f, 0.0f);
    float3 specEnv = SampleEnvHdrLod(R, envRot, specMip);
    float3 specularIBL = specEnv * F * lerp(0.95f, 0.25f, specRough);

    return (diffuseIBL + specularIBL) * envIntensity;
}
float3 ApplyMaterialColorGrade(float3 linCol, float4 cg0, float4 cg1) {
    if (abs(cg0.x) < 1e-4f && abs(cg0.y - 1.0f) < 1e-4f && abs(cg0.z) < 1e-4f && abs(cg0.w - 1.0f) < 1e-4f &&
        abs(cg1.x - 1.0f) < 1e-4f && abs(cg1.y) < 1e-4f && abs(cg1.z) < 1e-4f && abs(cg1.w) < 1e-4f) {
        return linCol;
    }
    float3 c = pow(max(linCol, 0.0f), 1.0f / 2.2f);
    if (abs(cg0.x) > 1e-4f) {
        float ang = cg0.x * 6.2831853f;
        float s, co;
        sincos(ang, s, co);
        float3 k = float3(0.57735027f, 0.57735027f, 0.57735027f);
        c = c * co + cross(k, c) * s + k * dot(k, c) * (1.0f - co);
    }
    float lum = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
    c = lerp(float3(lum, lum, lum), c, max(cg0.y, 0.0f));
    c.r *= (1.0f + cg1.y * 0.25f + cg1.z * 0.10f);
    c.g *= (1.0f - cg1.z * 0.20f);
    c.b *= (1.0f - cg1.y * 0.25f + cg1.z * 0.10f);
    c = (c - 0.5f) * max(cg0.w, 0.0f) + 0.5f + cg0.z;
    c = pow(max(c, 0.0f), rcp(max(cg1.x, 0.05f)));
    c = lerp(c, 1.0f - saturate(c), saturate(cg1.w));
    return pow(saturate(c), 2.2f);
}

float4 PSMain(PSIn input) : SV_TARGET {
    float3 N = normalize(input.normal);

    // StrataEngine-style UV Tiling, Offset & Rotation
    float2 uvTiling = (abs(gUvTilingOffset.x) > 1e-5f || abs(gUvTilingOffset.y) > 1e-5f) ? gUvTilingOffset.xy : float2(1.0f, 1.0f);
    int    packedLobe = (int)(gLobeParams0.x + 0.5f);
    int    uvProj     = (packedLobe >> 4) & 7;
    float2 baseUv     = input.uv;
    if (uvProj == 1) {
        baseUv = input.worldPos.xz * 0.25f;
    } else if (uvProj == 2) {
        float3 an = abs(N);
        if (an.x >= an.y && an.x >= an.z)      baseUv = input.worldPos.zy * 0.5f;
        else if (an.y >= an.x && an.y >= an.z) baseUv = input.worldPos.xz * 0.5f;
        else                                   baseUv = input.worldPos.xy * 0.5f;
    } else if (uvProj == 3) {
        float3 lp = input.worldPos - float3(gWorld[0][3], gWorld[1][3], gWorld[2][3]);
        baseUv = float2(atan2(lp.x, lp.z) / 6.2831853f + 0.5f, lp.y * 0.5f);
    } else if (uvProj == 4) {
        float3 d = normalize(input.worldPos - float3(gWorld[0][3], gWorld[1][3], gWorld[2][3]) + float3(0.0f, 1e-5f, 0.0f));
        baseUv = float2(atan2(d.x, d.z) / 6.2831853f + 0.5f, asin(clamp(d.y, -1.0f, 1.0f)) / 3.14159265f + 0.5f);
    }
    float2 uv = baseUv * uvTiling + gUvTilingOffset.zw;
    if (abs(gUvAndMatParams.x) > 1e-4f) {
        float sRot, cRot;
        sincos(gUvAndMatParams.x, sRot, cRot);
        float2 uvC = uv - float2(0.5f, 0.5f);
        uv = float2(uvC.x * cRot - uvC.y * sRot, uvC.x * sRot + uvC.y * cRot) + float2(0.5f, 0.5f);
    }

    float3 normalSample = gNormalMap.Sample(gLinearWrap, uv).rgb * 2.0f - 1.0f;
    if (abs(normalSample.x) > 0.02f || abs(normalSample.y) > 0.02f) {
        N = PerturbNormalScreenSpace(N, input.worldPos, uv, normalize(normalSample));
    }

    if (gCameraPosAndMode.w > 0.5f) {
        return float4(N * 0.5f + 0.5f, 1.0f);
    }

    bool   isPixelPerfect  = (gUvAndMatParams.z < -0.01f);
    float4 texAlbedoSample = isPixelPerfect ? gAlbedoMap.Sample(gPointClamp, uv) : gAlbedoMap.Sample(gLinearWrap, uv);
    float  alphaCutoff     = 0.0f;
    bool   isUnlit         = false;
    if (gUvAndMatParams.w < -0.001f) {
        alphaCutoff = -gUvAndMatParams.w;
    } else if (gUvAndMatParams.w > 1.5f && gUvAndMatParams.w < 3.5f) {
        alphaCutoff = gUvAndMatParams.w - 2.0f;
        isUnlit     = true;
    } else if (gUvAndMatParams.w > 0.5f && gUvAndMatParams.w < 1.5f) {
        isUnlit     = true;
    }
    if (alphaCutoff > 0.001f) {
        clip(texAlbedoSample.a - alphaCutoff);
    }
    float3 texAlbedo = pow(max(texAlbedoSample.rgb, 0.0f), 2.2f);
    float4 mrSample  = gRoughnessMetalMap.Sample(gLinearWrap, uv);

    float3 albedo    = ApplyMaterialColorGrade(gBaseColorAndMetallic.rgb * texAlbedo, gColorGrade0, gColorGrade1);
    float  metallic  = saturate(gBaseColorAndMetallic.w * mrSample.b);
    float  roughness = clamp(gGlobalParams.z * mrSample.g, 0.05f, 1.0f);
    float3 V         = normalize(gCameraPosAndMode.xyz - input.worldPos);

    int    lobeModel  = ((int)(gLobeParams0.x + 0.5f)) & 15;
    float  secRough   = clamp(gLobeParams0.y, 0.02f, 1.0f);
    float  coatWeight = saturate(gLobeParams0.z);
    float  anisotropy = clamp(gLobeParams0.w, -0.95f, 0.95f);
    float3 sheenCol   = gLobeParams1.rgb;
    float  anisoAngle = gLobeParams1.w;

    float rain     = saturate(gWeatherParams.x);
    float porosity = saturate(gWeatherParams.y);
    float coatF0   = gWeatherParams.z;
    int   pcfSamples = (int)round(gWeatherParams.w);

    if (rain > 0.01f) {
        float puddleMask = smoothstep(0.75f, 0.95f, N.y);
        float wetFactor  = rain * (0.35f + 0.65f * puddleMask);
        albedo    *= lerp(1.0f, 1.0f - 0.55f * porosity, wetFactor);
        roughness  = lerp(roughness, 0.08f, wetFactor);

        float rainCoat = saturate(wetFactor * 0.9f);
        if (rainCoat > coatWeight || lobeModel == 0) {
            if (lobeModel == 0) lobeModel = 2;
            coatWeight = max(coatWeight, rainCoat);
            secRough   = min(secRough, lerp(0.18f, 0.04f, rainCoat));
            coatF0     = 0.02f;
        }
    }

    float  dielectricF0 = 0.08f * clamp(abs(gUvAndMatParams.z), 0.0f, 1.0f);
    float3 f0 = lerp(float3(dielectricF0, dielectricF0, dielectricF0), albedo, metallic);

    // Geometric Specular Anti-Aliasing (eliminates fireflies on dense micro-geometry like tire treads & grilles)
    float3 dnduGeom = ddx(N);
    float3 dndvGeom = ddy(N);
    float  geomNormalVar = saturate(dot(dnduGeom, dnduGeom) + dot(dndvGeom, dndvGeom));
    float  directRoughness = clamp(sqrt(saturate(roughness * roughness + geomNormalVar * 0.38f)), 0.05f, 1.0f);

    AnisoFrame anisoFrame = (AnisoFrame)0;
    if (lobeModel == 3) {
        anisoFrame = PrepareAnisoFrame(N, V, directRoughness, anisotropy, anisoAngle);
    }

    // Paper #3: Screen-Space / Analytic Bent-Cone Specular Occlusion (Klehm et al., MPI Informatik)
    float  aoScalar        = (gUvAndMatParams.y > 0.001f) ? saturate(gUvAndMatParams.y) : 1.0f;
    float3 R_cone          = reflect(-V, N);
    float  coneCos         = saturate(dot(R_cone, N));
    float  thetaV          = acos(saturate(1.0f - aoScalar));
    float  thetaR          = clamp(directRoughness * 1.45f, 0.04f, 1.45f);
    float  bentConeSpecOcc = saturate(1.0f - smoothstep(max(0.0f, thetaV - thetaR), thetaV + thetaR + 0.001f, acos(coneCos)));
    bentConeSpecOcc        = lerp(bentConeSpecOcc, 1.0f, saturate((aoScalar - 0.85f) / 0.15f));
    float  combinedSpecOcc = lerp(0.25f, 1.0f, bentConeSpecOcc);

    float3 totalLight = 0.0f;
    if (gEnvParams.w > 0.5f && gEnvParams.x > 0.001f) {
        totalLight = EvaluateHdrIBL(N, V, albedo, metallic, roughness, f0, gEnvParams.x, gEnvParams.y) * combinedSpecOcc;
    } else {
        // Analytic Studio IBL fallback (0% RT) with Bent-Cone Specular Occlusion
        float3 R = reflect(-V, N);
        float  ndv = max(dot(N, V), 0.001f);
        float3 Fspec = F_SchlickRoughness(ndv, f0, directRoughness);
        float3 kD = (1.0f - Fspec) * (1.0f - metallic);
        float3 hemiDiff = lerp(float3(0.16f, 0.17f, 0.19f), float3(0.42f, 0.46f, 0.54f), saturate(N.y * 0.5f + 0.5f));
        float3 studioDiff = kD * albedo * (gGlobalParams.x + hemiDiff * max(gGlobalParams.y, 0.45f));

        float3 skySpec = lerp(float3(0.14f, 0.15f, 0.18f), float3(0.68f, 0.76f, 0.88f), smoothstep(-0.15f, 0.65f, R.y));
        float3 keyDir  = normalize(float3(0.55f, 0.80f, 0.35f));
        float  keySpec = pow(saturate(dot(R, keyDir)), lerp(140.0f, 5.0f, directRoughness));
        float3 studioSpec = (skySpec + float3(1.1f, 1.05f, 0.95f) * keySpec * (1.0f - directRoughness * 0.65f))
                          * Fspec * lerp(1.05f, 0.22f, directRoughness) * combinedSpecOcc;
        totalLight = studioDiff + studioSpec;
    }

    if (gClusterParams.z > 0.0f) {
        uint cx = min((uint)(input.pos.x * gClusterParams.x * 16.0f), 15u);
        uint cy = min((uint)(input.pos.y * gClusterParams.y * 9.0f),  8u);
        float zView = max(dot(input.worldPos - gCameraPosAndMode.xyz, gCamForwardAndNear.xyz), gCamForwardAndNear.w);
        uint cz = (uint)clamp(log2(zView) * gClusterParams.z + gClusterParams.w, 0.0f, 23.0f);

        uint clusterIdx = cx + cy * 16u + cz * (16u * 9u);
        ClusterGridEntry entry = gClusterGrid[clusterIdx];
        uint count = min(entry.count, 32u);

        for (uint i = 0; i < count; ++i) {
            uint lightIdx = gLightIndices[entry.offset + i];
            totalLight += EvaluateSingleLight(
                gLights[lightIdx], input.worldPos, N, V, input.pos.xy, pcfSamples,
                albedo, metallic, directRoughness, f0,
                lobeModel, secRough, coatWeight, coatF0, sheenCol, anisoFrame);
        }
    } else {
        uint lightCount = (uint)clamp(gGlobalParams.w, 0.0f, 128.0f);
        for (uint i = 0; i < lightCount; ++i) {
            totalLight += EvaluateSingleLight(
                gLights[i], input.worldPos, N, V, input.pos.xy, pcfSamples,
                albedo, metallic, directRoughness, f0,
                lobeModel, secRough, coatWeight, coatF0, sheenCol, anisoFrame);
        }
    }

    float  matAO      = (gUvAndMatParams.y > 0.001f) ? saturate(gUvAndMatParams.y) : 1.0f;
    float3 emissive   = gEmissiveAndIntensity.rgb * gEmissiveAndIntensity.w;
    bool   isAnimeNPR = (gUvAndMatParams.w > 4.5f && gUvAndMatParams.w < 5.5f);
    float3 finalCol   = isUnlit ? max(albedo + emissive, 0.0f) : max(totalLight * matAO + emissive, 0.0f);

    if (isAnimeNPR) {
        float3 keyDir    = normalize(float3(0.45f, 0.80f, 0.35f));
        float  ndotl     = dot(N, keyDir);
        float  ndvNpr    = saturate(abs(dot(N, V)));
        float  bandMid   = smoothstep(-0.08f, 0.04f, ndotl);
        float  bandHigh  = smoothstep( 0.48f, 0.58f, ndotl);
        float3 celCol    = lerp(albedo * float3(0.42f, 0.46f, 0.62f), lerp(albedo * 0.92f, albedo * 1.18f, bandHigh), bandMid);
        float  rimMask   = smoothstep(0.55f, 0.82f, 1.0f - ndvNpr) * saturate(ndotl * 0.65f + 0.55f);
        celCol          += float3(0.95f, 0.97f, 1.0f) * rimMask * 0.40f;
        float  camDist   = max(length(input.worldPos - gCameraPosAndMode.xyz), 0.5f);
        float  outThresh = clamp(0.24f - log2(camDist) * 0.025f, 0.10f, 0.26f);
        float  inkMask   = smoothstep(outThresh + 0.04f, outThresh - 0.02f, ndvNpr);
        finalCol         = lerp(celCol, albedo * 0.10f, inkMask * 0.88f) + emissive;
    }
    int   blendMode   = (int)(gTranslucencyParams.w + 0.5f);
    float matOpacity  = (gTranslucencyParams.x > 0.0f || blendMode >= 2) ? saturate(gTranslucencyParams.x) : 1.0f;
    if (blendMode == 1) {
        clip(texAlbedoSample.a - gTranslucencyParams.z);
    }
)"
R"(
    if (blendMode == 2) {
        // Tier 1 AAA Translucency: Snell Refraction + Chromatic Dispersion + 5-Tap Frosted Blur + Beer-Lambert + Ocean Foam/SSS
        float  ior          = max(gTranslucencyParams.y, 1.0f);
        float  f0Glass      = pow((ior - 1.0f) / (ior + 1.0f), 2.0f);
        float  ndvGlass     = saturate(abs(dot(N, V)));
        float  fresnel1     = f0Glass + (1.0f - f0Glass) * pow(1.0f - ndvGlass, 5.0f);
        bool   isWater      = (abs(ior - 1.333f) < 0.08f);
        float  fresnelEff   = isWater ? fresnel1 : ((2.0f * fresnel1) / (1.0f + fresnel1));
        float  baseAlpha    = saturate(matOpacity * texAlbedoSample.a);

        float2 screenUV     = input.pos.xy * gClusterParams.xy;
        float3 camRight     = normalize(cross(float3(0.0f, 1.0f, 0.0f), gCamForwardAndNear.xyz) + float3(1e-5f, 0.0f, 0.0f));
        float3 camUp        = normalize(cross(gCamForwardAndNear.xyz, camRight));
        float2 nView        = float2(dot(N, camRight), -dot(N, camUp));
        float  refractAmp   = (ior - 1.0f) * (isWater ? 0.045f : 0.022f);
        float2 refrUV       = clamp(screenUV + nView * refractAmp, float2(0.002f, 0.002f), float2(0.998f, 0.998f));

        float  bgDepthRefr  = gSceneDepthCopy.SampleLevel(gPointClamp, refrUV, 0).r;
        float  bgDepthOrig  = gSceneDepthCopy.SampleLevel(gPointClamp, screenUV, 0).r;
        bool   validRefr    = (bgDepthRefr <= input.pos.z + 0.0005f);
        float2 finalUV      = validRefr ? refrUV : screenUV;
        float  bgDepth      = validRefr ? bgDepthRefr : bgDepthOrig;

        float  blurR        = directRoughness * directRoughness * 0.012f;
        float2 dispOff      = nView * (ior - 1.0f) * (isWater ? 0.0020f : 0.0014f);
        float3 bgCol        = float3(0.0f, 0.0f, 0.0f);
        if (blurR > 0.0004f) {
            float3 s0 = gSceneColorCopy.SampleLevel(gLinearClamp, finalUV, 0).rgb;
            float3 s1 = gSceneColorCopy.SampleLevel(gLinearClamp, clamp(finalUV + float2( blurR,  blurR), 0.002f, 0.998f), 0).rgb;
            float3 s2 = gSceneColorCopy.SampleLevel(gLinearClamp, clamp(finalUV + float2(-blurR,  blurR), 0.002f, 0.998f), 0).rgb;
            float3 s3 = gSceneColorCopy.SampleLevel(gLinearClamp, clamp(finalUV + float2( blurR, -blurR), 0.002f, 0.998f), 0).rgb;
            float3 s4 = gSceneColorCopy.SampleLevel(gLinearClamp, clamp(finalUV + float2(-blurR, -blurR), 0.002f, 0.998f), 0).rgb;
            bgCol = s0 * 0.36f + (s1 + s2 + s3 + s4) * 0.16f;
        } else {
            bgCol.r = gSceneColorCopy.SampleLevel(gLinearClamp, clamp(finalUV + dispOff, 0.002f, 0.998f), 0).r;
            bgCol.g = gSceneColorCopy.SampleLevel(gLinearClamp, finalUV, 0).g;
            bgCol.b = gSceneColorCopy.SampleLevel(gLinearClamp, clamp(finalUV - dispOff, 0.002f, 0.998f), 0).b;
        }

        float  nearZ        = max(gCamForwardAndNear.w, 0.05f);
        float  surfLinZ     = nearZ / max(input.pos.z, 1e-5f);
        bool   hasOpaqueBg  = (bgDepth > 1e-5f);
        float  bgLinZ       = hasOpaqueBg ? (nearZ / bgDepth) : (surfLinZ + 18.0f);
        float  thickness    = clamp(bgLinZ - surfLinZ, 0.0f, 30.0f);

        float3 reflDir      = reflect(-V, N);
        float3 sampleRefl   = isWater ? normalize(float3(reflDir.x, max(reflDir.y, 0.06f), reflDir.z)) : reflDir;
        float3 envRefl      = (gEnvParams.w > 0.5f && gEnvParams.x > 0.001f)
            ? (SampleEnvHdrLod(sampleRefl, gEnvParams.y, directRoughness * 4.0f) * gEnvParams.x * 0.85f)
            : (lerp(gBakeSkyHorizonAndSpecOcc.rgb, gBakeSkyZenithAndIntensity.rgb, saturate(sampleRefl.y * 0.75f + 0.25f)) * 0.45f);
        if (isWater) envRefl = max(envRefl, float3(0.06f, 0.19f, 0.30f));
        float3 sunDirG      = normalize(gBakeSunDirAndDisk.xyz + float3(0.0001f, 0.001f, 0.0f));
        float  sunGlint     = pow(saturate(dot(sampleRefl, sunDirG)), lerp(320.0f, 18.0f, directRoughness));
        float3 specRefl     = envRefl + gBakeSunBounceColorAndAmt.rgb * sunGlint * (isWater ? 1.8f : 2.6f) * (1.0f - directRoughness * 0.55f);

        if (isWater) {
            float3 absorbSigma = float3(0.42f, 0.14f, 0.08f) * (1.0f + baseAlpha * 0.8f);
            float3 beerTrans   = exp(-absorbSigma * thickness);
            float  waveLight   = 0.78f + 0.28f * saturate(N.y);
            float3 deepScatter = max(albedo, float3(0.02f, 0.20f, 0.34f)) * float3(0.38f, 0.62f, 0.82f) * waveLight;
            float3 waterBody   = hasOpaqueBg ? lerp(deepScatter, bgCol * beerTrans, saturate(beerTrans.b)) : deepScatter;
            float  foamWave    = 0.70f + 0.30f * sin(input.worldPos.x * 3.7f + input.worldPos.z * 2.9f);
            float  shoreFoam   = hasOpaqueBg ? (smoothstep(0.26f, 0.02f, thickness) * 0.55f * foamWave) : 0.0f;
            float  crestSSS    = pow(saturate(dot(-V, sunDirG)), 4.0f) * saturate(1.0f - ndvGlass) * 0.38f;
            float3 waterExtras = float3(0.88f, 0.94f, 0.97f) * shoreFoam + float3(0.05f, 0.42f, 0.40f) * crestSSS;
            return float4(waterBody * (1.0f - fresnelEff) + specRefl * max(fresnelEff, 0.06f) + waterExtras + emissive, 1.0f);
        }

        float3 absorbSigma  = max(1.0f - albedo, float3(0.03f, 0.03f, 0.03f)) * (0.30f + baseAlpha * 1.2f);
        float3 beerTrans    = exp(-absorbSigma * min(thickness, 1.2f));
        float3 tintTrans    = lerp(float3(1.0f, 1.0f, 1.0f), albedo, baseAlpha * 0.60f) * beerTrans;
        float3 transmitted  = bgCol * tintTrans * (1.0f - fresnelEff);
        float3 reflected    = (finalCol * 0.25f + specRefl) * max(fresnelEff, 0.05f);
        return float4(transmitted + reflected + emissive, 1.0f);
    }
    if (blendMode == 3) {
        return float4(finalCol, saturate(matOpacity * texAlbedoSample.a));
    }
    return float4(finalCol, 1.0f);
}
)";

inline constexpr const char* kGridShaderHLSL = R"(
cbuffer PerObject : register(b0) {
    float4x4 gMVP;
    float4x4 gWorld;
    float4   gBaseColorAndMetallic;
    float4   gEmissiveAndIntensity;
    float4   gCameraPosAndMode;
    float4   gCamForwardAndNear;
    float4   gGlobalParams;
    float4   gClusterParams;
    float4   gLobeParams0;
    float4   gLobeParams1;
    float4   gWeatherParams;
    float4   gEnvParams;
    float4x4 gLightViewProj[16];
    float4   gUvTilingOffset; // x=uTiling, y=vTiling, z=uOffset, w=vOffset
    float4   gUvAndMatParams; // x=uvRotRad, y=ambientOcclusion, z=specular, w=unlitFlag
    float4   gColorGrade0;    // x=hueShift, y=saturation, z=brightness, w=contrast
    float4   gColorGrade1;    // x=gamma, y=temperature, z=tint, w=invertFactor
    float4   gTranslucencyParams; // x=opacity (0..1), y=ior (1..2.5), z=opacityMaskClip, w=blendMode (0=Opaque,1=Masked,2=Translucent,3=Additive)
};

struct VSIn {
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float2 uv     : TEXCOORD0;
};

struct PSIn {
    float4 pos   : SV_POSITION;
    float3 color : COLOR;
};

PSIn VSMain(VSIn input) {
    PSIn output;
    output.pos = mul(gMVP, float4(input.pos, 1.0f));
    output.color = input.normal;
    return output;
}

float3 ApplyMaterialColorGrade(float3 linCol, float4 cg0, float4 cg1) {
    if (abs(cg0.x) < 1e-4f && abs(cg0.y - 1.0f) < 1e-4f && abs(cg0.z) < 1e-4f && abs(cg0.w - 1.0f) < 1e-4f &&
        abs(cg1.x - 1.0f) < 1e-4f && abs(cg1.y) < 1e-4f && abs(cg1.z) < 1e-4f && abs(cg1.w) < 1e-4f) {
        return linCol;
    }
    float3 c = pow(max(linCol, 0.0f), 1.0f / 2.2f);
    if (abs(cg0.x) > 1e-4f) {
        float ang = cg0.x * 6.2831853f;
        float s, co;
        sincos(ang, s, co);
        float3 k = float3(0.57735027f, 0.57735027f, 0.57735027f);
        c = c * co + cross(k, c) * s + k * dot(k, c) * (1.0f - co);
    }
    float lum = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
    c = lerp(float3(lum, lum, lum), c, max(cg0.y, 0.0f));
    c.r *= (1.0f + cg1.y * 0.25f + cg1.z * 0.10f);
    c.g *= (1.0f - cg1.z * 0.20f);
    c.b *= (1.0f - cg1.y * 0.25f + cg1.z * 0.10f);
    c = (c - 0.5f) * max(cg0.w, 0.0f) + 0.5f + cg0.z;
    c = pow(max(c, 0.0f), rcp(max(cg1.x, 0.05f)));
    c = lerp(c, 1.0f - saturate(c), saturate(cg1.w));
    return pow(saturate(c), 2.2f);
}

float4 PSMain(PSIn input) : SV_TARGET {
    return float4(input.color, 1.0f);
}
)";

} // namespace StrataEngine::ViewportShaders
