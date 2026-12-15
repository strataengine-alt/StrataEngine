// CS_XPBD_Solve.hlsl — Solver XPBD Agnóstico de GPU (AMD / Intel / NVIDIA / iGPU)
// Fox-Strata v7 — Sin dependencia de CUDA

struct XPBDParticle {
    float3 pos;
    float  invMass;      // 0.0 = vértice anclado (pin)
    float3 prevPos;
    float  _pad0;
    float3 vel;
    float  _pad1;
};

struct DistanceConstraint {
    uint  idxA;
    uint  idxB;
    float restLength;
    float compliance;
};

struct CapsuleCollider {
    float3 pointA;
    float  radius;
    float3 pointB;
    float  _pad;
};

cbuffer XPBDCB : register(b0) {
    float3 g_GravityWind;
    float  g_SubStepDt;      // (1/60) / 4 sub-pasos = 0.00416 s
    uint   g_ParticleCount;
    uint   g_ConstraintCount;
    uint   g_CapsuleCount;
    float  g_Damping;
};

RWStructuredBuffer<XPBDParticle>     g_Particles   : register(u0);
StructuredBuffer<DistanceConstraint> g_Constraints : register(t0);
StructuredBuffer<CapsuleCollider>    g_Capsules    : register(t1);

[numthreads(64, 1, 1)]
void CSPredictAndCollide(uint3 tid : SV_DispatchThreadID) {
    uint idx = tid.x;
    if (idx >= g_ParticleCount) return;

    XPBDParticle p = g_Particles[idx];
    if (p.invMass <= 0.0f) return;

    p.prevPos = p.pos;
    p.vel     = (p.vel + g_GravityWind * g_SubStepDt) * g_Damping;
    p.pos    += p.vel * g_SubStepDt;

    for (uint c = 0; c < g_CapsuleCount; ++c) {
        CapsuleCollider cap = g_Capsules[c];
        float3 ab = cap.pointB - cap.pointA;
        float  t  = saturate(dot(p.pos - cap.pointA, ab) / max(dot(ab, ab), 1e-5f));
        float3 closest = cap.pointA + ab * t;
        float3 diff = p.pos - closest;
        float  dist = length(diff);
        if (dist < cap.radius && dist > 1e-5f) {
            p.pos = closest + (diff / dist) * cap.radius;
        }
    }
    g_Particles[idx] = p;
}

[numthreads(64, 1, 1)]
void CSSolveDistanceColorBatch(uint3 tid : SV_DispatchThreadID) {
    uint cIdx = tid.x;
    if (cIdx >= g_ConstraintCount) return;

    DistanceConstraint con = g_Constraints[cIdx];
    XPBDParticle pA = g_Particles[con.idxA];
    XPBDParticle pB = g_Particles[con.idxB];

    float wSum = pA.invMass + pB.invMass;
    if (wSum <= 0.0f) return;

    float3 delta = pA.pos - pB.pos;
    float  len   = length(delta);
    if (len <= 1e-5f) return;

    float alphaTilde = con.compliance / (g_SubStepDt * g_SubStepDt);
    float C          = len - con.restLength;
    float lambda     = -C / (wSum + alphaTilde);
    float3 corr      = (delta / len) * lambda;

    if (pA.invMass > 0.0f) g_Particles[con.idxA].pos = pA.pos + corr * pA.invMass;
    if (pB.invMass > 0.0f) g_Particles[con.idxB].pos = pB.pos - corr * pB.invMass;
}
