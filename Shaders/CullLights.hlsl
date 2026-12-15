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
