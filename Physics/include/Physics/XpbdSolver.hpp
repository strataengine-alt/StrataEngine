#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace StrataEngine::Physics {

// Paper #4: XPBD — Extended Position Based Dynamics
// Macklin, Müller, Chentanez (ETH Zürich / NVIDIA, ACM SIGGRAPH MIG 2016)
// Unconditionally stable, framerate- and iteration-independent compliant physics solver
// for cloth, capes, ropes, cables, hair strands, and soft-body secondary motion.

struct XpbdCapsuleCollider {
    Vec3 a      = Vec3::Zero();
    Vec3 b      = Vec3(0.0f, 1.0f, 0.0f);
    f32  radius = 0.12f;
};

struct XpbdBendingConstraint {
    u32 i0 = 0;
    u32 i1 = 0;
    f32 restLen    = 0.25f;
    f32 compliance = 0.004f; // Softer compliance than stretch for natural fabric folding
    f32 lambda     = 0.0f;
};

class XpbdSolver {
public:
    // Step a ClothComponent using true XPBD (substeps + Lagrange multipliers + physical compliance alpha = 1/k)
    static void StepCloth(
        ClothComponent& cloth,
        f32 dt,
        u32 substeps = 4u,
        f32 groundY = 0.0f,
        const std::vector<XpbdCapsuleCollider>* boneColliders = nullptr) noexcept
    {
        if (!cloth.enabled || cloth.particles.empty() || dt <= 1e-6f) return;

        const u32 safeSubsteps = std::clamp(substeps, 1u, 12u);
        const f32 h  = std::min(dt, 0.0333f) / static_cast<f32>(safeSubsteps);
        const f32 h2 = h * h;
        const f32 damp = std::pow(std::clamp(cloth.damping, 0.85f, 1.0f), 1.0f / static_cast<f32>(safeSubsteps));
        const f32 alphaTilde = std::max(0.0f, cloth.compliance) / std::max(1e-8f, h2);

        const size_t pCount = cloth.particles.size();
        const size_t cCount = cloth.constraints.size();
        std::vector<f32> lambdas(cCount, 0.0f);

        for (u32 sub = 0; sub < safeSubsteps; ++sub) {
            cloth.simTime += h;
            const f32 windWave = 1.0f + 0.35f * std::sin(cloth.simTime * 2.4f);

            // 1. Predict positions with gravity + turbulent aerodynamic wind
            for (size_t i = 0; i < pCount; ++i) {
                auto& p = cloth.particles[i];
                if (p.invMass <= 0.0f) {
                    p.prevPos = p.pos;
                    continue;
                }
                const f32 turb = std::sin(cloth.simTime * 3.7f + p.pos.x * 2.3f + p.pos.z * 1.9f) * cloth.windTurbulence;
                const Vec3 acc = cloth.gravity + cloth.wind * windWave + Vec3(turb * 0.25f, 0.0f, turb * 0.25f);
                p.vel = (p.vel + acc * h) * damp;
                p.prevPos = p.pos;
                p.pos = p.pos + p.vel * h;
            }

            // Reset Lagrange multipliers per substep (XPBD Eq. 18)
            std::fill(lambdas.begin(), lambdas.end(), 0.0f);

            // 2. Solve compliant distance constraints via Gauss-Seidel XPBD
            for (size_t c = 0; c < cCount; ++c) {
                const auto& con = cloth.constraints[c];
                if (con.a >= pCount || con.b >= pCount) continue;
                auto& pa = cloth.particles[con.a];
                auto& pb = cloth.particles[con.b];
                const f32 wSum = pa.invMass + pb.invMass;
                if (wSum <= 1e-8f) continue;

                const Vec3 delta = pa.pos - pb.pos;
                const f32 len = delta.Length();
                if (len <= 1e-6f) continue;

                const f32 C = len - con.restLength;
                const f32 dLambda = (-C - alphaTilde * lambdas[c]) / (wSum + alphaTilde);
                lambdas[c] += dLambda;

                const Vec3 corr = delta * (dLambda / len);
                if (pa.invMass > 0.0f) pa.pos = pa.pos + corr * pa.invMass;
                if (pb.invMass > 0.0f) pb.pos = pb.pos - corr * pb.invMass;
            }

            // 3. Ground plane + optional rigged character bone-capsule collision constraints
            for (size_t i = 0; i < pCount; ++i) {
                auto& p = cloth.particles[i];
                if (p.invMass <= 0.0f) continue;
                if (p.pos.y < groundY + 0.01f) {
                    p.pos.y = groundY + 0.01f;
                }
                if (boneColliders) {
                    for (const auto& cap : *boneColliders) {
                        const Vec3 ab = cap.b - cap.a;
                        const f32 abLen2 = ab.x * ab.x + ab.y * ab.y + ab.z * ab.z;
                        const f32 t = (abLen2 > 1e-6f)
                            ? std::clamp(((p.pos.x - cap.a.x) * ab.x + (p.pos.y - cap.a.y) * ab.y + (p.pos.z - cap.a.z) * ab.z) / abLen2, 0.0f, 1.0f)
                            : 0.0f;
                        const Vec3 closest = cap.a + ab * t;
                        const Vec3 diff = p.pos - closest;
                        const f32 dist = diff.Length();
                        if (dist < cap.radius && dist > 1e-6f) {
                            p.pos = closest + diff * (cap.radius / dist);
                        }
                    }
                }
            }

            // 4. Derive XPBD velocities from constrained position delta
            const f32 invH = 1.0f / std::max(1e-6f, h);
            for (size_t i = 0; i < pCount; ++i) {
                auto& p = cloth.particles[i];
                if (p.invMass <= 0.0f) {
                    p.vel = Vec3::Zero();
                    continue;
                }
                p.vel = (p.pos - p.prevPos) * invH;
            }
        }
    }
};

} // namespace StrataEngine::Physics
