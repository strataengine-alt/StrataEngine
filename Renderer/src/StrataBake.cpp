#include "Renderer/Baking/StrataBake.hpp"
#include "Core/JobSystem.hpp"
#include "RHI/Device.hpp"
#include "Renderer/CWBVHBuilder.hpp"
#include "Renderer/OpenWorld/AtmosphereSettings.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numeric>

namespace StrataEngine::Renderer {

namespace {

constexpr f32 kPi = 3.14159265359f;

struct BakeTriangle {
    Vec3 v0, v1, v2;
    Vec3 normal;
    Vec3 centroid;
    Vec3 albedo;
    Vec3 emissive;
};

struct BakeLight {
    LightComponent::Type type = LightComponent::Type::Point;
    Vec3 posOrDir = Vec3(0.0f, 5.0f, 0.0f);
    Vec3 color = Vec3::One();
    f32  intensity = 1.0f;
    f32  radius = 10.0f;
};

struct BvhNode {
    Vec3 bmin = Vec3( 1e30f,  1e30f,  1e30f);
    Vec3 bmax = Vec3(-1e30f, -1e30f, -1e30f);
    u32  leftFirst = 0;
    u32  triCount  = 0;
};

struct RayHit {
    f32 t = 1e30f;
    u32 triIdx = 0xFFFFFFFFu;
};

inline Vec3 MinV(const Vec3& a, const Vec3& b) noexcept {
    return Vec3(std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z));
}
inline Vec3 MaxV(const Vec3& a, const Vec3& b) noexcept {
    return Vec3(std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z));
}

inline Vec3 TransformPoint(const Mat4& m, const Vec3& p) noexcept {
    return Vec3(
        m.m[0] * p.x + m.m[4] * p.y + m.m[8]  * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9]  * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]
    );
}

inline u32 XorShift32(u32& state) noexcept {
    u32 x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
}

