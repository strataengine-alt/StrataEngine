// =============================================================================
// StrataEngine - GPU Skinning Vertex Shader (HLSL, DX12 DXIL / Vulkan SPIR-V)
// Supports up to 4 bone influences per vertex via GlobalSkinningBuffer SSBO/SRV.
// =============================================================================

StructuredBuffer<float4x4> g_BoneMatrices : register(t0);

cbuffer SkinDrawCB : register(b0) {
    float4x4 g_Model;
    float4x4 g_ViewProj;
    uint     g_BoneOffset;
    uint3    g_Pad;
};

struct VSInput {
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float4 tangent  : TANGENT;   // xyz = tangent, w = bitangent sign
    float2 texCoord : TEXCOORD0;
    uint4  joints   : BLENDINDICES;
    float4 weights  : BLENDWEIGHT;
};

struct VSOutput {
    float4 position     : SV_POSITION;
    float3 worldPos     : TEXCOORD0;
    float3 worldNormal  : TEXCOORD1;
    float4 worldTangent : TEXCOORD2;
    float2 texCoord     : TEXCOORD3;
};

VSOutput VSMain(VSInput input) {
    VSOutput output;

    float4x4 skinMat =
        input.weights.x * g_BoneMatrices[g_BoneOffset + input.joints.x] +
        input.weights.y * g_BoneMatrices[g_BoneOffset + input.joints.y] +
        input.weights.z * g_BoneMatrices[g_BoneOffset + input.joints.z] +
        input.weights.w * g_BoneMatrices[g_BoneOffset + input.joints.w];

    float4 skinnedPos = mul(float4(input.position, 1.0f), skinMat);
    float4 worldPos   = mul(skinnedPos, g_Model);

    float3x3 normalMat  = mul((float3x3)skinMat, (float3x3)g_Model);
    output.worldNormal  = normalize(mul(input.normal, normalMat));
    output.worldTangent = float4(normalize(mul(input.tangent.xyz, normalMat)), input.tangent.w);
    output.worldPos     = worldPos.xyz;
    output.texCoord     = input.texCoord;
    output.position     = mul(worldPos, g_ViewProj);

    return output;
}
