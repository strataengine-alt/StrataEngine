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
