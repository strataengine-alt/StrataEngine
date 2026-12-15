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

cbuffer BakedGiCB : register(b1) {
    float4 gBakeBoundsMinAndEnabled;
    float4 gBakeBoundsMaxAndIntensity;
    uint4  gBakeGridDimsAndCount;
    float4 gBakeSkyZenithAndIntensity;
    float4 gBakeSkyHorizonAndSpecOcc;
    float4 gBakeGroundAndChebyshev;
    float4 gBakeSunBounceColorAndAmt;
    float4 gBakeSunDirAndDisk;
    float4 gBakeFogParams0;
    float4 gBakeFogParams1;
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

float Hash31(float3 p) {
    p = frac(p * float3(0.1031f, 0.1030f, 0.0973f));
    p += dot(p, p.yxz + 33.33f);
    return frac((p.x + p.y) * p.z);
}

float HenyeyGreenstein(float cosTheta, float g) {
    float g2 = g * g;
    float denom = max(1.0f + g2 - 2.0f * g * cosTheta, 0.001f);
    return (1.0f - g2) / (4.0f * PI * pow(denom, 1.5f));
}

float3 EvaluatePhysicalAtmosphere(float3 rayDir) {
    float3 sunDir  = normalize(gBakeSunDirAndDisk.xyz);
    float  sunDisk = gBakeSunDirAndDisk.w;
    float  cosSun  = dot(rayDir, sunDir);
    float  sunElev = sunDir.y;

    // 1. Rayleigh zenith-to-horizon physical scattering curve
    float horizonT = pow(1.0f - saturate(rayDir.y), 3.2f);
    float3 skyCol  = lerp(gBakeSkyZenithAndIntensity.rgb, gBakeSkyHorizonAndSpecOcc.rgb, horizonT);

    // 2. Warm atmospheric horizon band when sun is near horizon (Golden Hour / Dawn)
    float sunsetFactor = saturate(1.0f - abs(sunElev - 0.08f) * 3.5f) * step(-0.18f, sunElev);
    float sunAzimuthGlow = pow(saturate(cosSun * 0.5f + 0.5f), 4.0f);
    skyCol += gBakeSunBounceColorAndAmt.rgb * (sunsetFactor * horizonT * sunAzimuthGlow * 0.85f);

    // 3. Mie forward-scattering solar halo + crisp HDR solar disk
    float dayVis = smoothstep(-0.08f, 0.10f, sunElev);
    float miePhase = HenyeyGreenstein(cosSun, 0.82f);
    skyCol += gBakeSunBounceColorAndAmt.rgb * (miePhase * 0.35f * dayVis);

    float diskMask = smoothstep(0.99935f, 0.99975f, cosSun);
    skyCol += gBakeSunBounceColorAndAmt.rgb * (diskMask * sunDisk * dayVis);

    // 4. Subtle procedural night starfield (visible above horizon at night)
    float nightFactor = smoothstep(0.05f, -0.18f, sunElev) * saturate(rayDir.y * 4.0f);
    if (nightFactor > 0.01f && gBakeFogParams1.w > 0.01f) {
        float3 cell = floor(rayDir * 280.0f);
        float h = Hash31(cell);
        float star = smoothstep(0.9955f, 0.9995f, h);
        skyCol += float3(0.75f, 0.85f, 1.0f) * (star * nightFactor * gBakeFogParams1.w * 2.2f);
    }

    // 5. Lower hemisphere smooth blend into ground bounce color
    if (rayDir.y < 0.0f) {
        float groundT = saturate(-rayDir.y * 5.0f);
        skyCol = lerp(gBakeSkyHorizonAndSpecOcc.rgb * 0.85f, gBakeGroundAndChebyshev.rgb, groundT);
    }

    return max(skyCol, 0.0f);
}

float4 PSMain(VSOut input) : SV_TARGET {
    float2 ndc = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);
    float aspect     = gCameraPosAndMode.w;
    float tanHalfFov = gCamForwardAndNear.w;
    float3 camRight   = gCameraPosAndMode.xyz;
    float3 camForward = gCamForwardAndNear.xyz;
    float3 camUp      = gGlobalParams.xyz;

    float3 rayDir = normalize(camForward + camRight * (ndc.x * aspect * tanHalfFov) + camUp * (ndc.y * tanHalfFov));

    if (gEnvParams.w > 0.5f) {
        float2 envUV = DirToEquirectUV(rayDir, gEnvParams.y);
        float3 hdrCol = gEnvHdrMap.SampleLevel(gLinearClamp, envUV, 0).rgb * gEnvParams.x;
        return float4(max(hdrCol, 0.0f), 1.0f);
    }

    return float4(EvaluatePhysicalAtmosphere(rayDir), 1.0f);
}