inline f32 Rand01(u32& state) noexcept {
    return static_cast<f32>(XorShift32(state) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

inline Vec3 SampleCosineHemisphere(const Vec3& n, u32& rng) noexcept {
    const f32 u1 = Rand01(rng);
    const f32 u2 = Rand01(rng);
    const f32 r = std::sqrt(u1);
    const f32 phi = 2.0f * kPi * u2;
    const f32 x = r * std::cos(phi);
    const f32 y = r * std::sin(phi);
    const f32 z = std::sqrt(std::max(0.0f, 1.0f - u1));

    const Vec3 up = (std::abs(n.y) < 0.99f) ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(1.0f, 0.0f, 0.0f);
    const Vec3 t = up.Cross(n).Normalized();
    const Vec3 b = n.Cross(t);
    return (t * x + b * y + n * z).Normalized();
}

inline Vec3 FibonacciSphereDir(u32 i, u32 n, f32 jitterPhi, f32 jitterZ) noexcept {
    const f32 goldenRatio = 1.61803398875f;
    const f32 y = std::clamp(1.0f - 2.0f * (static_cast<f32>(i) + jitterZ) / static_cast<f32>(n), -1.0f, 1.0f);
    const f32 r = std::sqrt(std::max(0.0f, 1.0f - y * y));
    const f32 theta = 2.0f * kPi * (static_cast<f32>(i) / goldenRatio + jitterPhi);
    return Vec3(std::cos(theta) * r, y, std::sin(theta) * r);
}

class BakeBVH {
public:
    std::vector<BakeTriangle> tris;
    std::vector<u32>          triIndices;
    std::vector<BvhNode>      nodes;
    CWBVHRaycaster            tinyBvhAccel;

    void Build() {
        const u32 n = static_cast<u32>(tris.size());
        triIndices.resize(n);
        std::iota(triIndices.begin(), triIndices.end(), 0u);
        nodes.clear();
        if (n == 0) return;

        // If the optional tinybvh plugin is enabled, accelerate StrataBake raytracing with SAH-binned tinybvh
        std::vector<Vec3> rawVerts;
        rawVerts.reserve(static_cast<size_t>(n) * 3u);
        for (const auto& t : tris) {
            rawVerts.push_back(t.v0);
            rawVerts.push_back(t.v1);
            rawVerts.push_back(t.v2);
        }
        if (tinyBvhAccel.Build(rawVerts)) {
            return;
        }

        nodes.reserve(static_cast<size_t>(n) * 2u);
        nodes.emplace_back();
        nodes[0].leftFirst = 0;
        nodes[0].triCount  = n;
        UpdateBounds(0);
        Subdivide(0);
    }

    bool IntersectRay(const Vec3& orig, const Vec3& dir, f32 maxT, RayHit& outHit) const noexcept {
        if (tinyBvhAccel.IsReady()) {
            f32 tHit = maxT;
            u32 triIdx = 0xFFFFFFFFu;
            if (tinyBvhAccel.IntersectRay(orig, dir, maxT, tHit, triIdx) && triIdx < tris.size()) {
                outHit.t = tHit;
                outHit.triIdx = triIdx;
                return true;
            }
            return false;
        }
        if (nodes.empty()) return false;
        const Vec3 invDir(
            std::abs(dir.x) > 1e-8f ? 1.0f / dir.x : 1e30f,
            std::abs(dir.y) > 1e-8f ? 1.0f / dir.y : 1e30f,
            std::abs(dir.z) > 1e-8f ? 1.0f / dir.z : 1e30f
        );

        outHit.t = maxT;
        outHit.triIdx = 0xFFFFFFFFu;

        u32 stack[64];
        int sp = 0;
        stack[sp++] = 0u;

        while (sp > 0) {
            const BvhNode& node = nodes[stack[--sp]];
            if (!IntersectAABB(orig, invDir, node.bmin, node.bmax, outHit.t)) continue;

            if (node.triCount > 0) {
                for (u32 i = 0; i < node.triCount; ++i) {
                    const u32 idx = triIndices[node.leftFirst + i];
                    f32 hitT = outHit.t;
                    if (IntersectTri(orig, dir, tris[idx], hitT) && hitT < outHit.t) {
                        outHit.t = hitT;
                        outHit.triIdx = idx;
                    }
                }
            } else {
                const u32 left  = node.leftFirst;
                const u32 right = left + 1u;
                if (sp + 2 < 64) {
                    stack[sp++] = left;
                    stack[sp++] = right;
                }
            }
        }
        return outHit.triIdx != 0xFFFFFFFFu;
    }

    bool IsOccluded(const Vec3& orig, const Vec3& dir, f32 maxT) const noexcept {
        if (nodes.empty()) return false;
        const Vec3 invDir(
            std::abs(dir.x) > 1e-8f ? 1.0f / dir.x : 1e30f,
            std::abs(dir.y) > 1e-8f ? 1.0f / dir.y : 1e30f,
            std::abs(dir.z) > 1e-8f ? 1.0f / dir.z : 1e30f
        );

        u32 stack[64];
        int sp = 0;
        stack[sp++] = 0u;

        while (sp > 0) {
            const BvhNode& node = nodes[stack[--sp]];
            if (!IntersectAABB(orig, invDir, node.bmin, node.bmax, maxT)) continue;

            if (node.triCount > 0) {
                for (u32 i = 0; i < node.triCount; ++i) {
                    const u32 idx = triIndices[node.leftFirst + i];
                    f32 hitT = maxT;
                    if (IntersectTri(orig, dir, tris[idx], hitT)) {
                        return true;
                    }
                }
            } else {
                if (sp + 2 < 64) {
                    stack[sp++] = node.leftFirst;
                    stack[sp++] = node.leftFirst + 1u;
                }
            }
        }
        return false;
    }

private:
    static bool IntersectAABB(const Vec3& orig, const Vec3& invDir, const Vec3& bmin, const Vec3& bmax, f32 maxT) noexcept {
        const f32 tx1 = (bmin.x - orig.x) * invDir.x;
        const f32 tx2 = (bmax.x - orig.x) * invDir.x;
        f32 tmin = std::min(tx1, tx2);
        f32 tmax = std::max(tx1, tx2);

        const f32 ty1 = (bmin.y - orig.y) * invDir.y;
        const f32 ty2 = (bmax.y - orig.y) * invDir.y;
        tmin = std::max(tmin, std::min(ty1, ty2));
        tmax = std::min(tmax, std::max(ty1, ty2));

        const f32 tz1 = (bmin.z - orig.z) * invDir.z;
        const f32 tz2 = (bmax.z - orig.z) * invDir.z;
        tmin = std::max(tmin, std::min(tz1, tz2));
        tmax = std::min(tmax, std::max(tz1, tz2));

        return tmax >= std::max(0.0f, tmin) && tmin < maxT;
    }

    static bool IntersectTri(const Vec3& orig, const Vec3& dir, const BakeTriangle& tri, f32& ioMaxT) noexcept {
        const Vec3 e1 = tri.v1 - tri.v0;
        const Vec3 e2 = tri.v2 - tri.v0;
        const Vec3 h  = dir.Cross(e2);
        const f32  a  = e1.Dot(h);
        if (std::abs(a) < 1e-7f) return false;

        const f32 f = 1.0f / a;
        const Vec3 s = orig - tri.v0;
        const f32 u = f * s.Dot(h);
        if (u < 0.0f || u > 1.0f) return false;

        const Vec3 q = s.Cross(e1);
        const f32 v = f * dir.Dot(q);
        if (v < 0.0f || u + v > 1.0f) return false;

        const f32 t = f * e2.Dot(q);
        if (t > 1e-4f && t < ioMaxT) {
            ioMaxT = t;
            return true;
        }
        return false;
    }

    void UpdateBounds(u32 nodeIdx) {
        BvhNode& node = nodes[nodeIdx];
        node.bmin = Vec3( 1e30f,  1e30f,  1e30f);
        node.bmax = Vec3(-1e30f, -1e30f, -1e30f);
        for (u32 i = 0; i < node.triCount; ++i) {
            const auto& tri = tris[triIndices[node.leftFirst + i]];
            node.bmin = MinV(node.bmin, MinV(tri.v0, MinV(tri.v1, tri.v2)));
            node.bmax = MaxV(node.bmax, MaxV(tri.v0, MaxV(tri.v1, tri.v2)));
        }
    }

    void Subdivide(u32 nodeIdx) {
        const u32 triCount = nodes[nodeIdx].triCount;
        if (triCount <= 4u) return;

        const Vec3 extent = nodes[nodeIdx].bmax - nodes[nodeIdx].bmin;
        int axis = 0;
        if (extent.y > extent.x) axis = 1;
        if (extent.z > (axis == 0 ? extent.x : extent.y)) axis = 2;

        const f32 splitPos = (axis == 0) ? (nodes[nodeIdx].bmin.x + extent.x * 0.5f)
                           : (axis == 1) ? (nodes[nodeIdx].bmin.y + extent.y * 0.5f)
                                         : (nodes[nodeIdx].bmin.z + extent.z * 0.5f);

        u32 i = nodes[nodeIdx].leftFirst;
        u32 j = i + triCount - 1u;
        while (i <= j) {
            const Vec3& c = tris[triIndices[i]].centroid;
            const f32 val = (axis == 0) ? c.x : (axis == 1 ? c.y : c.z);
            if (val < splitPos) {
                ++i;
            } else {
                std::swap(triIndices[i], triIndices[j]);
                if (j == 0) break;
                --j;
            }
        }

        const u32 leftCount = i - nodes[nodeIdx].leftFirst;
        if (leftCount == 0u || leftCount == triCount) return;

        const u32 leftChildIdx  = static_cast<u32>(nodes.size());
        const u32 rightChildIdx = leftChildIdx + 1u;
        const u32 first = nodes[nodeIdx].leftFirst;
        nodes.emplace_back();
        nodes.emplace_back();

        nodes[leftChildIdx].leftFirst  = first;
        nodes[leftChildIdx].triCount   = leftCount;
        nodes[rightChildIdx].leftFirst = i;
        nodes[rightChildIdx].triCount  = triCount - leftCount;

        nodes[nodeIdx].leftFirst = leftChildIdx;
        nodes[nodeIdx].triCount  = 0u;

        UpdateBounds(leftChildIdx);
        UpdateBounds(rightChildIdx);
        Subdivide(leftChildIdx);
        Subdivide(rightChildIdx);
    }
};

void AppendUnitCube(const Mat4& world, const Vec3& albedo, const Vec3& emissive, std::vector<BakeTriangle>& outTris) {
    static const Vec3 p[8] = {
        { -0.5f, -0.5f,  0.5f }, {  0.5f, -0.5f,  0.5f }, {  0.5f,  0.5f,  0.5f }, { -0.5f,  0.5f,  0.5f },
        { -0.5f, -0.5f, -0.5f }, {  0.5f, -0.5f, -0.5f }, {  0.5f,  0.5f, -0.5f }, { -0.5f,  0.5f, -0.5f }
    };
    static const u32 idx[36] = {
        0,1,2, 0,2,3,  5,4,7, 5,7,6,  4,0,3, 4,3,7,
        1,5,6, 1,6,2,  3,2,6, 3,6,7,  4,5,1, 4,1,0
    };
    Vec3 wp[8];
    for (int i = 0; i < 8; ++i) wp[i] = TransformPoint(world, p[i]);
    for (int t = 0; t < 36; t += 3) {
        BakeTriangle bt{};
        bt.v0 = wp[idx[t + 0]];
        bt.v1 = wp[idx[t + 1]];
        bt.v2 = wp[idx[t + 2]];
        Vec3 n = (bt.v1 - bt.v0).Cross(bt.v2 - bt.v0);
        bt.normal = (n.Length() > 1e-6f) ? n.Normalized() : Vec3::Up();
        bt.centroid = (bt.v0 + bt.v1 + bt.v2) * (1.0f / 3.0f);
        bt.albedo = albedo;
        bt.emissive = emissive;
        outTris.push_back(bt);
    }
}

Vec3 EvaluateDirectLightingAtHit(
    const BakeBVH& bvh,
    const Vec3& hitPos,
    const Vec3& hitNormal,
    const std::vector<BakeLight>& lights,
    const StrataBakeConfig& cfg,
    f32& outSunVisibility) noexcept
{
    Vec3 direct = Vec3::Zero();
    const Vec3 shadowOrig = hitPos + hitNormal * 0.02f;

    // 1. Physical Sun contribution (tracks sun visibility for Time-of-Day bounce relighting)
    const Vec3 sunL = (cfg.sunDirection * -1.0f).Normalized();
    const f32 sunNdotL = std::max(0.0f, hitNormal.Dot(sunL));
    outSunVisibility = 0.0f;
    if (sunNdotL > 0.0f && !bvh.IsOccluded(shadowOrig, sunL, 500.0f)) {
        outSunVisibility = sunNdotL;
        direct += cfg.sunColor * (cfg.sunIntensity * sunNdotL);
    }

    // 2. Scene static/stationary lights
    for (const auto& l : lights) {
        if (l.type == LightComponent::Type::Directional) {
            const Vec3 L = (l.posOrDir * -1.0f).Normalized();
            const f32 ndl = std::max(0.0f, hitNormal.Dot(L));
            if (ndl > 0.0f && !bvh.IsOccluded(shadowOrig, L, 500.0f)) {
                direct += l.color * (l.intensity * ndl);
            }
        } else {
            const Vec3 toL = l.posOrDir - hitPos;
            const f32 dist = toL.Length();
            if (dist < 1e-4f || dist > l.radius) continue;
            const Vec3 L = toL * (1.0f / dist);
            const f32 ndl = std::max(0.0f, hitNormal.Dot(L));
            if (ndl <= 0.0f) continue;
            if (!bvh.IsOccluded(shadowOrig, L, dist - 0.04f)) {
                const f32 atten = std::clamp(1.0f - (dist / std::max(l.radius, 0.1f)), 0.0f, 1.0f);
                direct += l.color * (l.intensity * ndl * atten * atten / (1.0f + dist * dist * 0.25f));
            }
        }
    }
    return direct;
}

} // namespace

StrataBakeSystem& StrataBakeSystem::Get() noexcept {
    static StrataBakeSystem instance;
    return instance;
}

void StrataBakeSystem::EvaluateTimeOfDayColors(
    f32 hour,
    Vec3& outSkyZenith,
    Vec3& outSkyHorizon,
    Vec3& outGroundBounce,
    Vec3& outSunBounceTint,
    f32&  outSunElevationFactor) noexcept
{
    f32 h = std::fmod(hour, 24.0f);
    if (h < 0.0f) h += 24.0f;

    // Elevation angle: sunrise ~6:00, solar noon ~12:00, sunset ~18:00
    const f32 sunPhase = (h - 6.0f) / 12.0f * kPi;
    const f32 elev = std::sin(sunPhase); // -1 midnight .. +1 noon
    const f32 dayFactor = std::clamp(elev * 1.4f, 0.0f, 1.0f);
    const f32 goldenFactor = std::clamp(1.0f - std::abs(elev - 0.18f) * 3.2f, 0.0f, 1.0f) * (elev > -0.15f ? 1.0f : 0.0f);
    const f32 nightFactor = std::clamp(-elev * 2.2f, 0.0f, 1.0f);

    outSunElevationFactor = dayFactor;

    const Vec3 dayZenith(0.14f, 0.36f, 0.82f);
    const Vec3 dayHorizon(0.55f, 0.74f, 0.96f);
    const Vec3 goldenZenith(0.24f, 0.22f, 0.48f);
    const Vec3 goldenHorizon(1.00f, 0.48f, 0.22f);
    const Vec3 nightZenith(0.015f, 0.025f, 0.06f);
    const Vec3 nightHorizon(0.03f, 0.045f, 0.09f);

    auto lerp3 = [](const Vec3& a, const Vec3& b, f32 t) noexcept {
        return Vec3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
    };

    outSkyZenith  = lerp3(lerp3(nightZenith, dayZenith, dayFactor), goldenZenith, goldenFactor * 0.75f);
    outSkyHorizon = lerp3(lerp3(nightHorizon, dayHorizon, dayFactor), goldenHorizon, goldenFactor * 0.85f);
    outGroundBounce = lerp3(Vec3(0.02f, 0.025f, 0.04f), Vec3(0.22f, 0.19f, 0.16f), dayFactor + goldenFactor * 0.4f);

    const Vec3 noonSun(1.0f, 0.96f, 0.88f);
    const Vec3 goldenSun(1.0f, 0.56f, 0.24f);
    const Vec3 moonTint(0.12f, 0.18f, 0.32f);
    outSunBounceTint = lerp3(lerp3(noonSun, goldenSun, goldenFactor), moonTint, nightFactor);
}

bool StrataBakeSystem::BakeScene(entt::registry* registry, const BakeMeshResolver& meshResolver) {
    if (!registry) return false;
    if (isBaking_.exchange(true, std::memory_order_acq_rel)) return false;
    progress_.store(0.0f, std::memory_order_release);

    const auto startClock = std::chrono::steady_clock::now();

    BakeBVH bvh;
    std::vector<BakeLight> lights;

    Vec3 sceneMin( 1e30f,  1e30f,  1e30f);
    Vec3 sceneMax(-1e30f, -1e30f, -1e30f);
    bool hasGeo = false;

    // 1. Gather static scene geometry & lights
    for (auto [entity, tr] : registry->view<TransformComponent>().each()) {
        if (auto* tag = registry->try_get<TagComponent>(entity); tag && !tag->visible) continue;

        const Mat4 world = ComputeEntityWorldMatrix(*registry, entity);
        const Vec3 wPos(world.m[12], world.m[13], world.m[14]);

        if (const auto* lc = registry->try_get<LightComponent>(entity)) {
            BakeLight bl{};
            bl.type = lc->type;
            bl.color = lc->color;
            bl.intensity = lc->intensity;
            bl.radius = lc->radius;
            if (lc->type == LightComponent::Type::Directional) {
                Vec3 fwd(-world.m[8], -world.m[9], -world.m[10]);
                bl.posOrDir = (fwd.Length() > 1e-4f) ? fwd.Normalized() : Vec3(-0.4f, -0.8f, -0.4f);
            } else {
                bl.posOrDir = wPos;
            }
            lights.push_back(bl);
            continue;
        }

        if (registry->all_of<CameraComponent>(entity) || registry->all_of<AudioSourceComponent>(entity)) continue;
        if (auto* tag = registry->try_get<TagComponent>(entity); tag && tag->tag == "Group") continue;

        Vec3 albedo(0.75f, 0.75f, 0.75f);
        Vec3 emissive = Vec3::Zero();
        if (const auto* mat = registry->try_get<MaterialComponent>(entity)) {
            albedo = mat->albedo;
            emissive = mat->emissive * mat->emissiveIntensity;
        }

        bool addedCustom = false;
        if (const auto* mc = registry->try_get<MeshComponent>(entity)) {
            if (!mc->visible) continue;
            if (!mc->cpuVertices.empty() && mc->cpuIndices.size() >= 3) {
                for (size_t i = 0; i + 2 < mc->cpuIndices.size(); i += 3) {
                    const u32 i0 = mc->cpuIndices[i], i1 = mc->cpuIndices[i + 1], i2 = mc->cpuIndices[i + 2];
                    if (i0 >= mc->cpuVertices.size() || i1 >= mc->cpuVertices.size() || i2 >= mc->cpuVertices.size()) continue;
                    BakeTriangle bt{};
                    bt.v0 = TransformPoint(world, mc->cpuVertices[i0]);
                    bt.v1 = TransformPoint(world, mc->cpuVertices[i1]);
                    bt.v2 = TransformPoint(world, mc->cpuVertices[i2]);
                    Vec3 n = (bt.v1 - bt.v0).Cross(bt.v2 - bt.v0);
                    bt.normal = (n.Length() > 1e-6f) ? n.Normalized() : Vec3::Up();
                    bt.centroid = (bt.v0 + bt.v1 + bt.v2) * (1.0f / 3.0f);
                    bt.albedo = albedo;
                    bt.emissive = emissive;
                    bvh.tris.push_back(bt);
                }
                addedCustom = true;
            } else if (meshResolver && !mc->sourcePath.empty()) {
                BakeMeshInput resolved{};
                if (meshResolver(*mc, resolved) && !resolved.positions.empty() && resolved.indices.size() >= 3) {
                    for (size_t i = 0; i + 2 < resolved.indices.size(); i += 3) {
                        const u32 i0 = resolved.indices[i], i1 = resolved.indices[i + 1], i2 = resolved.indices[i + 2];
                        if (i0 >= resolved.positions.size() || i1 >= resolved.positions.size() || i2 >= resolved.positions.size()) continue;
                        BakeTriangle bt{};
                        bt.v0 = TransformPoint(world, resolved.positions[i0]);
                        bt.v1 = TransformPoint(world, resolved.positions[i1]);
                        bt.v2 = TransformPoint(world, resolved.positions[i2]);
                        Vec3 n = (bt.v1 - bt.v0).Cross(bt.v2 - bt.v0);
                        bt.normal = (n.Length() > 1e-6f) ? n.Normalized() : Vec3::Up();
                        bt.centroid = (bt.v0 + bt.v1 + bt.v2) * (1.0f / 3.0f);
                        bt.albedo = albedo;
                        bt.emissive = emissive;
                        bvh.tris.push_back(bt);
                    }
                    addedCustom = true;
                }
            }
        }

        if (!addedCustom) {
            AppendUnitCube(world, albedo, emissive, bvh.tris);
        }
    }

    for (const auto& tri : bvh.tris) {
        sceneMin = MinV(sceneMin, MinV(tri.v0, MinV(tri.v1, tri.v2)));
        sceneMax = MaxV(sceneMax, MaxV(tri.v0, MaxV(tri.v1, tri.v2)));
        hasGeo = true;
    }

    bvh.Build();

    const u32 gx = std::clamp(config_.gridX, 2u, 48u);
    const u32 gy = std::clamp(config_.gridY, 2u, 32u);
    const u32 gz = std::clamp(config_.gridZ, 2u, 48u);
    const u32 totalProbes = gx * gy * gz;
    const u32 spp = std::clamp(config_.samplesPerProbe, 16u, 1024u);
    const u32 maxBounces = std::clamp(config_.maxBounces, 1u, 5u);

    volume_.gridX = gx;
    volume_.gridY = gy;
    volume_.gridZ = gz;
    if (config_.autoFitBounds && hasGeo) {
        const Vec3 pad(config_.boundsPadding, config_.boundsPadding, config_.boundsPadding);
        volume_.boundsMin = sceneMin - pad;
        volume_.boundsMax = sceneMax + pad;
    } else {
        volume_.boundsMin = config_.customBoundsMin;
        volume_.boundsMax = config_.customBoundsMax;
    }
    volume_.probes.assign(totalProbes, BakedProbeGpu{});

    const Vec3 gridExtent = volume_.boundsMax - volume_.boundsMin;
    std::atomic<u32> completedProbes{ 0 };
    std::atomic<u64> totalRaysTraced{ 0 };

    // 2. Multi-threaded Offline Path Tracing across all 3D Volumetric Probes
    JobSystem::ParallelFor(totalProbes, 8u, [&](u32 begin, u32 end) {
        u64 localRays = 0;
        for (u32 idx = begin; idx < end; ++idx) {
            const u32 pz = idx / (gx * gy);
            const u32 rem = idx % (gx * gy);
            const u32 py = rem / gx;
            const u32 px = rem % gx;

            const f32 fx = (gx > 1) ? (static_cast<f32>(px) / static_cast<f32>(gx - 1)) : 0.5f;
            const f32 fy = (gy > 1) ? (static_cast<f32>(py) / static_cast<f32>(gy - 1)) : 0.5f;
            const f32 fz = (gz > 1) ? (static_cast<f32>(pz) / static_cast<f32>(gz - 1)) : 0.5f;
            Vec3 probePos(
                volume_.boundsMin.x + fx * gridExtent.x,
                volume_.boundsMin.y + fy * gridExtent.y,
                volume_.boundsMin.z + fz * gridExtent.z
            );

            u32 rng = (idx * 747796405u + 2891336453u) | 1u;

            // DDGI Probe Relocation (Majercik et al., JCGT 2019 §3.4):
            // If >25% of probe rays hit backfaces, nudge the probe out of the wall to prevent light leaking.
            {
                constexpr u32 kRelocRays = 16u;
                u32 backfaceHits = 0u;
                f32 closestBackDist = 1e30f;
                Vec3 closestBackDir = Vec3::Zero();
                for (u32 r = 0; r < kRelocRays; ++r) {
                    const Vec3 rDir = FibonacciSphereDir(r, kRelocRays, 0.25f, 0.5f);
                    RayHit rh{};
                    if (bvh.IntersectRay(probePos, rDir, 4.0f, rh)) {
                        const BakeTriangle& tri = bvh.tris[rh.triIdx];
                        if (tri.normal.Dot(rDir) > 0.0f) {
                            backfaceHits++;
                            if (rh.t < closestBackDist) {
                                closestBackDist = rh.t;
                                closestBackDir  = rDir;
                            }
                        }
                    }
                }
                if (backfaceHits * 4u > kRelocRays && closestBackDist < 2.5f) {
                    const f32 stepLimit = std::min({
                        gridExtent.x / std::max(1.0f, static_cast<f32>(gx - 1)),
                        gridExtent.y / std::max(1.0f, static_cast<f32>(gy - 1)),
                        gridExtent.z / std::max(1.0f, static_cast<f32>(gz - 1))
                    }) * 0.45f;
                    const f32 nudge = std::min(closestBackDist + 0.12f, stepLimit);
                    probePos = probePos + closestBackDir * nudge;
                }
            }

            Vec3 shL0 = Vec3::Zero();
            Vec3 shL1X = Vec3::Zero();
            Vec3 shL1Y = Vec3::Zero();
            Vec3 shL1Z = Vec3::Zero();
            Vec3 bentNormalAcc = Vec3::Zero();
            f32  skyVisAcc = 0.0f;
            f32  aoAcc = 0.0f;
            f32  sunTransferAcc = 0.0f;
            f32  distAcc = 0.0f;
            f32  distSqAcc = 0.0f;
            constexpr f32 kMaxChebyshevDist = 16.0f;
            constexpr f32 kAoRadius = 3.5f;

            for (u32 s = 0; s < spp; ++s) {
                const Vec3 rayDir = FibonacciSphereDir(s, spp, Rand01(rng), Rand01(rng));
                Vec3 orig = probePos;
                Vec3 dir  = rayDir;
                Vec3 throughput = Vec3::One();
                Vec3 bounceRadiance = Vec3::Zero();
                f32  sunBounceAccum = 0.0f;

                for (u32 bounce = 0; bounce < maxBounces; ++bounce) {
                    RayHit hit{};
                    localRays++;
                    if (!bvh.IntersectRay(orig, dir, 500.0f, hit)) {
                        if (bounce == 0) {
                            skyVisAcc += 1.0f;
                            aoAcc += 1.0f;
                            bentNormalAcc += rayDir;
                            distAcc += kMaxChebyshevDist;
                            distSqAcc += kMaxChebyshevDist * kMaxChebyshevDist;
                        } else {
                            // Sky light bouncing off geometry into the probe
                            bounceRadiance += Vec3(throughput.x * config_.skyColor.x,
                                                   throughput.y * config_.skyColor.y,
                                                   throughput.z * config_.skyColor.z) * 0.45f;
                        }
                        break;
                    }

                    const BakeTriangle& tri = bvh.tris[hit.triIdx];
                    Vec3 hitN = tri.normal;
                    if (hitN.Dot(dir) > 0.0f) hitN = hitN * -1.0f;
                    const Vec3 hitPos = orig + dir * hit.t;

                    if (bounce == 0) {
                        const f32 clampedD = std::min(hit.t, kMaxChebyshevDist);
                        distAcc += clampedD;
                        distSqAcc += clampedD * clampedD;
                        aoAcc += std::clamp(hit.t / kAoRadius, 0.0f, 1.0f);
                        if (hit.t > kAoRadius * 0.5f) {
                            bentNormalAcc += rayDir * std::clamp(hit.t / kAoRadius, 0.0f, 1.0f);
                        }
                    }

                    // Emissive contribution
                    bounceRadiance += Vec3(throughput.x * tri.emissive.x,
                                           throughput.y * tri.emissive.y,
                                           throughput.z * tri.emissive.z);

                    // Direct lighting at hit point (Next Event Estimation)
                    f32 hitSunVis = 0.0f;
                    const Vec3 direct = EvaluateDirectLightingAtHit(bvh, hitPos, hitN, lights, config_, hitSunVis);
                    localRays += 1u + static_cast<u64>(lights.size());

                    const Vec3 diffuseRefl = tri.albedo * (1.0f / kPi);
                    bounceRadiance += Vec3(
                        throughput.x * diffuseRefl.x * direct.x,
                        throughput.y * diffuseRefl.y * direct.y,
                        throughput.z * diffuseRefl.z * direct.z
                    ) * kPi;

                    const f32 albedoLuma = 0.2126f * tri.albedo.x + 0.7152f * tri.albedo.y + 0.0722f * tri.albedo.z;
                    sunBounceAccum += hitSunVis * albedoLuma * (bounce == 0 ? 1.0f : 0.45f);

                    // Prepare next bounce (cosine-weighted hemisphere -> cancels pi / pdf)
                    throughput = Vec3(throughput.x * tri.albedo.x, throughput.y * tri.albedo.y, throughput.z * tri.albedo.z);
                    orig = hitPos + hitN * 0.015f;
                    dir  = SampleCosineHemisphere(hitN, rng);
                }

                // Project incoming bounce radiance onto SH L0 + L1 basis
                shL0  += bounceRadiance;
                shL1X += bounceRadiance * rayDir.x;
                shL1Y += bounceRadiance * rayDir.y;
                shL1Z += bounceRadiance * rayDir.z;
                sunTransferAcc += sunBounceAccum;
            }

            const f32 invSpp = 1.0f / static_cast<f32>(spp);
            const f32 l1Scale = 1.5f * invSpp;
            Vec3 bentN = (bentNormalAcc.Length() > 1e-4f) ? bentNormalAcc.Normalized() : Vec3::Up();

            BakedProbeGpu& outP = volume_.probes[idx];
            outP.shL0AndSkyVis[0]      = shL0.x * invSpp;
            outP.shL0AndSkyVis[1]      = shL0.y * invSpp;
            outP.shL0AndSkyVis[2]      = shL0.z * invSpp;
            outP.shL0AndSkyVis[3]      = std::clamp(skyVisAcc * invSpp, 0.0f, 1.0f);

            outP.shL1XAndMeanDist[0]   = shL1X.x * l1Scale;
            outP.shL1XAndMeanDist[1]   = shL1X.y * l1Scale;
            outP.shL1XAndMeanDist[2]   = shL1X.z * l1Scale;
            outP.shL1XAndMeanDist[3]   = distAcc * invSpp;

            outP.shL1YAndMeanDistSq[0] = shL1Y.x * l1Scale;
            outP.shL1YAndMeanDistSq[1] = shL1Y.y * l1Scale;
            outP.shL1YAndMeanDistSq[2] = shL1Y.z * l1Scale;
            outP.shL1YAndMeanDistSq[3] = distSqAcc * invSpp;

            outP.shL1ZAndAO[0]         = shL1Z.x * l1Scale;
            outP.shL1ZAndAO[1]         = shL1Z.y * l1Scale;
            outP.shL1ZAndAO[2]         = shL1Z.z * l1Scale;
            outP.shL1ZAndAO[3]         = std::clamp(aoAcc * invSpp, 0.0f, 1.0f);

            outP.bentNormalAndSun[0]   = bentN.x;
            outP.bentNormalAndSun[1]   = bentN.y;
            outP.bentNormalAndSun[2]   = bentN.z;
            outP.bentNormalAndSun[3]   = std::clamp(sunTransferAcc * invSpp, 0.0f, 2.0f);
        }

        totalRaysTraced.fetch_add(localRays, std::memory_order_relaxed);
        const u32 done = completedProbes.fetch_add(end - begin, std::memory_order_relaxed) + (end - begin);
        progress_.store(static_cast<f32>(done) / static_cast<f32>(totalProbes), std::memory_order_release);
    });

    const auto endClock = std::chrono::steady_clock::now();
    stats_.totalTriangles = static_cast<u32>(bvh.tris.size());
    stats_.totalProbes    = totalProbes;
    stats_.totalRays      = totalRaysTraced.load(std::memory_order_relaxed);
    stats_.durationMs     = std::chrono::duration<f32, std::milli>(endClock - startClock).count();
    stats_.hasBakedData   = true;

    UploadToGpu();

    progress_.store(1.0f, std::memory_order_release);
    isBaking_.store(false, std::memory_order_release);
    return true;
}

bool StrataBakeSystem::UploadToGpu() {
    if (!volume_.Valid()) return false;
    auto& gpu = RHI::GpuDevice::Get();
    if (!gpu.GetDevice()) return false;

    if (probeBuffer_.Valid()) {
        gpu.DestroyBuffer(probeBuffer_);
        probeBuffer_ = {};
    }

    RHI::BufferDesc desc{};
    desc.size      = static_cast<u64>(volume_.probes.size() * sizeof(BakedProbeGpu));
    desc.stride    = sizeof(BakedProbeGpu);
    desc.usage     = RHI::BufferUsage::Storage;
    desc.cpuAccess = RHI::CpuAccess::None; // Resident in VRAM (D3D12_HEAP_TYPE_DEFAULT)

    probeBuffer_ = gpu.CreateBufferWithData(desc, volume_.probes.data(), desc.size);
    return probeBuffer_.Valid();
}

void StrataBakeSystem::ReleaseGpuResources() noexcept {
    if (probeBuffer_.Valid()) {
        auto& gpu = RHI::GpuDevice::Get();
        if (gpu.GetDevice()) gpu.DestroyBuffer(probeBuffer_);
        probeBuffer_ = {};
    }
}

bool StrataBakeSystem::SaveToFile(const std::string& path) const {
    if (!volume_.Valid() || path.empty()) return false;
    namespace fs = std::filesystem;
    fs::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
    }

    std::ofstream out(path, std::ios::binary);
    if (!out.is_open()) return false;

    const u8 magic[4] = { 'S', 'B', 'K', '1' };
    const u32 version = 1u;
    out.write(reinterpret_cast<const char*>(magic), 4);
    out.write(reinterpret_cast<const char*>(&version), sizeof(u32));
    out.write(reinterpret_cast<const char*>(&volume_.boundsMin), sizeof(Vec3));
    out.write(reinterpret_cast<const char*>(&volume_.boundsMax), sizeof(Vec3));
    out.write(reinterpret_cast<const char*>(&volume_.gridX), sizeof(u32));
    out.write(reinterpret_cast<const char*>(&volume_.gridY), sizeof(u32));
    out.write(reinterpret_cast<const char*>(&volume_.gridZ), sizeof(u32));
    out.write(reinterpret_cast<const char*>(volume_.probes.data()),
              static_cast<std::streamsize>(volume_.probes.size() * sizeof(BakedProbeGpu)));
    return out.good();
}

