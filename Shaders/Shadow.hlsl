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
    float4   gUvAndMatParams; // w < 0 or > 1.5 encodes alphaCutoff for 2D sprite silhouette shadows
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
        float2 uv = input.uv * uvTiling + gUvTilingOffset.zw;
        float a = (gUvAndMatParams.z < -0.01f) ? gAlbedoMap.Sample(gPointClamp, uv).a : gAlbedoMap.Sample(gLinearWrap, uv).a;
        clip(a - alphaCutoff);
    }
}
