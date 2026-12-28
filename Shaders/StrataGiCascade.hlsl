cbuffer GiCB : register(b0) {
    float4 gScreenParams;
    uint4  gFrameParams;
    float4 gPostParams0;
    float4 gPostParams1;
    float4 gPostParams2;
    uint4  gQualityParams;
    float4 gCineParams0;
    float4 gCineParams1;
    float4 gCineParams2;
    float4 gCineParams3;
    float4 gAoParams0;
    float4 gAoParams1;
    float4 gCamParams;     // x=tanHalfFov, y=aspect, z=renderInvW, w=renderInvH
};

Texture2D<float4> gSceneColor  : register(t0);
Texture2D<float>  gSceneDepth  : register(t1);
Texture2D<float4> gHistoryGI   : register(t5);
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

float InterleavedGradientNoise(float2 pixelPos) {
    float3 magic = float3(0.06711056f, 0.00583715f, 52.9829189f);
    return frac(magic.z * frac(dot(pixelPos, magic.xy)));
}

float LinearizeDepth(float ndcDepth, float zNear, float zFar) {
    return (zNear * zFar) / max(ndcDepth * (zFar - zNear) + zNear, 0.0001f);
}

float3 ReconstructViewPosApprox(float2 uv, float linearZ, float aspect) {
    float tanHalfFov = (gCamParams.x > 0.01f) ? gCamParams.x : 0.57735027f;
    float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    return float3(ndc.x * aspect * tanHalfFov * linearZ, ndc.y * tanHalfFov * linearZ, linearZ);
}

float3 ReconstructEdgePreservingViewNormal(float2 uv, float linearZ, float aspect) {
    float2 texel = (gCamParams.z > 0.0f && gCamParams.w > 0.0f) ? gCamParams.zw : gScreenParams.xy;
    float2 dx = float2(texel.x, 0.0f);
    float2 dy = float2(0.0f, texel.y);
    float2 uvMin = float2(0.001f, 0.001f);
    float2 uvMax = float2(0.999f, 0.999f);

    float2 uvL = clamp(uv - dx, uvMin, uvMax);
    float2 uvR = clamp(uv + dx, uvMin, uvMax);
    float2 uvU = clamp(uv - dy, uvMin, uvMax);
    float2 uvD = clamp(uv + dy, uvMin, uvMax);

    float rawL = gSceneDepth.SampleLevel(gLinearClamp, uvL, 0);
    float rawR = gSceneDepth.SampleLevel(gLinearClamp, uvR, 0);
    float rawU = gSceneDepth.SampleLevel(gLinearClamp, uvU, 0);
    float rawD = gSceneDepth.SampleLevel(gLinearClamp, uvD, 0);

    float zL = (rawL > 0.0005f) ? LinearizeDepth(rawL, gCineParams1.x, gCineParams1.y) : (linearZ + 100.0f);
    float zR = (rawR > 0.0005f) ? LinearizeDepth(rawR, gCineParams1.x, gCineParams1.y) : (linearZ + 100.0f);
    float zU = (rawU > 0.0005f) ? LinearizeDepth(rawU, gCineParams1.x, gCineParams1.y) : (linearZ + 100.0f);
    float zD = (rawD > 0.0005f) ? LinearizeDepth(rawD, gCineParams1.x, gCineParams1.y) : (linearZ + 100.0f);

    float3 pC = ReconstructViewPosApprox(uv, linearZ, aspect);
    bool useR = abs(zR - linearZ) < abs(zL - linearZ);
    bool useD = abs(zD - linearZ) < abs(zU - linearZ);

    float3 dX = useR
        ? (ReconstructViewPosApprox(uvR, zR, aspect) - pC)
        : (pC - ReconstructViewPosApprox(uvL, zL, aspect));
    float3 dY = useD
        ? (ReconstructViewPosApprox(uvD, zD, aspect) - pC)
        : (pC - ReconstructViewPosApprox(uvU, zU, aspect));

    // Normalize tangents BEFORE cross product so resolution (4K/8K) and close camera distance
    // never underflow dot(n, n) and snap the normal to (0,0,-1).
    float lenX = dot(dX, dX);
    float lenY = dot(dY, dY);
    if (lenX < 1e-18f || lenY < 1e-18f) return float3(0.0f, 0.0f, -1.0f);
    dX *= rsqrt(lenX);
    dY *= rsqrt(lenY);

    float3 n = cross(dY, dX);
    float lenSq = dot(n, n);
    if (lenSq < 1e-8f) return float3(0.0f, 0.0f, -1.0f);
    n *= rsqrt(lenSq);
    if (n.z > 0.0f) n = -n;
    return n;
}

float3 CompressGiRadiance(float3 c) {
    if (!all(isfinite(c))) return float3(0.0f, 0.0f, 0.0f);
    c = max(c, 0.0f);
    float lum = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
    if (lum <= 1e-5f) return float3(0.0f, 0.0f, 0.0f);
    // Monotonic soft compression prevents bright specular micro-highlights from creating white GI halos
    float compressedLum = lum / (1.0f + lum * 0.65f);
    return c * (compressedLum / lum);
}

