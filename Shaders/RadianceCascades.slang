// StrataEngine Cross-API Radiance Cascades Compute Shader (Slang -> DXIL / SPIR-V / WGSL / MSL)
// Reference: Alexander Sannikov, "Radiance Cascades: A Novel Approach to Calculating Global Illumination" (2023/2024)

struct RadianceCascadeParams {
    uint2  outputSize;
    uint   cascadeIndex;
    uint   cascadeCount;
    float  baseRayLength;
    float  intervalOverlap;
    uint   baseAngularDirs;
    float  intensity;
};

ConstantBuffer<RadianceCascadeParams> gRC : register(b0);
Texture2D<float4>   gEmissiveScene  : register(t0);
Texture2D<float4>   gUpperCascade   : register(t1);
RWTexture2D<float4> gOutCascade     : register(u0);
SamplerState        gLinearClamp    : register(s0);

static const float kTwoPi = 6.28318530718f;

float4 TraceInterval2D(float2 originUV, float2 dir, float tStart, float tEnd, float2 invRes) {
    const int kSteps = 8;
    float dt = (tEnd - tStart) / float(kSteps);
    float3 radiance = float3(0.0f, 0.0f, 0.0f);
    float  transmittance = 1.0f;

    [unroll]
    for (int i = 0; i < kSteps; ++i) {
        float t = tStart + (float(i) + 0.5f) * dt;
        float2 uv = originUV + dir * (t * invRes);
        if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f) {
            break;
        }
        float4 sceneSample = gEmissiveScene.SampleLevel(gLinearClamp, uv, 0);
        float  opacity = saturate(sceneSample.a);
        radiance += sceneSample.rgb * opacity * transmittance;
        transmittance *= (1.0f - opacity);
        if (transmittance < 0.01f) break;
    }
    return float4(radiance, transmittance);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gRC.outputSize.x || dtid.y >= gRC.outputSize.y) return;

    float2 invRes = 1.0f / max(float2(gRC.outputSize), float2(1.0f, 1.0f));
    float2 uv = (float2(dtid.xy) + 0.5f) * invRes;

    uint dirs = max(gRC.baseAngularDirs, 4u) << (gRC.cascadeIndex * 2u);
    float scaleStart = (gRC.cascadeIndex == 0u) ? 0.0f : float(1u << (gRC.cascadeIndex * 2u));
    float scaleEnd   = float(1u << ((gRC.cascadeIndex + 1u) * 2u));
    float tStart = gRC.baseRayLength * scaleStart;
    float tEnd   = gRC.baseRayLength * scaleEnd * (1.0f + gRC.intervalOverlap);

    float3 accumRad = float3(0.0f, 0.0f, 0.0f);
    float  accumVis = 0.0f;
    uint   sampleDirs = min(dirs, 32u);

    for (uint d = 0u; d < sampleDirs; ++d) {
        float angle = (float(d) + 0.5f) * (kTwoPi / float(sampleDirs));
        float2 dir = float2(cos(angle), sin(angle));
        float4 localInterval = TraceInterval2D(uv, dir, tStart, tEnd, invRes);

        float3 mergedRad = localInterval.rgb;
        float  mergedVis = localInterval.a;
        if (gRC.cascadeIndex + 1u < gRC.cascadeCount && mergedVis > 0.01f) {
            float4 upper = gUpperCascade.SampleLevel(gLinearClamp, uv, 0);
            mergedRad += upper.rgb * mergedVis;
            mergedVis *= upper.a;
        }
        accumRad += mergedRad;
        accumVis += mergedVis;
    }

    float invDirs = 1.0f / float(sampleDirs);
    gOutCascade[dtid.xy] = float4(accumRad * invDirs * gRC.intensity, accumVis * invDirs);
}