bool StrataBakeSystem::LoadFromFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;

    u8 magic[4]{};
    u32 version = 0;
    in.read(reinterpret_cast<char*>(magic), 4);
    in.read(reinterpret_cast<char*>(&version), sizeof(u32));
    if (!in.good() || magic[0] != 'S' || magic[1] != 'B' || magic[2] != 'K' || magic[3] != '1' || version != 1u) {
        return false;
    }

    BakedGiVolume loaded{};
    in.read(reinterpret_cast<char*>(&loaded.boundsMin), sizeof(Vec3));
    in.read(reinterpret_cast<char*>(&loaded.boundsMax), sizeof(Vec3));
    in.read(reinterpret_cast<char*>(&loaded.gridX), sizeof(u32));
    in.read(reinterpret_cast<char*>(&loaded.gridY), sizeof(u32));
    in.read(reinterpret_cast<char*>(&loaded.gridZ), sizeof(u32));

    const u64 count = static_cast<u64>(loaded.gridX) * loaded.gridY * loaded.gridZ;
    if (!in.good() || count == 0 || count > 262144ull) return false;

    loaded.probes.resize(static_cast<size_t>(count));
    in.read(reinterpret_cast<char*>(loaded.probes.data()),
            static_cast<std::streamsize>(count * sizeof(BakedProbeGpu)));
    if (!in.good()) return false;

    volume_ = std::move(loaded);
    stats_.totalProbes = static_cast<u32>(count);
    stats_.hasBakedData = true;
    return UploadToGpu();
}

