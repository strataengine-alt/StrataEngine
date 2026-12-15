#pragma once

#include "Core/ECS.hpp"
#include "RHI/Device.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace StrataEngine::Physics {

class XPBDClothSystem {
public:
    struct ClothVertex {
        f32 pos[3];
        f32 normal[3];
        f32 uv[2];
    };
    static_assert(sizeof(ClothVertex) == 32, "ClothVertex must match 32-byte RHI InputLayout (POS+NORM+UV).");

    static void InitializeCloth(ClothComponent& cloth, const Vec3& origin) {
        cloth.particles.clear();
        cloth.constraints.clear();

        const u32 w = std::clamp(cloth.gridWidth, 2u, 32u);
        const u32 h = std::clamp(cloth.gridHeight, 2u, 32u);
        cloth.gridWidth = w;
        cloth.gridHeight = h;

        cloth.particles.resize(static_cast<size_t>(w) * h);
        for (u32 y = 0; y < h; ++y) {
            for (u32 x = 0; x < w; ++x) {
                auto& p = cloth.particles[static_cast<size_t>(y) * w + x];
                f32 lx = (static_cast<f32>(x) - static_cast<f32>(w - 1) * 0.5f) * cloth.spacing;
                f32 ly = -static_cast<f32>(y) * cloth.spacing;
                p.pos     = Vec3(origin.x + lx, origin.y + ly, origin.z);
                p.prevPos = p.pos;
                p.vel     = Vec3::Zero();
                p.invMass = (cloth.pinTopRow && y == 0) ? 0.0f : 1.0f;
            }
        }

        auto addConstraint = [&](u32 a, u32 b, f32 comp) {
            f32 rest = (cloth.particles[a].pos - cloth.particles[b].pos).Length();
            cloth.constraints.push_back({ a, b, rest, comp });
        };

        for (u32 y = 0; y < h; ++y) {
            for (u32 x = 0; x < w; ++x) {
                u32 idx = y * w + x;
                if (x + 1 < w) addConstraint(idx, idx + 1, cloth.compliance);
                if (y + 1 < h) addConstraint(idx, idx + w, cloth.compliance);
                // Restricciones diagonales (shear)
                if (x + 1 < w && y + 1 < h) {
                    addConstraint(idx, idx + w + 1, cloth.compliance * 2.0f);
                    addConstraint(idx + 1, idx + w, cloth.compliance * 2.0f);
                }
            }
        }

        // Crear buffers GPU dinámicos (doble cara + doble-buffer VB para evitar data race CPU/GPU)
        auto& gpu = RHI::GpuDevice::Get();
        for (u32 slot = 0; slot < RHI::GpuDevice::FRAME_COUNT; ++slot) {
            if (cloth.dynamicVBs[slot].Valid()) {
                gpu.DestroyBuffer(cloth.dynamicVBs[slot]);
                cloth.dynamicVBs[slot] = {};
            }
        }
        cloth.dynamicVB = {};
        if (cloth.dynamicIB.Valid()) {
            gpu.DestroyBuffer(cloth.dynamicIB);
            cloth.dynamicIB = {};
        }

        std::vector<u32> indices;
        indices.reserve(static_cast<size_t>(w - 1) * (h - 1) * 12);
        for (u32 y = 0; y < h - 1; ++y) {
            for (u32 x = 0; x < w - 1; ++x) {
                u32 i00 = y * w + x;
                u32 i10 = y * w + (x + 1);
                u32 i01 = (y + 1) * w + x;
                u32 i11 = (y + 1) * w + (x + 1);
                // Cara frontal
                indices.push_back(i00); indices.push_back(i01); indices.push_back(i10);
                indices.push_back(i10); indices.push_back(i01); indices.push_back(i11);
                // Cara trasera
                indices.push_back(i00); indices.push_back(i10); indices.push_back(i01);
                indices.push_back(i10); indices.push_back(i11); indices.push_back(i01);
            }
        }
        cloth.indexCount = static_cast<u32>(indices.size());

        RHI::BufferDesc vbDesc{
            cloth.particles.size() * sizeof(ClothVertex),
            sizeof(ClothVertex),
            RHI::BufferUsage::Vertex,
            RHI::CpuAccess::Write
        };
        for (u32 slot = 0; slot < RHI::GpuDevice::FRAME_COUNT; ++slot) {
            cloth.dynamicVBs[slot] = gpu.CreateBuffer(vbDesc);
        }
        cloth.dynamicVB = cloth.dynamicVBs[0];

        RHI::BufferDesc ibDesc{
            indices.size() * sizeof(u32),
            sizeof(u32),
            RHI::BufferUsage::Index,
            RHI::CpuAccess::None
        };
        cloth.dynamicIB = gpu.CreateBufferWithData(ibDesc, indices.data(), ibDesc.size);

        cloth.initialized = true;
    }