float4 PSMain(VSOut input) : SV_TARGET {
    float2 uv = input.uv;
    float centerDepth = gSceneDepth.SampleLevel(gLinearClamp, uv, 0);
    if (centerDepth <= 0.0005f) {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }

    if (gFrameParams.y != 0u) {
        uint2 px = uint2(input.pos.xy);
        uint phase = gFrameParams.x & 3u;
        uint2 bayer[4] = { uint2(0,0), uint2(1,1), uint2(1,0), uint2(0,1) };
        if ((px.x & 1u) != bayer[phase].x || (px.y & 1u) != bayer[phase].y) {
            return gHistoryGI.SampleLevel(gLinearClamp, uv, 0);
        }
    }

    float zNear  = max(gCineParams1.x, 0.01f);
    float zFar   = max(gCineParams1.y, zNear + 1.0f);
    float aspect = (gCamParams.y > 0.1f) ? gCamParams.y : (gScreenParams.y / max(gScreenParams.x, 1e-6f));

    float  centerLinZ = LinearizeDepth(centerDepth, zNear, zFar);
    float3 centerPos  = ReconstructViewPosApprox(uv, centerLinZ, aspect);
    float3 centerN    = ReconstructEdgePreservingViewNormal(uv, centerLinZ, aspect);

    int   rayCount       = clamp((int)gQualityParams.y, 4, 32);
    float maxWorldRadius = clamp(gScreenParams.z, 0.5f, 8.0f) * 0.55f;
    float radiusScale    = clamp(gScreenParams.z * 0.009f, 0.008f, 0.048f);
    float phi = InterleavedGradientNoise(input.pos.xy + float2((float)(gFrameParams.x & 63u) * 5.588238f, 0.0f)) * 6.2831853f;

    float3 accumRad = 0.0f;
    float  rayBudget = (float)rayCount * 1.35f;

    // 3-Level Angular Radiance Cascades (Sannikov 2023/2024):
    // Non-overlapping radial intervals [tStart, tEnd] with front-to-back transmittance merging
    // and deterministic angular stratification (minimal noise, zero temporal ghosting).
    static const float kCascadeStarts[3] = { 0.14f, 0.42f, 1.05f };
    static const float kCascadeEnds[3]   = { 0.45f, 1.12f, 2.35f };
    static const float kCascadeWeights[3]= { 1.00f, 0.85f, 0.65f };

    [loop]
    for (int d = 0; d < rayCount; ++d) {
        float ang = phi + ((float)d / (float)rayCount) * 6.2831853f;
        float s, c;
        sincos(ang, s, c);
        float2 dir = float2(c / max(aspect, 0.1f), s);

        float transmittance = 1.0f;
        [unroll]
        for (int cascade = 0; cascade < 3; ++cascade) {
            // Midpoint of cascade interval with subtle golden-ratio jitter for penumbra continuity
            float tNorm = lerp(kCascadeStarts[cascade], kCascadeEnds[cascade], frac(phi * 0.1591549f + (float)cascade * 0.6180339f));
            float r = radiusScale * tNorm;
            float2 sampleUV = uv + dir * r;
            if (sampleUV.x < 0.001f || sampleUV.x > 0.999f || sampleUV.y < 0.001f || sampleUV.y > 0.999f) {
                break;
            }

            float sampleDepth = gSceneDepth.SampleLevel(gLinearClamp, sampleUV, 0);
            if (sampleDepth <= 0.0005f) {
                continue;
            }

            float  sampleLinZ = LinearizeDepth(sampleDepth, zNear, zFar);
            float3 samplePos  = ReconstructViewPosApprox(sampleUV, sampleLinZ, aspect);
            float3 deltaPos   = samplePos - centerPos;
            float  distSq     = dot(deltaPos, deltaPos);
            if (distSq < 1e-4f) {
                continue;
            }

            float dist = sqrt(distSq);
            if (dist >= maxWorldRadius) {
                if (sampleLinZ < centerLinZ - maxWorldRadius * 0.35f) {
                    transmittance *= 0.25f;
                }
                continue;
            }

            float3 toSample = deltaPos / dist;
            float  facing   = saturate(dot(centerN, toSample) - 0.04f);
            if (facing > 0.001f) {
                float distFalloff = saturate(1.0f - (dist / maxWorldRadius));
                distFalloff *= distFalloff;
                float depthGuard = exp(-abs(sampleLinZ - centerLinZ) / max(maxWorldRadius * 0.65f, 0.35f));

                float3 sampleCol = CompressGiRadiance(gSceneColor.SampleLevel(gLinearClamp, sampleUV, 0).rgb);
                float  w = facing * distFalloff * depthGuard * transmittance * kCascadeWeights[cascade];
                accumRad += sampleCol * w;
                // Front-to-back Radiance Cascade interval transmittance attenuation
                transmittance *= saturate(1.0f - facing * 0.62f);
                if (transmittance < 0.04f) break;
            }
        }
    }

    float3 freshGI = accumRad / max(rayBudget, 1.0f);
    float3 hist = gHistoryGI.SampleLevel(gLinearClamp, uv, 0).rgb;
    hist = all(isfinite(hist)) ? clamp(hist, 0.0f, 4.0f) : float3(0.0f, 0.0f, 0.0f);

    // Clamp stale un-reprojected history to the fresh GI envelope to prevent camera-orbit ghost halos
    float3 histMin = freshGI * 0.45f;
    float3 histMax = freshGI * 1.55f + float3(0.02f, 0.02f, 0.02f);
    hist = clamp(hist, histMin, histMax);

    float blendFactor = (gFrameParams.y != 0u) ? 0.55f : 0.70f;
    freshGI = lerp(hist, freshGI, blendFactor);
    return float4(max(freshGI, 0.0f), 1.0f);
}