BakedGiVolumeCB StrataBakeSystem::BuildRuntimeCB() const noexcept {
    BakedGiVolumeCB cb{};
    const bool active = settings_.enabled && HasGpuData();

    cb.boundsMinAndEnabled[0]   = volume_.boundsMin.x;
    cb.boundsMinAndEnabled[1]   = volume_.boundsMin.y;
    cb.boundsMinAndEnabled[2]   = volume_.boundsMin.z;
    cb.boundsMinAndEnabled[3]   = active ? 1.0f : 0.0f;

    cb.boundsMaxAndIntensity[0] = volume_.boundsMax.x;
    cb.boundsMaxAndIntensity[1] = volume_.boundsMax.y;
    cb.boundsMaxAndIntensity[2] = volume_.boundsMax.z;
    cb.boundsMaxAndIntensity[3] = settings_.indirectIntensity;

    cb.gridDimsAndFlags[0]      = std::max(1u, volume_.gridX);
    cb.gridDimsAndFlags[1]      = std::max(1u, volume_.gridY);
    cb.gridDimsAndFlags[2]      = std::max(1u, volume_.gridZ);
    cb.gridDimsAndFlags[3]      = active ? static_cast<u32>(volume_.probes.size()) : 0u;

    Vec3 skyZenith(0.18f, 0.42f, 0.85f);
    Vec3 skyHorizon(0.65f, 0.78f, 0.92f);
    Vec3 groundBounce(0.16f, 0.14f, 0.12f);
    Vec3 sunTint(1.0f, 0.92f, 0.78f);
    f32  sunElev = 1.0f;

    if (settings_.enableTimeOfDayRelight) {
        EvaluateTimeOfDayColors(settings_.timeOfDayHours, skyZenith, skyHorizon, groundBounce, sunTint, sunElev);
    }

    cb.skyZenithAndIntensity[0] = skyZenith.x;
    cb.skyZenithAndIntensity[1] = skyZenith.y;
    cb.skyZenithAndIntensity[2] = skyZenith.z;
    cb.skyZenithAndIntensity[3] = settings_.skyRelightIntensity;

    cb.skyHorizonAndSpecOcc[0]  = skyHorizon.x;
    cb.skyHorizonAndSpecOcc[1]  = skyHorizon.y;
    cb.skyHorizonAndSpecOcc[2]  = skyHorizon.z;
    cb.skyHorizonAndSpecOcc[3]  = settings_.specularOcclusion;

    cb.groundAndChebyshev[0]    = groundBounce.x;
    cb.groundAndChebyshev[1]    = groundBounce.y;
    cb.groundAndChebyshev[2]    = groundBounce.z;
    cb.groundAndChebyshev[3]    = settings_.chebyshevAntiLeak ? 1.0f : 0.0f;

    cb.sunBounceColorAndAmt[0]  = sunTint.x;
    cb.sunBounceColorAndAmt[1]  = sunTint.y;
    cb.sunBounceColorAndAmt[2]  = sunTint.z;
    cb.sunBounceColorAndAmt[3]  = settings_.sunBounceIntensity * std::max(0.08f, sunElev);

    // Physical Sun Direction & Open-World Atmosphere / Height Fog parameters
    const auto& atmo = GetGlobalAtmosphereSettings();
    f32 h = std::fmod(settings_.timeOfDayHours, 24.0f);
    if (h < 0.0f) h += 24.0f;
    const f32 sunPhase   = (h - 6.0f) / 12.0f * kPi;
    const f32 sunElevSin = std::sin(sunPhase);
    const f32 sunElevCos = std::cos(sunPhase);
    const f32 azRad      = DegToRad(atmo.sunAzimuthDeg);
    Vec3 sunDirToSky(
        sunElevCos * std::cos(azRad),
        sunElevSin,
        sunElevCos * std::sin(azRad)
    );
    if (sunDirToSky.Length() > 1e-4f) sunDirToSky = sunDirToSky.Normalized();
    else sunDirToSky = Vec3(0.0f, 1.0f, 0.0f);

    cb.sunDirAndDisk[0] = sunDirToSky.x;
    cb.sunDirAndDisk[1] = sunDirToSky.y;
    cb.sunDirAndDisk[2] = sunDirToSky.z;
    cb.sunDirAndDisk[3] = atmo.sunDiskIntensity;

    cb.fogParams0[0] = atmo.fogDensity;
    cb.fogParams0[1] = atmo.fogHeightFalloff;
    cb.fogParams0[2] = atmo.fogStartDistance;
    cb.fogParams0[3] = atmo.fogEnabled ? 1.0f : 0.0f;

    cb.fogParams1[0] = std::clamp(atmo.fogMieAnisotropy, 0.0f, 0.96f);
    cb.fogParams1[1] = atmo.fogInScatterStrength;
    cb.fogParams1[2] = atmo.physicalSkyEnabled ? 1.0f : 0.0f;
    cb.fogParams1[3] = atmo.starfieldIntensity;
    return cb;
}

} // namespace StrataEngine::Renderer