    static void DestroyClothBuffers(ClothComponent& cloth) noexcept {
        auto& gpu = RHI::GpuDevice::Get();
        if (!gpu.GetDevice()) return;
        for (u32 slot = 0; slot < RHI::GpuDevice::FRAME_COUNT; ++slot) {
            if (cloth.dynamicVBs[slot].Valid()) {
                gpu.DestroyBuffer(cloth.dynamicVBs[slot]);
                cloth.dynamicVBs[slot] = {};
            }
        }
        cloth.dynamicVB = {};
        if (cloth.dynamicIB.Valid()) {
            gpu.DestroyBuffer(cloth.dynamicIB);
            cloth.dynamicIB = {};
        }
        cloth.initialized = false;
    }

    static void StepAll(entt::registry* reg, f32 dt, bool isSimulating) noexcept {
        if (!reg) return;
        constexpr int kSubSteps = 4;
        const f32 subDt = std::clamp(dt, 0.001f, 0.033f) / static_cast<f32>(kSubSteps);
        auto& gpu = RHI::GpuDevice::Get();

        for (auto [entity, tr, cloth] : reg->view<TransformComponent, ClothComponent>().each()) {
            if (!cloth.enabled || (!isSimulating && !cloth.previewInEdit)) continue;

            Mat4 world = ComputeEntityWorldMatrix(*reg, entity);
            Vec3 origin(world.m[12], world.m[13], world.m[14]);

            if (!cloth.initialized || cloth.particles.size() != static_cast<size_t>(cloth.gridWidth) * cloth.gridHeight) {
                InitializeCloth(cloth, origin);
            }

            cloth.simTime += dt;
            const u32 w = cloth.gridWidth;
            const u32 h = cloth.gridHeight;

            for (int step = 0; step < kSubSteps; ++step) {
                // 1. Integración predictiva + anclaje al Transform de la entidad
                for (u32 y = 0; y < h; ++y) {
                    for (u32 x = 0; x < w; ++x) {
                        auto& p = cloth.particles[static_cast<size_t>(y) * w + x];
                        if (cloth.pinTopRow && y == 0) {
                            f32 lx = (static_cast<f32>(x) - static_cast<f32>(w - 1) * 0.5f) * cloth.spacing;
                            p.pos = Vec3(origin.x + lx, origin.y, origin.z);
                            p.prevPos = p.pos;
                            p.vel = Vec3::Zero();
                            p.invMass = 0.0f;
                            continue;
                        }
                        p.invMass = 1.0f;
                        p.prevPos = p.pos;

                        f32 gust = std::sin(cloth.simTime * 3.1f + static_cast<f32>(x) * 0.55f + static_cast<f32>(y) * 0.35f);
                        Vec3 windForce = cloth.wind + Vec3(gust * cloth.windTurbulence, gust * 0.35f, std::cos(cloth.simTime * 2.3f) * cloth.windTurbulence * 0.5f);
                        Vec3 accel = cloth.gravity + windForce;

                        p.vel = (p.vel + accel * subDt) * cloth.damping;
                        p.pos += p.vel * subDt;

                        // Colisión básica con el suelo (y = 0.05)
                        if (p.pos.y < 0.05f) {
                            p.pos.y = 0.05f;
                        }
                    }
                }

                // 2. Resolver restricciones de distancia XPBD
                const f32 invSubDtSq = 1.0f / (subDt * subDt);
                for (const auto& c : cloth.constraints) {
                    auto& pA = cloth.particles[c.idxA];
                    auto& pB = cloth.particles[c.idxB];
                    f32 wSum = pA.invMass + pB.invMass;
                    if (wSum <= 0.0f) continue;

                    Vec3 delta = pA.pos - pB.pos;
                    f32 len = delta.Length();
                    if (len <= 1e-5f) continue;

                    f32 alphaTilde = c.compliance * invSubDtSq;
                    f32 C = len - c.restLength;
                    f32 lambda = -C / (wSum + alphaTilde);
                    Vec3 corr = delta * (lambda / len);

                    if (pA.invMass > 0.0f) pA.pos += corr * pA.invMass;
                    if (pB.invMass > 0.0f) pB.pos -= corr * pB.invMass;
                }

                // 3. Actualizar velocidades XPBD
                for (auto& p : cloth.particles) {
                    if (p.invMass > 0.0f) {
                        p.vel = (p.pos - p.prevPos) * (1.0f / subDt);
                    }
                }
            }

            // 4. Recalcular normales suaves + UVs y subir al Vertex Buffer del frame actual (doble-buffer)
            const u32 frameSlot = gpu.GetCurrentFrameIndex() % RHI::GpuDevice::FRAME_COUNT;
            const RHI::Handle activeVB = cloth.dynamicVBs[frameSlot];
            if (activeVB.Valid()) {
                std::vector<ClothVertex> verts(cloth.particles.size());
                const f32 invW = (w > 1) ? (1.0f / static_cast<f32>(w - 1)) : 1.0f;
                const f32 invH = (h > 1) ? (1.0f / static_cast<f32>(h - 1)) : 1.0f;
                for (u32 y = 0; y < h; ++y) {
                    for (u32 x = 0; x < w; ++x) {
                        u32 idx = y * w + x;
                        const Vec3& pC = cloth.particles[idx].pos;
                        const Vec3& pL = cloth.particles[y * w + (x > 0 ? x - 1 : x)].pos;
                        const Vec3& pR = cloth.particles[y * w + (x + 1 < w ? x + 1 : x)].pos;
                        const Vec3& pU = cloth.particles[(y > 0 ? y - 1 : y) * w + x].pos;
                        const Vec3& pD = cloth.particles[(y + 1 < h ? y + 1 : y) * w + x].pos;

                        Vec3 n = (pR - pL).Cross(pD - pU);
                        if (n.Length() > 1e-5f) n = n.Normalized();
                        else n = Vec3(0.0f, 0.0f, 1.0f);

                        verts[idx].pos[0] = pC.x; verts[idx].pos[1] = pC.y; verts[idx].pos[2] = pC.z;
                        verts[idx].normal[0] = n.x; verts[idx].normal[1] = n.y; verts[idx].normal[2] = n.z;
                        verts[idx].uv[0] = static_cast<f32>(x) * invW;
                        verts[idx].uv[1] = static_cast<f32>(y) * invH;
                    }
                }

                if (void* ptr = gpu.MapBuffer(activeVB)) {
                    std::memcpy(ptr, verts.data(), verts.size() * sizeof(ClothVertex));
                    gpu.UnmapBuffer(activeVB);
                }

                cloth.dynamicVB = activeVB;
                // Vincular a MeshComponent para que ViewportPanel la dibuje con sombras y BRDF
                auto& mc = reg->get_or_emplace<MeshComponent>(entity);
                mc.mesh = activeVB;
                mc.indexBuffer = cloth.dynamicIB;
                mc.vertexCount = static_cast<u32>(verts.size());
                mc.indexCount = cloth.indexCount;
                mc.castShadow = true;
                mc.visible = true;
            }
        }
    }
};

} // namespace StrataEngine::Physics
