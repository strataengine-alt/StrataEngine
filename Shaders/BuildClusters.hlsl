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
