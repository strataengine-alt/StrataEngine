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

float4 PSMain(PSIn input) : SV_TARGET {
    return float4(input.color, 1.0f);
}
