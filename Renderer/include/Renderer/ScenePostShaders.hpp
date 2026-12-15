#pragma once

namespace StrataEngine::ViewportShaders {

inline constexpr const char* kStrataGiCascadeHLSL = R"(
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
    float  rayBudget = (float)rayCount * 1.45f;

    [loop]
    for (int d = 0; d < rayCount; ++d) {
        float ang = phi + ((float)d / (float)rayCount) * 6.2831853f;
        float s, c;
        sincos(ang, s, c);
        float2 dir = float2(c / max(aspect, 0.1f), s);

        float transmittance = 1.0f;
        [unroll]
        for (int ring = 1; ring <= 3; ++ring) {
            float r = radiusScale * (float)(ring * ring) * 0.25f;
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
                // Depth discontinuity: occlude remaining rings when ray jumps across a silhouette
                if (sampleLinZ < centerLinZ - maxWorldRadius * 0.35f) {
                    transmittance *= 0.25f;
                }
                continue;
            }

            float3 toSample = deltaPos / dist;
            float  facing   = saturate(dot(centerN, toSample) - 0.05f);
            if (facing > 0.001f) {
                float distFalloff = saturate(1.0f - (dist / maxWorldRadius));
                distFalloff *= distFalloff;
                float depthGuard = exp(-abs(sampleLinZ - centerLinZ) / max(maxWorldRadius * 0.65f, 0.35f));

                float3 sampleCol = CompressGiRadiance(gSceneColor.SampleLevel(gLinearClamp, sampleUV, 0).rgb);
                float  w = facing * distFalloff * depthGuard * transmittance;
                accumRad += sampleCol * w;
                transmittance *= (1.0f - facing * 0.55f);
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
)";

inline constexpr const char* kStrataGiCompositeHLSL = R"(
cbuffer GiCB : register(b0) {
    float4 gScreenParams;  // x=invW, y=invH, z=giRadius, w=giIntensity
    uint4  gFrameParams;   // x=frameIndex, y=enable15HzBayer, z=debugOnly, w=giEnabled
    float4 gPostParams0;   // x=exposure, y=bloomIntensity, z=bloomThreshold, w=toneMapperMode
    float4 gPostParams1;   // x=vignette, y=saturation, z=contrast, w=chromaticAberration
    float4 gPostParams2;   // x=temperature, y=gamma, z=postEnabled, w=bloomRadius
    uint4  gQualityParams; // x=bloomSamples, y=giRaySamples, z=dofSamples, w=motionBlurSamples
    float4 gCineParams0;   // x=focusDistance, y=cocScale, z=maxCoCRadiusPx, w=anamorphicSqueeze
    float4 gCineParams1;   // x=zNear, y=zFar, z=bokehHighlightBoost, w=filmGrain
    float4 gCineParams2;   // x=mbVelX, y=mbVelY, z=dofEnabled, w=focusPeaking
    float4 gCineParams3;   // x=dofMethod, y=bokehBlades, z=depthAwareDoF, w=aaSharpness
    float4 gAoParams0;     // x=aoMode, y=aoRadiusPx, z=aoIntensity, w=aoBias
    float4 gAoParams1;     // x=debugAoOnly, y=aaMode, z=aaEdgeThreshold, w=aaSubpixelQuality
    float4 gCamParams;     // x=tanHalfFov, y=aspect, z=renderInvW, w=renderInvH
};

Texture2D<float4> gSceneColor  : register(t0);
Texture2D<float4> gCurrentGI   : register(t1);
Texture2D<float>  gSceneDepth  : register(t5);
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

float2 VogelDiskSample(int sampleIndex, int samplesCount, float phi) {
    const float GoldenAngle = 2.39996323f;
    float r = sqrt(((float)sampleIndex + 0.5f) / (float)samplesCount);
    float theta = (float)sampleIndex * GoldenAngle + phi;
    float s, c;
    sincos(theta, s, c);
    return float2(r * c, r * s);
}

float PolygonRadiusScale(float theta, float blades) {
    float n = clamp(blades, 5.0f, 8.0f);
    float sector = 6.2831853f / n;
    float halfSector = sector * 0.5f;
    float t = theta - floor(theta / sector) * sector;
    float a = abs(t - halfSector);
    return cos(halfSector) / max(cos(a), 0.25f);
}

float LinearizeDepth(float ndcDepth, float zNear, float zFar) {
    return (zNear * zFar) / max(ndcDepth * (zFar - zNear) + zNear, 0.0001f);
}

float3 ReconstructViewPosApprox(float2 uv, float linearZ, float aspect) {
    float tanHalfFov = (gCamParams.x > 0.01f) ? gCamParams.x : 0.57735027f;
    float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    return float3(ndc.x * aspect * tanHalfFov * linearZ, ndc.y * tanHalfFov * linearZ, linearZ);
}

float ComputeCoCPx(float linearZ, float focusDist, float cocScale, float invH, float maxCoC) {
    float cocNorm = cocScale * abs(linearZ - focusDist) / max(linearZ, 0.1f);
    return clamp(cocNorm * (1.0f / max(invH, 1e-5f)), 0.0f, maxCoC);
}

// 4-neighbor minimum-depth-delta normal reconstruction with pre-normalized tangents:
// scale-invariant across 720p/1080p/4K/8K and close camera distances (never snaps to (0,0,-1))
// and eliminates silhouette AO halos along depth edges.
float3 ReconstructViewNormalAtUV(float2 uv, float linearZ, float aspect, float stepPx) {
    float2 texel = (gCamParams.z > 0.0f && gCamParams.w > 0.0f) ? gCamParams.zw : gScreenParams.xy;
    float2 dx = float2(texel.x * stepPx, 0.0f);
    float2 dy = float2(0.0f, texel.y * stepPx);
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

float ComputeScreenSpaceAOAt(float2 uv, float rawDepth, float linearZ, float phi, int sampleCount, float radiusPx, float normalStepPx) {
    int aoMode = (int)(gAoParams0.x + 0.5f);
    if (aoMode <= 0 || rawDepth <= 0.0005f) return 1.0f;

    float aspect = (gCamParams.y > 0.1f) ? gCamParams.y : (gScreenParams.y / max(gScreenParams.x, 1e-6f));
    float3 viewPos    = ReconstructViewPosApprox(uv, linearZ, aspect);
    float3 viewNormal = ReconstructViewNormalAtUV(uv, linearZ, aspect, normalStepPx);

    // Keep AO angular footprint resolution-independent between 720p, 1080p, 1440p and 4K
    float resScale = clamp((1.0f / max(gScreenParams.y, 1e-5f)) / 1080.0f, 0.5f, 3.0f);
    float effRadiusPx = radiusPx * resScale;

    float intensity = gAoParams0.z;
    float bias      = max(gAoParams0.w, 0.03f);
    float occlusion = 0.0f;

    [loop]
    for (int i = 0; i < sampleCount; ++i) {
        float2 disk = VogelDiskSample(i, sampleCount, phi);
        float scale = (aoMode == 2 && (i & 1) == 0) ? 0.42f : 1.0f;
        float2 sUV = clamp(uv + disk * (effRadiusPx * scale) * gScreenParams.xy, float2(0.001f, 0.001f), float2(0.999f, 0.999f));

        float sRaw = gSceneDepth.SampleLevel(gLinearClamp, sUV, 0);
        if (sRaw <= 0.0005f) continue;

        float sLinZ = LinearizeDepth(sRaw, gCineParams1.x, gCineParams1.y);
        float3 sPos = ReconstructViewPosApprox(sUV, sLinZ, aspect);
        float3 v = sPos - viewPos;
        float distSq = dot(v, v);
        float dist = sqrt(max(distSq, 1e-6f));
        float3 dir = v / dist;

        float ndotd = max(dot(viewNormal, dir) - bias, 0.0f);
        float rangeMax = max(linearZ * 0.14f, 0.65f);
        float rangeAtten = saturate(1.0f - (dist / rangeMax));
        occlusion += ndotd * rangeAtten * rangeAtten;
    }

    occlusion = (occlusion / (float)sampleCount) * intensity * 2.2f;
    return saturate(1.0f - occlusion);
}

float ComputeDoFAwareAO(float2 uv, float rawDepth, float linearZ, float phi, float cocPx, float focusDist) {
    int aoMode = (int)(gAoParams0.x + 0.5f);
    if (aoMode <= 0 || rawDepth <= 0.0005f) return 1.0f;

    float baseRadius  = gAoParams0.y;
    int   baseSamples = (aoMode == 1) ? 8 : 16;

    // Always evaluate sharp AO at center and blend smoothly into DoF-blurred AO
    // so there is NEVER a hard step or 2 dark focus lines when cocPx crosses the threshold.
    float sharpAo = ComputeScreenSpaceAOAt(uv, rawDepth, linearZ, phi, baseSamples, baseRadius, 1.0f);
    float blurBlend = smoothstep(0.65f, 3.5f, cocPx);
    if (blurBlend <= 0.001f) {
        return sharpAo;
    }

    const int dofAoTaps  = 6;
    const int subSamples = (aoMode == 1) ? 4 : 6;
    float squeeze    = max(gCineParams0.w, 1.0f);
    bool  depthAware = (gCineParams3.z > 0.5f);
    float blurRadius = baseRadius + cocPx * 0.25f;
    float depthSigma = max(linearZ * 0.12f, 0.12f);

    float aoAccum  = sharpAo;
    float aoWeight = 1.0f;

    [loop]
    for (int i = 0; i < dofAoTaps; ++i) {
        float2 disk = VogelDiskSample(i, dofAoTaps, phi + 1.0471975f);
        disk.x /= squeeze;
        float2 sUV = clamp(uv + disk * cocPx * gScreenParams.xy, float2(0.001f, 0.001f), float2(0.999f, 0.999f));

        float sRaw  = gSceneDepth.SampleLevel(gLinearClamp, sUV, 0);
        if (sRaw <= 0.0005f) continue;

        float sLinZ = LinearizeDepth(sRaw, gCineParams1.x, gCineParams1.y);
        float w = exp(-abs(sLinZ - linearZ) / depthSigma);
        if (depthAware && sLinZ < linearZ - 0.05f) {
            float sCocPx = ComputeCoCPx(sLinZ, focusDist, gCineParams0.y, gScreenParams.y, gCineParams0.z);
            w *= saturate(sCocPx / max(cocPx, 0.5f));
        }

        if (w > 0.02f) {
            float sAo = ComputeScreenSpaceAOAt(sUV, sRaw, sLinZ, phi + (float)(i + 1) * 0.75487766f, subSamples, blurRadius, 1.0f);
            aoAccum  += sAo * w;
            aoWeight += w;
        }
    }

    float blurredAo = aoAccum / max(aoWeight, 0.0001f);
    return lerp(sharpAo, blurredAo, blurBlend);
}

// Depth-aware bilateral upsample for half-resolution Strata-GI: stops bright car bounce light
// from crossing depth silhouettes onto the floor around tires and bumpers.
float3 SampleBilateralGI(float2 uv, float linearZ) {
    float2 halfTexel = gScreenParams.xy * 1.5f;
    float2 offsets[5] = {
        float2( 0.0f,         0.0f),
        float2( halfTexel.x,  0.0f),
        float2(-halfTexel.x,  0.0f),
        float2( 0.0f,         halfTexel.y),
        float2( 0.0f,        -halfTexel.y)
    };
    float depthSigma = max(linearZ * 0.08f, 0.08f);

    float3 accum = 0.0f;
    float  wSum  = 0.0f;
    [unroll]
    for (int i = 0; i < 5; ++i) {
        float2 sUV = clamp(uv + offsets[i], float2(0.001f, 0.001f), float2(0.999f, 0.999f));
        float  sRaw = gSceneDepth.SampleLevel(gLinearClamp, sUV, 0);
        float  sLinZ = (sRaw > 0.0005f) ? LinearizeDepth(sRaw, gCineParams1.x, gCineParams1.y) : (linearZ + 100.0f);
        float  w = (i == 0) ? 1.0f : exp(-abs(sLinZ - linearZ) / depthSigma) * 0.65f;
        float3 sGi = gCurrentGI.SampleLevel(gLinearClamp, sUV, 0).rgb;
)" R"(        sGi = all(isfinite(sGi)) ? max(sGi, 0.0f) : float3(0.0f, 0.0f, 0.0f);
        accum += sGi * w;
        wSum  += w;
    }
    return accum / max(wSum, 1e-4f);
}

float3 ACESFilmic(float3 x) {
    const float a = 2.51f;
    const float b = 0.03f;
    const float c = 2.43f;
    const float d = 0.59f;
    const float e = 0.14f;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float3 AgXDefaultContrastApprox(float3 x) {
    float3 x2 = x * x;
    float3 x4 = x2 * x2;
    return + 15.5f     * x4 * x2
           - 40.14f    * x4 * x
           + 31.96f    * x4
           - 6.868f    * x2 * x
           + 0.4298f   * x2
           + 0.1191f   * x
           - 0.00232f;
}

float3 AgXFilmic(float3 val, bool punchy) {
    const float3x3 agxMat = float3x3(
        0.842479062253094f,  0.0784335999999992f, 0.0792237451477643f,
        0.0423282422610123f, 0.878468636469772f,  0.0791661274605434f,
        0.0423756549057051f, 0.0784336f,          0.879142973793104f
    );
    const float3x3 agxMatInv = float3x3(
         1.19687900512017f,   -0.0980208811401368f, -0.0990297440797205f,
        -0.0528968517574562f,  1.15190312990417f,   -0.0989611768448433f,
        -0.0529716355144438f, -0.0980434501171241f,  1.15107367264116f
    );

    const float minEv = -12.47393f;
    const float maxEv =  4.026069f;

    val = max(val, 1e-6f);
    val = mul(agxMat, val);
    val = clamp(log2(max(val, 1e-6f)), minEv, maxEv);
    val = (val - minEv) / (maxEv - minEv);
    val = AgXDefaultContrastApprox(val);

    if (punchy) {
        float luma = dot(val, float3(0.2126f, 0.7152f, 0.0722f));
        val = pow(max(val, 0.0f), 1.35f);
        val = luma + 1.32f * (val - luma);
    }

    val = mul(agxMatInv, val);
    return saturate(val);
}

float3 ExtractBright(float3 col, float threshold) {
    if (!all(isfinite(col))) return float3(0.0f, 0.0f, 0.0f);
    col = max(col, 0.0f);
    float lum = dot(col, float3(0.2126f, 0.7152f, 0.0722f));
    // Soft-clamp extreme sub-pixel specular fireflies before bloom extraction
    float safeLum = lum / (1.0f + max(lum - 3.5f, 0.0f) * 0.28f);
    float knee = 0.20f;
    float soft = saturate((safeLum - threshold + knee) / max(2.0f * knee, 0.01f));
    soft = soft * soft;
    float contrib = max(safeLum - threshold, 0.0f) + soft * knee * 0.5f;
    return col * (contrib / max(lum, 0.0001f));
}

float4 PSMain(VSOut input) : SV_TARGET {
    float2 uv = input.uv;
    float2 centered = uv - 0.5f;
    float ign = InterleavedGradientNoise(input.pos.xy);
    float phi = ign * 6.2831853f;

    float rawDepth  = gSceneDepth.SampleLevel(gLinearClamp, uv, 0);
    float linearZ   = (rawDepth > 0.0005f) ? LinearizeDepth(rawDepth, gCineParams1.x, gCineParams1.y) : gCineParams1.y;
    float focusDist = max(gCineParams0.x, 0.2f);
    float cocPx     = 0.0f;

    if (gCineParams2.z > 0.5f && gCineParams0.z > 0.1f) {
        cocPx = ComputeCoCPx(linearZ, focusDist, gCineParams0.y, gScreenParams.y, gCineParams0.z);
    }

    float aoFactor = ComputeDoFAwareAO(uv, rawDepth, linearZ, phi, cocPx, focusDist);

    if (gAoParams1.x > 0.5f) {
        return float4(aoFactor, aoFactor, aoFactor, 1.0f);
    }

    float ca = (gPostParams2.z > 0.5f) ? gPostParams1.w : 0.0f;
    float3 scene;
    if (ca > 0.00001f) {
        float2 caDir = centered * ca * 2.0f;
        scene.r = gSceneColor.SampleLevel(gLinearClamp, uv + caDir, 0).r;
        scene.g = gSceneColor.SampleLevel(gLinearClamp, uv,         0).g;
        scene.b = gSceneColor.SampleLevel(gLinearClamp, uv - caDir, 0).b;
    } else {
        scene = gSceneColor.SampleLevel(gLinearClamp, uv, 0).rgb;
    }

    float2 mbVel    = gCineParams2.xy;
    bool hasMotion  = (dot(mbVel, mbVel) > 1e-7f);
    bool dofApplied = false;

    if (cocPx > 0.35f) {
        dofApplied = true;
        float dofBlend   = smoothstep(0.35f, 1.85f, cocPx);
        int   dofMethod  = (int)(gCineParams3.x + 0.5f);
        float blades     = gCineParams3.y;
        bool  depthAware = (gCineParams3.z > 0.5f);
        int   dofSamples = clamp((int)gQualityParams.z, 8, 64);
        if (dofMethod == 2) {
            dofSamples = min(dofSamples, 12);
        }

        float squeeze  = max(gCineParams0.w, 1.0f);
        float boost    = gCineParams1.z;
        float depthEps = max(linearZ * 0.03f, 0.05f);

        float3 dofAccum  = scene;
        float  dofWeight = 1.0f;
        [loop]
        for (int i = 0; i < dofSamples; ++i) {
            float2 disk = VogelDiskSample(i, dofSamples, phi);
            if (dofMethod == 1) {
                float theta = atan2(disk.y, disk.x);
                disk *= PolygonRadiusScale(theta, blades);
            }

            float tapDistPx = length(disk) * cocPx;
            disk.x /= squeeze;

            float2 mbOffset = float2(0.0f, 0.0f);
            if (hasMotion) {
                float mbT = frac(ign + (float)i * 0.75487766f) - 0.5f;
                mbOffset = mbVel * mbT;
            }

            float2 sUV = clamp(uv + disk * cocPx * gScreenParams.xy + mbOffset, float2(0.001f, 0.001f), float2(0.999f, 0.999f));

            float depthW = 1.0f;
            if (depthAware) {
                float sRawDepth = gSceneDepth.SampleLevel(gLinearClamp, sUV, 0);
                float sLinearZ  = (sRawDepth > 0.0005f) ? LinearizeDepth(sRawDepth, gCineParams1.x, gCineParams1.y) : gCineParams1.y;
                if (sLinearZ < linearZ - depthEps) {
                    // Closer foreground sample: only contribute if its own CoC physically reaches this pixel
                    float sCocPx = (sRawDepth > 0.0005f)
                        ? ComputeCoCPx(sLinearZ, focusDist, gCineParams0.y, gScreenParams.y, gCineParams0.z)
                        : 0.0f;
                    float fgReach = saturate((sCocPx - tapDistPx + 0.5f) / max(sCocPx * 0.55f, 1.0f));
                    depthW = fgReach * fgReach * 0.65f;
                } else if (sLinearZ > linearZ + depthEps) {
                    // Farther background sample: prevent bright background/floor from bleeding into foreground silhouettes
                    float bgSoft = smoothstep(1.25f, 6.0f, cocPx) * saturate(1.0f - tapDistPx / max(cocPx * 1.15f, 1.0f));
                    depthW = bgSoft * 0.35f;
                }
            }

            if (depthW <= 0.001f) {
                continue;
            }

            float3 sCol = gSceneColor.SampleLevel(gLinearClamp, sUV, 0).rgb;
            float  w = depthW;
            if (dofMethod == 2) {
                w *= exp(-dot(disk, disk) * 2.5f);
            } else {
                // Soft outer taper prevents sparse 16-tap ghost rings; bounded highlight boost prevents white blowout
                float edgeTaper = lerp(1.0f, 0.45f, saturate(dot(disk, disk)));
                float sLum = dot(sCol, float3(0.2126f, 0.7152f, 0.0722f));
                float hl = saturate((sLum - 0.85f) / 2.5f);
                w *= edgeTaper * (1.0f + hl * boost * 1.5f);
            }

            dofAccum  += sCol * w;
            dofWeight += w;
        }
        scene = lerp(scene, dofAccum / dofWeight, dofBlend);
    }

    if (!dofApplied && hasMotion) {
        int mbSamples = clamp((int)gQualityParams.w, 4, 24);
        float3 mbAccum = scene;
        [loop]
        for (int i = 1; i < mbSamples; ++i) {
            float t = ((float)i / (float)(mbSamples - 1)) - 0.5f;
            float2 sUV = clamp(uv + mbVel * t, float2(0.001f, 0.001f), float2(0.999f, 0.999f));
            mbAccum += gSceneColor.SampleLevel(gLinearClamp, sUV, 0).rgb;
        }
        scene = mbAccum / (float)mbSamples;
    }

    float3 gi = (gFrameParams.w != 0u && rawDepth > 0.0005f) ? SampleBilateralGI(uv, linearZ) : float3(0.0f, 0.0f, 0.0f);
    if (gFrameParams.w != 0u && gFrameParams.z != 0u) {
        return float4(saturate(gi * gScreenParams.w * 1.5f), 1.0f);
    }

    float3 color = (scene + gi * gScreenParams.w * 0.35f * lerp(0.35f, 1.0f, aoFactor)) * aoFactor;

    if (gPostParams2.z < 0.5f) {
        return float4(saturate(color), 1.0f);
    }

    float bloomInt = gPostParams0.y;
    if (bloomInt > 0.001f) {
        int sampleCount = clamp((int)gQualityParams.x, 8, 64);
        float thresh = gPostParams0.z;
        float radiusPx = max(gPostParams2.w, 0.5f) * 4.5f;

        float3 bloomAccum = ExtractBright(scene, thresh);
        float  weightSum  = 1.0f;
        [loop]
        for (int i = 0; i < sampleCount; ++i) {
            float2 disk = VogelDiskSample(i, sampleCount, phi);
            float dist2 = dot(disk, disk);
            float w = exp(-dist2 * 2.4f);
            float2 sampleUV = clamp(uv + disk * radiusPx * gScreenParams.xy, float2(0.001f, 0.001f), float2(0.999f, 0.999f));
            float3 s = gSceneColor.SampleLevel(gLinearClamp, sampleUV, 0).rgb;
            bloomAccum += ExtractBright(s, thresh) * w;
            weightSum  += w;
        }
        color += (bloomAccum / weightSum) * bloomInt;
    }

    color *= gPostParams0.x;
    int tmMode = (int)(gPostParams0.w + 0.5f);
    if (tmMode == 1) {
        color = ACESFilmic(color);
    } else if (tmMode == 2) {
        color = AgXFilmic(color, false);
    } else if (tmMode == 3) {
        color = AgXFilmic(color, true);
    } else {
        color = saturate(color);
    }

    float temp = gPostParams2.x;
    color.r *= (1.0f + temp * 0.18f);
    color.b *= (1.0f - temp * 0.18f);

    float contrast = gPostParams1.z;
    color = saturate((color - 0.5f) * contrast + 0.5f);

    float sat = gPostParams1.y;
    float luma = dot(color, float3(0.2126f, 0.7152f, 0.0722f));
    color = saturate(lerp(float3(luma, luma, luma), color, sat));

    float vig = gPostParams1.x;
    if (vig > 0.001f) {
        float distSq = dot(centered, centered);
        color *= saturate(1.0f - distSq * vig * 2.6f);
    }

    float grain = gCineParams1.w;
    if (grain > 0.001f) {
        float n = InterleavedGradientNoise(input.pos.xy + float2((float)(gFrameParams.x & 255u) * 17.3f, (float)(gFrameParams.x & 127u) * 9.7f)) - 0.5f;
        color += n * grain * (1.0f - luma * 0.55f);
    }

    if (gCineParams2.w > 0.5f && rawDepth > 0.0005f) {
        float focusErr = abs(linearZ - focusDist) / max(focusDist, 0.5f);
        if (focusErr < 0.045f) {
            float peak = 1.0f - (focusErr / 0.045f);
            color = lerp(color, float3(0.15f, 1.0f, 0.45f), peak * 0.65f);
        }
    }

    float gamma = max(gPostParams2.y, 0.1f);
    color = pow(max(color, 0.0f), rcp(gamma));

    return float4(saturate(color), 1.0f);
}
)";

// Post-Process Anti-Aliasing Shader: FXAA 3.11, MLAA & SMAA 1x
inline constexpr const char* kPostProcessAAHLSL = R"(
cbuffer GiCB : register(b0) {
    float4 gScreenParams;  // x=invW, y=invH
    uint4  gFrameParams;
    float4 gPostParams0;
    float4 gPostParams1;
    float4 gPostParams2;
    uint4  gQualityParams;
    float4 gCineParams0;
    float4 gCineParams1;
    float4 gCineParams2;
    float4 gCineParams3;   // w=aaSharpness
    float4 gAoParams0;
    float4 gAoParams1;     // y=aaMode (1=FXAA, 2=MLAA, 3=SMAA), z=aaEdgeThreshold, w=aaSubpixelQuality
};

Texture2D<float4> gInputLDR    : register(t0);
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

float RgbLuma(float3 rgb) {
    return dot(rgb, float3(0.299f, 0.587f, 0.114f));
}

float3 SampleColor(float2 uv) {
    return gInputLDR.SampleLevel(gLinearClamp, saturate(uv), 0).rgb;
}

// 1. FXAA 3.11 Quality
float3 ApplyFXAA(float2 uv, float2 texel, float edgeThresh, float subpixQuality) {
    float3 rgbM  = SampleColor(uv);
    float3 rgbN  = SampleColor(uv + float2( 0.0f, -texel.y));
    float3 rgbS  = SampleColor(uv + float2( 0.0f,  texel.y));
    float3 rgbW  = SampleColor(uv + float2(-texel.x, 0.0f));
    float3 rgbE  = SampleColor(uv + float2( texel.x, 0.0f));

    float lumaM = RgbLuma(rgbM);
    float lumaN = RgbLuma(rgbN);
    float lumaS = RgbLuma(rgbS);
    float lumaW = RgbLuma(rgbW);
    float lumaE = RgbLuma(rgbE);

    float lumaMin = min(lumaM, min(min(lumaN, lumaS), min(lumaW, lumaE)));
    float lumaMax = max(lumaM, max(max(lumaN, lumaS), max(lumaW, lumaE)));
    float lumaRange = lumaMax - lumaMin;

    if (lumaRange < max(edgeThresh * 0.5f, lumaMax * edgeThresh)) {
        return rgbM;
    }

    float lumaNW = RgbLuma(SampleColor(uv + float2(-texel.x, -texel.y)));
    float lumaNE = RgbLuma(SampleColor(uv + float2( texel.x, -texel.y)));
    float lumaSW = RgbLuma(SampleColor(uv + float2(-texel.x,  texel.y)));
    float lumaSE = RgbLuma(SampleColor(uv + float2( texel.x,  texel.y)));

    float lumaNS = lumaN + lumaS;
    float lumaWE = lumaW + lumaE;
    float lumaCorners = (lumaNW + lumaNE + lumaSW + lumaSE);

    float subpixAvg = (2.0f * (lumaNS + lumaWE) + lumaCorners) / 12.0f;
    float subpixBlend = saturate(abs(subpixAvg - lumaM) / max(lumaRange, 1e-4f));
    subpixBlend = smoothstep(0.0f, 1.0f, subpixBlend);
    subpixBlend = subpixBlend * subpixBlend * subpixQuality;

    float edgeHorz = abs(-2.0f * lumaW + (lumaNW + lumaSW)) +
                     abs(-2.0f * lumaM + lumaNS) * 2.0f +
                     abs(-2.0f * lumaE + (lumaNE + lumaSE));
    float edgeVert = abs(-2.0f * lumaN + (lumaNW + lumaNE)) +
                     abs(-2.0f * lumaM + lumaWE) * 2.0f +
                     abs(-2.0f * lumaS + (lumaSW + lumaSE));
    bool isHorz = (edgeHorz >= edgeVert);

    float stepLen = isHorz ? texel.y : texel.x;
    float luma1 = isHorz ? lumaN : lumaW;
    float luma2 = isHorz ? lumaS : lumaE;
    float grad1 = abs(luma1 - lumaM);
    float grad2 = abs(luma2 - lumaM);
    bool is1Steeper = (grad1 >= grad2);
    float gradScaled = 0.25f * max(grad1, grad2);

    float lumaLocalAvg = 0.5f * ((is1Steeper ? luma1 : luma2) + lumaM);
    if (is1Steeper) stepLen = -stepLen;

    float2 currentUV = uv;
    if (isHorz) currentUV.y += stepLen * 0.5f;
    else        currentUV.x += stepLen * 0.5f;

    float2 offset = isHorz ? float2(texel.x, 0.0f) : float2(0.0f, texel.y);
    float2 uv1 = currentUV - offset;
    float2 uv2 = currentUV + offset;

    float end1 = RgbLuma(SampleColor(uv1)) - lumaLocalAvg;
    float end2 = RgbLuma(SampleColor(uv2)) - lumaLocalAvg;
    bool reached1 = abs(end1) >= gradScaled;
    bool reached2 = abs(end2) >= gradScaled;

    [unroll]
    for (int i = 0; i < 6; ++i) {
        if (!reached1) {
            uv1 -= offset * (1.0f + (float)i * 0.5f);
            end1 = RgbLuma(SampleColor(uv1)) - lumaLocalAvg;
            reached1 = abs(end1) >= gradScaled;
        }
        if (!reached2) {
            uv2 += offset * (1.0f + (float)i * 0.5f);
            end2 = RgbLuma(SampleColor(uv2)) - lumaLocalAvg;
            reached2 = abs(end2) >= gradScaled;
        }
        if (reached1 && reached2) break;
    }

    float dist1 = isHorz ? (uv.x - uv1.x) : (uv.y - uv1.y);
    float dist2 = isHorz ? (uv2.x - uv.x) : (uv2.y - uv.y);
    bool isDir1 = dist1 < dist2;
    float distFinal = min(dist1, dist2);
    float edgeLen = max(dist1 + dist2, 1e-5f);
    float pixelOffset = -distFinal / edgeLen + 0.5f;

    bool isLumaCenterSmaller = lumaM < lumaLocalAvg;
    bool correctVar = ((isDir1 ? end1 : end2) < 0.0f) != isLumaCenterSmaller;
    float finalOffset = correctVar ? pixelOffset : 0.0f;
    finalOffset = max(finalOffset, subpixBlend);

    float2 finalUV = uv;
    if (isHorz) finalUV.y += finalOffset * stepLen;
    else        finalUV.x += finalOffset * stepLen;

    return SampleColor(finalUV);
}

// 2. MLAA (Morphological Anti-Aliasing)
float3 ApplyMLAA(float2 uv, float2 texel, float edgeThresh) {
    float3 cM = SampleColor(uv);
    float3 cL = SampleColor(uv + float2(-texel.x, 0.0f));
    float3 cR = SampleColor(uv + float2( texel.x, 0.0f));
    float3 cT = SampleColor(uv + float2( 0.0f, -texel.y));
    float3 cB = SampleColor(uv + float2( 0.0f,  texel.y));

    float lM = RgbLuma(cM);
    float dL = abs(lM - RgbLuma(cL));
    float dR = abs(lM - RgbLuma(cR));
    float dT = abs(lM - RgbLuma(cT));
    float dB = abs(lM - RgbLuma(cB));

    float maxH = max(dT, dB);
    float maxV = max(dL, dR);
    if (max(maxH, maxV) < edgeThresh) {
        return cM;
    }

    bool horizEdge = (maxH >= maxV);
    float2 along = horizEdge ? float2(texel.x, 0.0f) : float2(0.0f, texel.y);
    float2 perp  = horizEdge ? float2(0.0f, (dT > dB ? -texel.y : texel.y)) : float2((dL > dR ? -texel.x : texel.x), 0.0f);

    int negSteps = 0;
    int posSteps = 0;
    [unroll]
    for (int i = 1; i <= 8; ++i) {
        float2 pNeg = uv - along * (float)i;
        float eNeg = abs(RgbLuma(SampleColor(pNeg)) - RgbLuma(SampleColor(pNeg + perp)));
        if (eNeg >= edgeThresh * 0.75f) negSteps = i;
        else break;
    }
    [unroll]
    for (int j = 1; j <= 8; ++j) {
        float2 pPos = uv + along * (float)j;
        float ePos = abs(RgbLuma(SampleColor(pPos)) - RgbLuma(SampleColor(pPos + perp)));
        if (ePos >= edgeThresh * 0.75f) posSteps = j;
        else break;
    }

    float span = (float)(negSteps + posSteps + 1);
    float posAlong = ((float)negSteps + 0.5f) / max(span, 1.0f);
    float morphWeight = saturate(0.5f - abs(posAlong - 0.5f)) * 0.85f;
    float3 neighborCol = SampleColor(uv + perp);
    return lerp(cM, neighborCol, morphWeight);
}

// 3. SMAA 1x (Subpixel Morphological Anti-Aliasing + Adaptive Sharpening)
float3 ApplySMAA(float2 uv, float2 texel, float edgeThresh, float subpixQuality, float sharpness) {
    float3 cM = SampleColor(uv);
    float3 cL = SampleColor(uv + float2(-texel.x, 0.0f));
    float3 cR = SampleColor(uv + float2( texel.x, 0.0f));
    float3 cT = SampleColor(uv + float2( 0.0f, -texel.y));
    float3 cB = SampleColor(uv + float2( 0.0f,  texel.y));

    float3 tL = abs(cM - cL); float dL = max(tL.r, max(tL.g, tL.b));
    float3 tR = abs(cM - cR); float dR = max(tR.r, max(tR.g, tR.b));
    float3 tT = abs(cM - cT); float dT = max(tT.r, max(tT.g, tT.b));
    float3 tB = abs(cM - cB); float dB = max(tB.r, max(tB.g, tB.b));

    float maxDelta = max(max(dL, dR), max(dT, dB));
    if (maxDelta < edgeThresh) {
        return cM;
    }

    float localMax = max(maxDelta, 1e-4f);
    float wH = (max(dT, dB) >= localMax * 0.5f) ? max(dT, dB) : 0.0f;
    float wV = (max(dL, dR) >= localMax * 0.5f) ? max(dL, dR) : 0.0f;

    bool horiz = (wH >= wV);
    float2 along = horiz ? float2(texel.x, 0.0f) : float2(0.0f, texel.y);
    float2 perp  = horiz ? float2(0.0f, (dT > dB ? -texel.y : texel.y)) : float2((dL > dR ? -texel.x : texel.x), 0.0f);

    int negLen = 0;
    int posLen = 0;
    [unroll]
    for (int i = 1; i <= 10; ++i) {
        float2 p = uv - along * (float)i;
        float3 d = abs(SampleColor(p) - SampleColor(p + perp));
        if (max(d.r, max(d.g, d.b)) >= edgeThresh * 0.65f) negLen = i;
        else break;
    }
    [unroll]
    for (int j = 1; j <= 10; ++j) {
        float2 p = uv + along * (float)j;
        float3 d = abs(SampleColor(p) - SampleColor(p + perp));
        if (max(d.r, max(d.g, d.b)) >= edgeThresh * 0.65f) posLen = j;
        else break;
    }

    float totalLen = (float)(negLen + posLen + 1);
    float u = ((float)negLen + 0.5f) / max(totalLen, 1.0f);
    float blend = saturate((0.5f - abs(u - 0.5f)) * (0.65f + 0.35f * subpixQuality));

    float3 blended = SampleColor(uv + perp * blend);

    if (sharpness > 0.001f) {
        float3 avg4 = 0.25f * (cL + cR + cT + cB);
        float3 detail = blended - avg4;
        blended = saturate(blended + detail * sharpness);
    }
    return blended;
}

float4 PSMain(VSOut input) : SV_TARGET {
    int aaMode = (int)(gAoParams1.y + 0.5f);
    float edgeThresh = clamp(gAoParams1.z, 0.015f, 0.30f);
    float subpixQ    = saturate(gAoParams1.w);
    float sharpness  = saturate(gCineParams3.w);

    float3 col;
    if (aaMode == 1) {
        col = ApplyFXAA(input.uv, gScreenParams.xy, edgeThresh, subpixQ);
    } else if (aaMode == 2) {
        col = ApplyMLAA(input.uv, gScreenParams.xy, edgeThresh);
    } else if (aaMode == 3) {
        col = ApplySMAA(input.uv, gScreenParams.xy, edgeThresh, subpixQ, sharpness);
    } else {
        col = SampleColor(input.uv);
    }
    return float4(saturate(col), 1.0f);
}
)";

} // namespace StrataEngine::ViewportShaders
