#pragma once

#include "EditorUI/panels/material/MaterialGraphTypes.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <unordered_set>

namespace StrataEngine::MaterialGraph {

struct PackedAttributes {
    Vec3 baseColor = Vec3(0.75f, 0.78f, 0.85f);
    f32  metallic  = 0.1f;
    f32  roughness = 0.5f;
    Vec3 emissive  = Vec3(0.0f, 0.0f, 0.0f);
};

class GraphCompiler {
public:
    static PackedAttributes EvalAttributes(const GraphData& g, u32 nodeId, f32 timeSec, std::unordered_set<u32>& visited) {
        PackedAttributes out{};
        const MatNode* n = g.FindNode(nodeId);
        if (!n || !visited.insert(nodeId).second) return out;

        if (n->kind == NodeKind::MakeMaterialAttributes) {
            if (const auto* l = g.FindInputLink(nodeId, 0)) {
                Vec4 c = EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited);
                out.baseColor = Vec3(c.x, c.y, c.z);
            }
            if (const auto* l = g.FindInputLink(nodeId, 1)) out.metallic  = EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x;
            if (const auto* l = g.FindInputLink(nodeId, 2)) out.roughness = EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x;
            if (const auto* l = g.FindInputLink(nodeId, 3)) {
                Vec4 e = EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited);
                out.emissive = Vec3(e.x, e.y, e.z);
            }
        } else if (n->kind == NodeKind::BlendMaterialAttributes) {
            PackedAttributes a{}, b{};
            if (const auto* l = g.FindInputLink(nodeId, 0)) a = EvalAttributes(g, l->fromNode, timeSec, visited);
            if (const auto* l = g.FindInputLink(nodeId, 1)) b = EvalAttributes(g, l->fromNode, timeSec, visited);
            f32 alpha = 0.5f;
            if (const auto* l = g.FindInputLink(nodeId, 2)) alpha = Clamp(EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x, 0.0f, 1.0f);
            out.baseColor = Lerp(a.baseColor, b.baseColor, alpha);
            out.metallic  = Lerp(a.metallic,  b.metallic,  alpha);
            out.roughness = Lerp(a.roughness, b.roughness, alpha);
            out.emissive  = Lerp(a.emissive,  b.emissive,  alpha);
        }

        visited.erase(nodeId);
        return out;
    }

    static Vec4 EvalVec4(const GraphData& g, u32 nodeId, u32 outPin, f32 timeSec, std::unordered_set<u32>& visited) {
        const MatNode* n = g.FindNode(nodeId);
        if (!n || !visited.insert(nodeId).second) return Vec4(1.0f, 1.0f, 1.0f, 1.0f);

        auto inV4 = [&](u32 pin, const Vec4& def) -> Vec4 {
            if (const auto* l = g.FindInputLink(nodeId, pin)) return EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited);
            return def;
        };
        auto inF = [&](u32 pin, f32 def) -> f32 {
            if (const auto* l = g.FindInputLink(nodeId, pin)) return EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x;
            return def;
        };
        auto inB = [&](u32 pin, bool def) -> bool {
            if (const auto* l = g.FindInputLink(nodeId, pin)) {
                if (const auto* src = g.FindNode(l->fromNode); src && src->kind == NodeKind::StaticBoolParameter) return src->boolVal;
                return EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x > 0.5f;
            }
            return def;
        };

        const auto& mpc = MaterialParameterCollection::Get();
        Vec4 res(0.0f, 0.0f, 0.0f, 1.0f);

        switch (n->kind) {
            case NodeKind::Constant:
            case NodeKind::ScalarParameter:
                res = Vec4(n->vecVal.x, n->vecVal.x, n->vecVal.x, 1.0f);
                break;
            case NodeKind::Constant2Vector:
                res = Vec4(n->vecVal.x, n->vecVal.y, 0.0f, 1.0f);
                break;
            case NodeKind::TexCoord:
                res = Vec4(n->vecVal.x, n->vecVal.y, n->vecVal.z, n->vecVal.w);
                break;
            case NodeKind::TextureSample:
            case NodeKind::TextureSampleParameter2D:
                res = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
                break;
            case NodeKind::Constant3Vector:
                res = Vec4(n->vecVal.x, n->vecVal.y, n->vecVal.z, 1.0f);
                break;
            case NodeKind::Constant4Vector:
            case NodeKind::VectorParameter:
                res = n->vecVal;
                break;
            case NodeKind::Time:
                res = Vec4(timeSec, timeSec, timeSec, 1.0f);
                break;
            case NodeKind::CollectionParameter:
                if (n->modeIndex == 0)      res = mpc.globalTint;
                else if (n->modeIndex == 1) res = Vec4(mpc.globalWetness, mpc.globalWetness, mpc.globalWetness, 1.0f);
                else if (n->modeIndex == 2) res = Vec4(mpc.globalWindSpeed, mpc.globalWindSpeed, mpc.globalWindSpeed, 1.0f);
                else                        res = Vec4(mpc.globalEmission, mpc.globalEmission, mpc.globalEmission, 1.0f);
                break;
            case NodeKind::StaticBoolParameter: {
                f32 v = n->boolVal ? 1.0f : 0.0f;
                res = Vec4(v, v, v, 1.0f);
                break;
            }
            case NodeKind::StaticSwitchParameter:
                res = inB(2, n->boolVal) ? inV4(0, Vec4(1, 1, 1, 1)) : inV4(1, Vec4(0, 0, 0, 1));
                break;
            case NodeKind::QualitySwitch:
                if (mpc.qualityTier == 0)      res = inV4(0, Vec4(0.4f, 0.4f, 0.4f, 1.0f));
                else if (mpc.qualityTier == 1) res = inV4(1, Vec4(0.7f, 0.7f, 0.7f, 1.0f));
                else                           res = inV4(2, Vec4(1.0f, 1.0f, 1.0f, 1.0f));
                break;
            case NodeKind::FeatureLevelSwitch:
                res = inV4(1, Vec4(1.0f, 1.0f, 1.0f, 1.0f)); // SM6 por defecto en DX12
                break;
            case NodeKind::BreakMaterialAttributes: {
                PackedAttributes a{};
                if (const auto* l = g.FindInputLink(nodeId, 0)) a = EvalAttributes(g, l->fromNode, timeSec, visited);
                if (outPin == 0u)      res = Vec4(a.baseColor.x, a.baseColor.y, a.baseColor.z, 1.0f);
                else if (outPin == 1u) res = Vec4(a.metallic, a.metallic, a.metallic, 1.0f);
                else if (outPin == 2u) res = Vec4(a.roughness, a.roughness, a.roughness, 1.0f);
                else                   res = Vec4(a.emissive.x, a.emissive.y, a.emissive.z, 1.0f);
                break;
            }
            case NodeKind::MaterialFunctionCall: {
                Vec4 col = inV4(0, Vec4(0.8f, 0.8f, 0.85f, 1.0f));
                f32  prm = inF(1, 0.5f);
                if (n->modeIndex == 1) { // MF_PulseGlow
                    f32 pulse = 0.5f + 0.5f * std::sin(timeSec * (1.0f + prm * 4.0f));
                    res = Vec4(col.x * pulse, col.y * pulse, col.z * pulse, 1.0f);
                } else {
                    res = Vec4(col.x * (0.5f + 0.5f * prm), col.y * (0.5f + 0.5f * prm), col.z * (0.5f + 0.5f * prm), 1.0f);
                }
                break;
            }
            case NodeKind::SceneDepth:
            case NodeKind::PixelDepth:
                res = Vec4(5.0f, 5.0f, 5.0f, 1.0f);
                break;
            case NodeKind::DepthFade: {
                f32 op = inF(0, n->vecVal.x);
                res = Vec4(Clamp(op, 0.0f, 1.0f), Clamp(op, 0.0f, 1.0f), Clamp(op, 0.0f, 1.0f), 1.0f);
                break;
            }
            case NodeKind::Noise:
                res = Vec4(0.5f, 0.5f, 0.5f, 1.0f);
                break;
            case NodeKind::Add: {
                Vec4 a = inV4(0, Vec4(0, 0, 0, 0));
                Vec4 b = inV4(1, Vec4(0, 0, 0, 0));
                res = Vec4(a.x + b.x, a.y + b.y, a.z + b.z, 1.0f);
                break;
            }
            case NodeKind::Subtract: {
                Vec4 a = inV4(0, Vec4(0, 0, 0, 0));
                Vec4 b = inV4(1, Vec4(0, 0, 0, 0));
                res = Vec4(a.x - b.x, a.y - b.y, a.z - b.z, 1.0f);
                break;
            }
            case NodeKind::Multiply: {
                Vec4 a = inV4(0, Vec4(1, 1, 1, 1));
                Vec4 b = inV4(1, Vec4(1, 1, 1, 1));
                res = Vec4(a.x * b.x, a.y * b.y, a.z * b.z, 1.0f);
                break;
            }
            case NodeKind::Divide: {
                Vec4 a = inV4(0, Vec4(1, 1, 1, 1));
                Vec4 b = inV4(1, Vec4(1, 1, 1, 1));
                res = Vec4(
                    a.x / (std::abs(b.x) > 1e-5f ? b.x : 1e-5f),
                    a.y / (std::abs(b.y) > 1e-5f ? b.y : 1e-5f),
                    a.z / (std::abs(b.z) > 1e-5f ? b.z : 1e-5f),
                    1.0f);
                break;
            }
            case NodeKind::Lerp: {
                Vec4 a = inV4(0, Vec4(0, 0, 0, 1));
                Vec4 b = inV4(1, Vec4(1, 1, 1, 1));
                f32  t = Clamp(inF(2, 0.5f), 0.0f, 1.0f);
                res = Vec4(Lerp(a.x, b.x, t), Lerp(a.y, b.y, t), Lerp(a.z, b.z, t), 1.0f);
                break;
            }
            case NodeKind::OneMinus: {
                Vec4 x = inV4(0, Vec4(0.5f, 0.5f, 0.5f, 1.0f));
                res = Vec4(1.0f - x.x, 1.0f - x.y, 1.0f - x.z, 1.0f);
                break;
            }
            case NodeKind::Power: {
                Vec4 b = inV4(0, Vec4(0.5f, 0.5f, 0.5f, 1.0f));
                f32  e = inF(1, 2.0f);
                res = Vec4(std::pow(std::max(b.x, 0.0f), e), std::pow(std::max(b.y, 0.0f), e), std::pow(std::max(b.z, 0.0f), e), 1.0f);
                break;
            }
            case NodeKind::Clamp: {
                Vec4 x = inV4(0, Vec4(0.5f, 0.5f, 0.5f, 1.0f));
                res = Vec4(Clamp(x.x, n->clampMin, n->clampMax), Clamp(x.y, n->clampMin, n->clampMax), Clamp(x.z, n->clampMin, n->clampMax), 1.0f);
                break;
            }
            case NodeKind::Saturate: {
                Vec4 x = inV4(0, Vec4(0.5f, 0.5f, 0.5f, 1.0f));
                res = Vec4(Clamp(x.x, 0.0f, 1.0f), Clamp(x.y, 0.0f, 1.0f), Clamp(x.z, 0.0f, 1.0f), 1.0f);
                break;
            }
            case NodeKind::Abs: {
                Vec4 x = inV4(0, Vec4(0, 0, 0, 1));
                res = Vec4(std::abs(x.x), std::abs(x.y), std::abs(x.z), 1.0f);
                break;
            }
            case NodeKind::Floor: {
                Vec4 x = inV4(0, Vec4(0, 0, 0, 1));
                res = Vec4(std::floor(x.x), std::floor(x.y), std::floor(x.z), 1.0f);
                break;
            }
            case NodeKind::Ceil: {
                Vec4 x = inV4(0, Vec4(0, 0, 0, 1));
                res = Vec4(std::ceil(x.x), std::ceil(x.y), std::ceil(x.z), 1.0f);
                break;
            }
            case NodeKind::Frac: {
                Vec4 x = inV4(0, Vec4(0, 0, 0, 1));
                res = Vec4(x.x - std::floor(x.x), x.y - std::floor(x.y), x.z - std::floor(x.z), 1.0f);
                break;
            }
            case NodeKind::Min: {
                Vec4 a = inV4(0, Vec4(0, 0, 0, 1));
                Vec4 b = inV4(1, Vec4(1, 1, 1, 1));
                res = Vec4(std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), 1.0f);
                break;
            }
            case NodeKind::Max: {
                Vec4 a = inV4(0, Vec4(0, 0, 0, 1));
                Vec4 b = inV4(1, Vec4(1, 1, 1, 1));
                res = Vec4(std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), 1.0f);
                break;
            }
            case NodeKind::Sine: {
                Vec4 x = inV4(0, Vec4(0, 0, 0, 1));
                res = Vec4(std::sin(x.x), std::sin(x.y), std::sin(x.z), 1.0f);
                break;
            }
            case NodeKind::Cosine: {
                Vec4 x = inV4(0, Vec4(0, 0, 0, 1));
                res = Vec4(std::cos(x.x), std::cos(x.y), std::cos(x.z), 1.0f);
                break;
            }
            case NodeKind::DotProduct: {
                Vec4 a = inV4(0, Vec4(0, 1, 0, 0));
                Vec4 b = inV4(1, Vec4(0, 1, 0, 0));
                f32  d = a.x * b.x + a.y * b.y + a.z * b.z;
                res = Vec4(d, d, d, 1.0f);
                break;
            }
            case NodeKind::CrossProduct: {
                Vec4 a = inV4(0, Vec4(1, 0, 0, 0));
                Vec4 b = inV4(1, Vec4(0, 1, 0, 0));
                Vec3 c = Vec3(a.x, a.y, a.z).Cross(Vec3(b.x, b.y, b.z));
                res = Vec4(c.x, c.y, c.z, 1.0f);
                break;
            }
            case NodeKind::Normalize: {
                Vec4 x = inV4(0, Vec4(0, 1, 0, 0));
                Vec3 nv = Vec3(x.x, x.y, x.z).Normalized();
                res = Vec4(nv.x, nv.y, nv.z, 1.0f);
                break;
            }
            case NodeKind::Fresnel: {
                f32 expVal  = inF(0, n->vecVal.x);
                f32 baseRef = inF(1, n->vecVal.y);
                f32 preview = Clamp(baseRef + (1.0f - baseRef) * std::pow(0.5f, expVal), 0.0f, 1.0f);
                res = Vec4(preview, preview, preview, 1.0f);
                break;
            }
            case NodeKind::Desaturation: {
                Vec4 c = inV4(0, Vec4(1, 1, 1, 1));
                f32  f = Clamp(inF(1, n->vecVal.x), 0.0f, 1.0f);
                f32  l = c.x * 0.2126f + c.y * 0.7152f + c.z * 0.0722f;
                res = Vec4(Lerp(c.x, l, f), Lerp(c.y, l, f), Lerp(c.z, l, f), 1.0f);
                break;
            }
            case NodeKind::HueShift: {
                Vec4 c = inV4(0, Vec4(1, 1, 1, 1));
                f32  h = inF(1, n->vecVal.x);
                Vec3 r = CpuHueShift(Vec3(c.x, c.y, c.z), h);
                res = Vec4(Clamp(r.x, 0.0f, 1.0f), Clamp(r.y, 0.0f, 1.0f), Clamp(r.z, 0.0f, 1.0f), 1.0f);
                break;
            }
            case NodeKind::HSVAdjust: {
                Vec4 c = inV4(0, Vec4(1, 1, 1, 1));
                f32  h = inF(1, n->vecVal.x);
                f32  s = std::max(inF(2, n->vecVal.y), 0.0f);
                f32  v = std::max(inF(3, n->vecVal.z), 0.0f);
                Vec3 r = CpuHueShift(Vec3(c.x, c.y, c.z), h);
                f32  l = r.x * 0.2126f + r.y * 0.7152f + r.z * 0.0722f;
                r = Vec3(Lerp(l, r.x, s) * v, Lerp(l, r.y, s) * v, Lerp(l, r.z, s) * v);
                res = Vec4(Clamp(r.x, 0.0f, 4.0f), Clamp(r.y, 0.0f, 4.0f), Clamp(r.z, 0.0f, 4.0f), 1.0f);
                break;
            }
            case NodeKind::BrightnessContrast: {
                Vec4 c = inV4(0, Vec4(1, 1, 1, 1));
                f32  br = inF(1, n->vecVal.x);
                f32  ct = std::max(inF(2, n->vecVal.y), 0.0f);
                f32  ev = std::pow(2.0f, n->vecVal.z);
                res = Vec4(
                    Clamp(((c.x - 0.5f) * ct + 0.5f + br) * ev, 0.0f, 4.0f),
                    Clamp(((c.y - 0.5f) * ct + 0.5f + br) * ev, 0.0f, 4.0f),
                    Clamp(((c.z - 0.5f) * ct + 0.5f + br) * ev, 0.0f, 4.0f), 1.0f);
                break;
            }
            case NodeKind::CheapContrast: {
                Vec4 c = inV4(0, Vec4(0.5f, 0.5f, 0.5f, 1.0f));
                f32  ct = inF(1, n->vecVal.x);
                auto cc = [&](f32 x) { return Clamp(Lerp(-ct, 1.0f + ct, x), 0.0f, 1.0f); };
                res = Vec4(cc(c.x), cc(c.y), cc(c.z), 1.0f);
                break;
            }
            case NodeKind::ColorBalance: {
                Vec4 c = inV4(0, Vec4(1, 1, 1, 1));
                f32  temp  = Clamp(inF(1, n->vecVal.x), -1.0f, 1.0f);
                f32  tint  = Clamp(inF(2, n->vecVal.y), -1.0f, 1.0f);
                f32  gamma = std::max(inF(3, n->vecVal.z), 0.05f);
                f32  gain  = std::max(n->vecVal.w, 0.0f);
                f32  r = std::pow(std::max(c.x * (1.0f + temp * 0.25f + tint * 0.10f) * gain, 0.0f), 1.0f / gamma);
                f32  g2 = std::pow(std::max(c.y * (1.0f - tint * 0.20f) * gain, 0.0f), 1.0f / gamma);
                f32  b = std::pow(std::max(c.z * (1.0f - temp * 0.25f + tint * 0.10f) * gain, 0.0f), 1.0f / gamma);
                res = Vec4(Clamp(r, 0.0f, 4.0f), Clamp(g2, 0.0f, 4.0f), Clamp(b, 0.0f, 4.0f), 1.0f);
                break;
            }
            case NodeKind::Levels: {
                Vec4 c = inV4(0, Vec4(0.5f, 0.5f, 0.5f, 1.0f));
                f32  inMin = Clamp(inF(1, n->vecVal.x), 0.0f, 0.99f);
                f32  inMax = Clamp(inF(2, n->vecVal.y), inMin + 0.01f, 1.0f);
                f32  gamma = std::max(inF(3, n->vecVal.z), 0.05f);
                auto lv = [&](f32 x) { return std::pow(Clamp((x - inMin) / (inMax - inMin), 0.0f, 1.0f), 1.0f / gamma); };
                res = Vec4(lv(c.x), lv(c.y), lv(c.z), 1.0f);
                break;
            }
            case NodeKind::InvertColor: {
                Vec4 c = inV4(0, Vec4(1, 1, 1, 1));
                f32  f = Clamp(inF(1, n->vecVal.x), 0.0f, 1.0f);
                res = Vec4(Lerp(c.x, 1.0f - Clamp(c.x, 0.0f, 1.0f), f),
                           Lerp(c.y, 1.0f - Clamp(c.y, 0.0f, 1.0f), f),
                           Lerp(c.z, 1.0f - Clamp(c.z, 0.0f, 1.0f), f), 1.0f);
                break;
            }
            case NodeKind::If: {
                f32 a = inF(0, 0.0f);
                f32 b = inF(1, 0.0f);
                if (a > b + 1e-4f)      res = inV4(2, Vec4(1, 1, 1, 1));
                else if (a < b - 1e-4f) res = inV4(4, Vec4(0, 0, 0, 1));
                else                    res = inV4(3, Vec4(0.5f, 0.5f, 0.5f, 1));
                break;
            }
            case NodeKind::ComponentMask: {
                Vec4 x = inV4(0, Vec4(1, 1, 1, 1));
                res = Vec4(
                    (n->maskFlags & 1u) ? x.x : 0.0f,
                    (n->maskFlags & 2u) ? x.y : 0.0f,
                    (n->maskFlags & 4u) ? x.z : 0.0f,
                    (n->maskFlags & 8u) ? x.w : 1.0f);
                break;
            }
            case NodeKind::AppendVector: {
                Vec4 a = inV4(0, Vec4(0, 0, 0, 0));
                f32  b = inF(1, 0.0f);
                res = Vec4(a.x, a.y, b, 1.0f);
                break;
            }
            case NodeKind::Reroute:
            case NodeKind::Custom:
                res = inV4(0, Vec4(1, 1, 1, 1));
                break;
            default:
                res = Vec4(0.75f, 0.78f, 0.85f, 1.0f);
                break;
        }
        visited.erase(nodeId);
        return res;
    }

    static Vec3 CpuHueShift(const Vec3& c, f32 shift) noexcept {
        const f32 ang = shift * 6.2831853f;
        const f32 s = std::sin(ang);
        const f32 co = std::cos(ang);
        const Vec3 k(0.57735027f, 0.57735027f, 0.57735027f);
        const f32 kdc = k.Dot(c);
        const Vec3 kxc = k.Cross(c);
        return Vec3(
            c.x * co + kxc.x * s + k.x * kdc * (1.0f - co),
            c.y * co + kxc.y * s + k.y * kdc * (1.0f - co),
            c.z * co + kxc.z * s + k.z * kdc * (1.0f - co));
    }

    static bool EvalColorGradeChain(const GraphData& g, u32 nodeId, f32 timeSec, MaterialComponent& mat, std::unordered_set<u32>& visited) {
        const MatNode* n = g.FindNode(nodeId);
        if (!n || !visited.insert(nodeId).second) return false;

        auto inF = [&](u32 pin, f32 def) -> f32 {
            if (const auto* l = g.FindInputLink(nodeId, pin)) {
                std::unordered_set<u32> tv;
                return EvalVec4(g, l->fromNode, l->fromPin, timeSec, tv).x;
            }
            return def;
        };

        bool any = false;
        // Evaluate upstream first so chains compose in source -> sink order
        if (n->kind == NodeKind::Desaturation || n->kind == NodeKind::HueShift || n->kind == NodeKind::HSVAdjust ||
            n->kind == NodeKind::BrightnessContrast || n->kind == NodeKind::CheapContrast || n->kind == NodeKind::ColorBalance ||
            n->kind == NodeKind::Levels || n->kind == NodeKind::InvertColor || n->kind == NodeKind::Reroute) {
            if (const auto* l = g.FindInputLink(nodeId, 0)) {
                any |= EvalColorGradeChain(g, l->fromNode, timeSec, mat, visited);
            }
        } else if (n->kind == NodeKind::Multiply || n->kind == NodeKind::Add) {
            if (const auto* l0 = g.FindInputLink(nodeId, 0)) any |= EvalColorGradeChain(g, l0->fromNode, timeSec, mat, visited);
            if (const auto* l1 = g.FindInputLink(nodeId, 1)) any |= EvalColorGradeChain(g, l1->fromNode, timeSec, mat, visited);
        }

        switch (n->kind) {
            case NodeKind::Desaturation: {
                f32 f = Clamp(inF(1, n->vecVal.x), 0.0f, 1.0f);
                mat.colorSaturation *= (1.0f - f);
                any = true;
                break;
            }
            case NodeKind::HueShift:
                mat.colorHueShift += inF(1, n->vecVal.x);
                any = true;
                break;
            case NodeKind::HSVAdjust: {
                mat.colorHueShift   += inF(1, n->vecVal.x);
                mat.colorSaturation *= std::max(inF(2, n->vecVal.y), 0.0f);
                f32 val = std::max(inF(3, n->vecVal.z), 0.0f);
                mat.colorContrast   *= val;
                mat.colorBrightness += (val - 1.0f) * 0.5f;
                any = true;
                break;
            }
            case NodeKind::BrightnessContrast: {
                f32 br = inF(1, n->vecVal.x);
                f32 ct = std::max(inF(2, n->vecVal.y), 0.0f);
                f32 ev = std::pow(2.0f, n->vecVal.z);
                mat.colorBrightness += br + (ev - 1.0f) * 0.5f;
                mat.colorContrast   *= ct * ev;
                any = true;
                break;
            }
            case NodeKind::CheapContrast: {
                f32 ct = inF(1, n->vecVal.x);
                mat.colorContrast *= std::max(1.0f + 2.0f * ct, 0.0f);
                any = true;
                break;
            }
            case NodeKind::ColorBalance: {
                mat.colorTemperature = Clamp(mat.colorTemperature + inF(1, n->vecVal.x), -1.0f, 1.0f);
                mat.colorTint        = Clamp(mat.colorTint        + inF(2, n->vecVal.y), -1.0f, 1.0f);
                mat.colorGamma      *= std::max(inF(3, n->vecVal.z), 0.05f);
                f32 gain = std::max(n->vecVal.w, 0.0f);
                mat.colorContrast   *= gain;
                mat.colorBrightness += (gain - 1.0f) * 0.5f;
                any = true;
                break;
            }
            case NodeKind::Levels: {
                f32 inMin = Clamp(inF(1, n->vecVal.x), 0.0f, 0.99f);
                f32 inMax = Clamp(inF(2, n->vecVal.y), inMin + 0.01f, 1.0f);
                f32 gamma = std::max(inF(3, n->vecVal.z), 0.05f);
                f32 scale = 1.0f / std::max(inMax - inMin, 0.01f);
                mat.colorContrast   *= scale;
                mat.colorBrightness += (0.5f - (inMin + inMax) * 0.5f) * scale;
                mat.colorGamma      *= gamma;
                any = true;
                break;
            }
            case NodeKind::InvertColor:
                mat.colorInvert = Clamp(inF(1, n->vecVal.x), 0.0f, 1.0f);
                any = true;
                break;
            default:
                break;
        }
        visited.erase(nodeId);
        return any;
    }

    static std::string FindTexPathRecursive(const GraphData& g, u32 nodeId, std::unordered_set<u32>& visited, u32* outTexNodeId = nullptr) {
        const MatNode* n = g.FindNode(nodeId);
        if (!n || !visited.insert(nodeId).second) return {};

        if (n->kind == NodeKind::TextureSampleParameter2D || n->kind == NodeKind::TextureObject || n->kind == NodeKind::TextureSample) {
            // Check optional Tex input override (pin 1) on TextureSample / TextureSampleParam2D
            if ((n->kind == NodeKind::TextureSample || n->kind == NodeKind::TextureSampleParameter2D) && n->texPath.empty()) {
                if (const auto* texLink = g.FindInputLink(nodeId, 1)) {
                    std::string sub = FindTexPathRecursive(g, texLink->fromNode, visited, outTexNodeId);
                    if (!sub.empty()) { visited.erase(nodeId); return sub; }
                }
            }
            if (!n->texPath.empty()) {
                if (outTexNodeId) *outTexNodeId = nodeId;
                visited.erase(nodeId);
                return n->texPath;
            }
        }
        // Traverse passthrough / blend / color-correction nodes so TextureSample -> ColorCorrection -> Base Color still resolves texture path
        if (n->kind == NodeKind::Reroute || n->kind == NodeKind::Multiply || n->kind == NodeKind::Add ||
            n->kind == NodeKind::Lerp || n->kind == NodeKind::Desaturation || n->kind == NodeKind::HueShift ||
            n->kind == NodeKind::HSVAdjust || n->kind == NodeKind::BrightnessContrast || n->kind == NodeKind::CheapContrast ||
            n->kind == NodeKind::ColorBalance || n->kind == NodeKind::Levels || n->kind == NodeKind::InvertColor ||
            n->kind == NodeKind::Power || n->kind == NodeKind::Saturate || n->kind == NodeKind::Clamp ||
            n->kind == NodeKind::StaticSwitchParameter) {
            const auto inPins = GetInputPins(n->kind);
            for (u32 p = 0; p < static_cast<u32>(inPins.size()); ++p) {
                if (const auto* l = g.FindInputLink(nodeId, p)) {
                    std::string sub = FindTexPathRecursive(g, l->fromNode, visited, outTexNodeId);
                    if (!sub.empty()) { visited.erase(nodeId); return sub; }
                }
            }
        }
        visited.erase(nodeId);
        return {};
    }

    static std::string EvalTexPath(const GraphData& g, u32 outputPinIdx, u32* outTexNodeId = nullptr) {
        const auto* l = g.FindInputLink(g.outputNodeId, outputPinIdx);
        if (!l) return {};
        std::unordered_set<u32> visited;
        return FindTexPathRecursive(g, l->fromNode, visited, outTexNodeId);
    }

    static bool EvalUvChain(const GraphData& g, u32 nodeId, f32 timeSec, Vec2& outTiling, Vec2& outOffset, f32& outRotDeg, std::unordered_set<u32>& visited) {
        const MatNode* n = g.FindNode(nodeId);
        if (!n || !visited.insert(nodeId).second) return false;

        bool found = false;
        if (n->kind == NodeKind::TexCoord) {
            outTiling = Vec2(n->vecVal.x, n->vecVal.y);
            outOffset = Vec2(n->vecVal.z, n->vecVal.w);
            outRotDeg = n->uvRotation;
            found = true;
        } else if (n->kind == NodeKind::Constant2Vector) {
            outTiling = Vec2(n->vecVal.x, n->vecVal.y);
            outOffset = Vec2(0.0f, 0.0f);
            outRotDeg = 0.0f;
            found = true;
        } else if (n->kind == NodeKind::Panner) {
            if (const auto* l = g.FindInputLink(nodeId, 0)) {
                EvalUvChain(g, l->fromNode, timeSec, outTiling, outOffset, outRotDeg, visited);
            }
            f32 t = timeSec;
            if (const auto* tl = g.FindInputLink(nodeId, 1)) {
                std::unordered_set<u32> tv;
                t = EvalVec4(g, tl->fromNode, tl->fromPin, timeSec, tv).x;
            }
            outOffset.x += n->vecVal.x * t;
            outOffset.y += n->vecVal.y * t;
            found = true;
        } else if (n->kind == NodeKind::Rotator) {
            if (const auto* l = g.FindInputLink(nodeId, 0)) {
                EvalUvChain(g, l->fromNode, timeSec, outTiling, outOffset, outRotDeg, visited);
            }
            f32 t = timeSec;
            if (const auto* tl = g.FindInputLink(nodeId, 1)) {
                std::unordered_set<u32> tv;
                t = EvalVec4(g, tl->fromNode, tl->fromPin, timeSec, tv).x;
            }
            outRotDeg += RadToDeg(t * n->vecVal.z);
            found = true;
        } else if (n->kind == NodeKind::Multiply) {
            bool hasA = false, hasB = false;
            Vec2 tA(1.0f, 1.0f), oA(0.0f, 0.0f), tB(1.0f, 1.0f), oB(0.0f, 0.0f);
            f32 rA = 0.0f, rB = 0.0f;
            if (const auto* la = g.FindInputLink(nodeId, 0)) hasA = EvalUvChain(g, la->fromNode, timeSec, tA, oA, rA, visited);
            if (const auto* lb = g.FindInputLink(nodeId, 1)) hasB = EvalUvChain(g, lb->fromNode, timeSec, tB, oB, rB, visited);
            if (hasA || hasB) {
                if (hasA && !hasB) {
                    std::unordered_set<u32> tv;
                    Vec4 mulB = (g.FindInputLink(nodeId, 1)) ? EvalVec4(g, g.FindInputLink(nodeId, 1)->fromNode, g.FindInputLink(nodeId, 1)->fromPin, timeSec, tv) : Vec4(1, 1, 1, 1);
                    outTiling = Vec2(tA.x * mulB.x, tA.y * mulB.y);
                    outOffset = oA;
                    outRotDeg = rA;
                } else if (!hasA && hasB) {
                    std::unordered_set<u32> tv;
                    Vec4 mulA = (g.FindInputLink(nodeId, 0)) ? EvalVec4(g, g.FindInputLink(nodeId, 0)->fromNode, g.FindInputLink(nodeId, 0)->fromPin, timeSec, tv) : Vec4(1, 1, 1, 1);
                    outTiling = Vec2(tB.x * mulA.x, tB.y * mulA.y);
                    outOffset = oB;
                    outRotDeg = rB;
                } else {
                    outTiling = Vec2(tA.x * tB.x, tA.y * tB.y);
                    outOffset = Vec2(oA.x + oB.x, oA.y + oB.y);
                    outRotDeg = rA + rB;
                }
                found = true;
            }
        } else if (n->kind == NodeKind::Add) {
            if (const auto* la = g.FindInputLink(nodeId, 0)) {
                if (EvalUvChain(g, la->fromNode, timeSec, outTiling, outOffset, outRotDeg, visited)) {
                    if (const auto* lb = g.FindInputLink(nodeId, 1)) {
                        std::unordered_set<u32> tv;
                        Vec4 addB = EvalVec4(g, lb->fromNode, lb->fromPin, timeSec, tv);
                        outOffset.x += addB.x;
                        outOffset.y += addB.y;
                    }
                    found = true;
                }
            }
        } else if (n->kind == NodeKind::Reroute) {
            if (const auto* l = g.FindInputLink(nodeId, 0)) {
                found = EvalUvChain(g, l->fromNode, timeSec, outTiling, outOffset, outRotDeg, visited);
            }
        }
        visited.erase(nodeId);
        return found;
    }

    static MaterialComponent EvaluateMaterial(const GraphData& g, f32 timeSec) {
        MaterialComponent mat{};
        std::unordered_set<u32> visited;

        // Start from Material Details defaults (StrataEngine Details Panel)
        mat.uvTiling           = g.details.uvTiling;
        mat.uvOffset           = g.details.uvOffset;
        mat.uvRotationDeg      = g.details.uvRotationDeg;
        mat.specular           = g.details.specular;
        mat.ambientOcclusion   = g.details.ambientOcclusion;
        mat.clearcoatWeight    = g.details.clearCoatWeight;
        mat.secondaryRoughness = g.details.clearCoatRoughness;
        mat.clearcoatF0        = g.details.clearCoatF0;
        mat.anisotropy         = g.details.anisotropy;
        mat.anisotropyAngle    = g.details.anisotropyAngle;
        mat.porosity           = g.details.porosity;
        mat.sheenColor         = g.details.sheenColor;
        mat.opacityMaskClip    = g.details.opacityMaskClipValue;
        mat.opacity            = Clamp(g.details.opacity, 0.0f, 1.0f);
        mat.ior                = Clamp(g.details.ior, 1.0f, 2.5f);
        mat.blendMode          = static_cast<u32>(std::clamp(g.details.blendMode, 0, 3));
        mat.shadingModel       = static_cast<u32>(std::clamp(g.details.shadingModel, 0, 5));
        mat.twoSided           = g.details.twoSided;

        if (g.details.shadingModel == 2)      mat.lobeModel = MaterialComponent::LobeModel::Clearcoat;
        else if (g.details.shadingModel == 3) mat.lobeModel = MaterialComponent::LobeModel::CharlieSheen;
        else if (g.details.shadingModel == 4) mat.lobeModel = MaterialComponent::LobeModel::AnisotropicGGX;
        else                                  mat.lobeModel = MaterialComponent::LobeModel::StandardGGX;

        if (const auto* l = g.FindInputLink(g.outputNodeId, 0)) {
            Vec4 v = EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited);
            mat.albedo = Vec3(Clamp(v.x, 0.0f, 1.0f), Clamp(v.y, 0.0f, 1.0f), Clamp(v.z, 0.0f, 1.0f));
        }
        if (const auto* l = g.FindInputLink(g.outputNodeId, 1)) {
            mat.metallic = Clamp(EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x, 0.0f, 1.0f);
        }
        if (const auto* l = g.FindInputLink(g.outputNodeId, 2)) {
            mat.roughness = Clamp(EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x, 0.05f, 1.0f);
        }
        if (const auto* l = g.FindInputLink(g.outputNodeId, 3)) {
            Vec4 v = EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited);
            mat.emissive = Vec3(std::max(0.0f, v.x), std::max(0.0f, v.y), std::max(0.0f, v.z));
        }
        if (const auto* l = g.FindInputLink(g.outputNodeId, 4)) {
            mat.emissiveIntensity = std::max(0.0f, EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x);
        }
        if (const auto* l = g.FindInputLink(g.outputNodeId, 9)) {
            mat.specular = Clamp(EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x, 0.0f, 1.0f);
        }
        if (const auto* l = g.FindInputLink(g.outputNodeId, 10)) {
            mat.ambientOcclusion = Clamp(EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x, 0.0f, 1.0f);
        }
        if (const auto* l = g.FindInputLink(g.outputNodeId, 11)) {
            mat.clearcoatWeight = Clamp(EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x, 0.0f, 1.0f);
            if (mat.clearcoatWeight > 0.01f && mat.lobeModel == MaterialComponent::LobeModel::StandardGGX) {
                mat.lobeModel = MaterialComponent::LobeModel::Clearcoat;
            }
        }
        if (const auto* l = g.FindInputLink(g.outputNodeId, 12)) {
            mat.secondaryRoughness = Clamp(EvalVec4(g, l->fromNode, l->fromPin, timeSec, visited).x, 0.02f, 1.0f);
        }

        u32 albedoTexNodeId = 0u;
        mat.albedoMapPath = EvalTexPath(g, 5, &albedoTexNodeId);
        if (mat.albedoMapPath.empty()) {
            // Also support StrataEngine workflow: TextureSample / TextureSampleParam2D wired directly into Base Color (pin 0)
            mat.albedoMapPath = EvalTexPath(g, 0, &albedoTexNodeId);
        }
        u32 normalTexNodeId = 0u;
        mat.normalMapPath = EvalTexPath(g, 6, &normalTexNodeId);
        if (mat.normalMapPath.empty()) {
            mat.normalMapPath = EvalTexPath(g, 8, &normalTexNodeId);
        }
        mat.metallicRoughnessMapPath = EvalTexPath(g, 7);

        // If a texture is wired through Color Correction nodes, apply color grading on GPU in LitPBR.hlsl (no double-apply!)
        if (!mat.albedoMapPath.empty()) {
            bool graded = false;
            if (const auto* bcLink = g.FindInputLink(g.outputNodeId, 0)) {
                std::unordered_set<u32> cgVis;
                graded = EvalColorGradeChain(g, bcLink->fromNode, timeSec, mat, cgVis);
            }
            if (!graded) {
                if (const auto* amLink = g.FindInputLink(g.outputNodeId, 5)) {
                    std::unordered_set<u32> cgVis;
                    graded = EvalColorGradeChain(g, amLink->fromNode, timeSec, mat, cgVis);
                }
            }
            if (graded) {
                // GPU applies grading in LitPBR.hlsl: albedo = upstream (pre-grade) color, so tints survive and nothing is double-applied
                Vec3 pre(1.0f, 1.0f, 1.0f);
                const MatLink* cur = g.FindInputLink(g.outputNodeId, 0);
                std::unordered_set<u32> guard;
                while (cur) {
                    const MatNode* cn = g.FindNode(cur->fromNode);
                    if (!cn || !guard.insert(cn->id).second) break;
                    if (!IsColorGradeNode(cn->kind) && cn->kind != NodeKind::Reroute) {
                        std::unordered_set<u32> ev;
                        const Vec4 v = EvalVec4(g, cn->id, cur->fromPin, timeSec, ev);
                        pre = Vec3(Clamp(v.x, 0.0f, 1.0f), Clamp(v.y, 0.0f, 1.0f), Clamp(v.z, 0.0f, 1.0f));
                        break;
                    }
                    cur = g.FindInputLink(cn->id, 0);
                }
                mat.albedo = pre;
            }
        }

        // Resolve UV Transform: priority 1 = PbrOutput pin 13 (UV TexCoord), priority 2 = UV pin on Albedo TextureSample, priority 3 = Material Details UV
        bool uvResolved = false;
        if (const auto* uvLink = g.FindInputLink(g.outputNodeId, 13)) {
            std::unordered_set<u32> uvVisited;
            uvResolved = EvalUvChain(g, uvLink->fromNode, timeSec, mat.uvTiling, mat.uvOffset, mat.uvRotationDeg, uvVisited);
        }
        if (!uvResolved && albedoTexNodeId != 0u) {
            if (const auto* texUvLink = g.FindInputLink(albedoTexNodeId, 0)) {
                std::unordered_set<u32> uvVisited;
                uvResolved = EvalUvChain(g, texUvLink->fromNode, timeSec, mat.uvTiling, mat.uvOffset, mat.uvRotationDeg, uvVisited);
            }
        }
        if (!uvResolved) {
            // Also check if the user wired TexCoord into Multiply -> Albedo Map (legacy graph pattern)
            if (const auto* albLink = g.FindInputLink(g.outputNodeId, 5)) {
                std::unordered_set<u32> uvVisited;
                EvalUvChain(g, albLink->fromNode, timeSec, mat.uvTiling, mat.uvOffset, mat.uvRotationDeg, uvVisited);
            }
        }
        return mat;
    }

    static std::string GenerateHLSL(const GraphData& g) {
        std::ostringstream body;
        std::unordered_set<u32> emitted;
        std::unordered_set<u32> emittedAttrs;
        std::unordered_set<u32> visiting;
        const auto& mpc = MaterialParameterCollection::Get();

        std::function<std::string(u32, u32)> emitNode;
        std::function<std::string(u32)> emitAttrNode;

        emitAttrNode = [&](u32 nodeId) -> std::string {
            const std::string varName = "attr_" + std::to_string(nodeId);
            if (emittedAttrs.count(nodeId)) return varName;
            const MatNode* n = g.FindNode(nodeId);
            if (!n || !visiting.insert(nodeId).second) return "DefaultMatAttr()";

            auto inExpr = [&](u32 pin, const char* defExpr) -> std::string {
                if (const auto* l = g.FindInputLink(nodeId, pin)) return emitNode(l->fromNode, l->fromPin);
                return defExpr;
            };

            if (n->kind == NodeKind::MakeMaterialAttributes) {
                body << "    MatAttr " << varName << ";\n";
                body << "    " << varName << ".baseColor = " << inExpr(0, "float3(0.75f, 0.78f, 0.85f)") << ";\n";
                body << "    " << varName << ".metallic  = " << inExpr(1, "float3(0.10f, 0.10f, 0.10f)") << ".x;\n";
                body << "    " << varName << ".roughness = " << inExpr(2, "float3(0.50f, 0.50f, 0.50f)") << ".x;\n";
                body << "    " << varName << ".emissive  = " << inExpr(3, "float3(0.00f, 0.00f, 0.00f)") << ";\n";
            } else if (n->kind == NodeKind::BlendMaterialAttributes) {
                std::string a = "DefaultMatAttr()";
                std::string b = "DefaultMatAttr()";
                if (const auto* l = g.FindInputLink(nodeId, 0)) a = emitAttrNode(l->fromNode);
                if (const auto* l = g.FindInputLink(nodeId, 1)) b = emitAttrNode(l->fromNode);
                std::string alpha = inExpr(2, "float3(0.5f, 0.5f, 0.5f)");
                body << "    MatAttr " << varName << " = BlendMatAttr(" << a << ", " << b << ", saturate(" << alpha << ".x));\n";
            } else {
                body << "    MatAttr " << varName << " = DefaultMatAttr();\n";
            }

            visiting.erase(nodeId);
            emittedAttrs.insert(nodeId);
            return varName;
        };

        emitNode = [&](u32 nodeId, u32 outPin) -> std::string {
            const MatNode* n = g.FindNode(nodeId);
            if (!n) return "float3(1.0f, 1.0f, 1.0f)";

            if (n->kind == NodeKind::BreakMaterialAttributes) {
                std::string a = "DefaultMatAttr()";
                if (const auto* l = g.FindInputLink(nodeId, 0)) a = emitAttrNode(l->fromNode);
                if (outPin == 0u) return a + ".baseColor";
                if (outPin == 1u) return a + ".metallic.xxx";
                if (outPin == 2u) return a + ".roughness.xxx";
                return a + ".emissive";
            }

            const std::string varName = "n_" + std::to_string(nodeId);
            if (!emitted.count(nodeId)) {
                if (!visiting.insert(nodeId).second) return "float3(1.0f, 1.0f, 1.0f)";

                auto inExpr = [&](u32 pin, const char* defExpr) -> std::string {
                    if (const auto* l = g.FindInputLink(nodeId, pin)) return emitNode(l->fromNode, l->fromPin);
                    return defExpr;
                };

                std::ostringstream expr;
                switch (n->kind) {
                    case NodeKind::Constant:
                    case NodeKind::ScalarParameter:
                        expr << "float3(" << n->vecVal.x << "f, " << n->vecVal.x << "f, " << n->vecVal.x << "f)";
                        break;
                    case NodeKind::Constant2Vector:
                        expr << "float3(" << n->vecVal.x << "f, " << n->vecVal.y << "f, 0.0f)";
                        break;
                    case NodeKind::Constant3Vector:
                    case NodeKind::Constant4Vector:
                    case NodeKind::VectorParameter:
                        expr << "float3(" << n->vecVal.x << "f, " << n->vecVal.y << "f, " << n->vecVal.z << "f)";
                        break;
                    case NodeKind::Time:
                        expr << "float3(gGraphTimeAndViewport.x, gGraphTimeAndViewport.x, gGraphTimeAndViewport.x)";
                        break;
                    case NodeKind::CollectionParameter:
                        if (n->modeIndex == 0)
                            expr << "float3(" << mpc.globalTint.x << "f, " << mpc.globalTint.y << "f, " << mpc.globalTint.z << "f)";
                        else if (n->modeIndex == 1)
                            expr << "float3(" << mpc.globalWetness << "f, " << mpc.globalWetness << "f, " << mpc.globalWetness << "f)";
                        else if (n->modeIndex == 2)
                            expr << "float3(" << mpc.globalWindSpeed << "f, " << mpc.globalWindSpeed << "f, " << mpc.globalWindSpeed << "f)";
                        else
                            expr << "float3(" << mpc.globalEmission << "f, " << mpc.globalEmission << "f, " << mpc.globalEmission << "f)";
                        break;
                    case NodeKind::StaticBoolParameter:
                        expr << (n->boolVal ? "float3(1.0f, 1.0f, 1.0f)" : "float3(0.0f, 0.0f, 0.0f)");
                        break;
                    case NodeKind::StaticSwitchParameter: {
                        std::string t = inExpr(0, "float3(1,1,1)");
                        std::string f = inExpr(1, "float3(0,0,0)");
                        std::string c = inExpr(2, n->boolVal ? "float3(1,1,1)" : "float3(0,0,0)");
                        expr << "((" << c << ".x > 0.5f) ? " << t << " : " << f << ")";
                        break;
                    }
                    case NodeKind::QualitySwitch:
                        if (mpc.qualityTier == 0)      expr << inExpr(0, "float3(0.4f, 0.4f, 0.4f)");
                        else if (mpc.qualityTier == 1) expr << inExpr(1, "float3(0.7f, 0.7f, 0.7f)");
                        else                           expr << inExpr(2, "float3(1.0f, 1.0f, 1.0f)");
                        break;
                    case NodeKind::FeatureLevelSwitch:
                        expr << inExpr(1, "float3(1.0f, 1.0f, 1.0f)");
                        break;
                    case NodeKind::MaterialFunctionCall: {
                        std::string col = inExpr(0, "float3(0.8f, 0.8f, 0.85f)");
                        std::string prm = inExpr(1, "float3(0.5f, 0.5f, 0.5f)");
                        if (n->modeIndex == 0)      expr << "MF_EdgeWear(" << col << ", N, V, " << prm << ".x)";
                        else if (n->modeIndex == 1) expr << "MF_PulseGlow(" << col << ", gGraphTimeAndViewport.x, " << prm << ".x)";
                        else                        expr << "MF_TriplanarMask(" << col << ", input.worldPos, N, " << prm << ".x)";
                        break;
                    }
                    case NodeKind::TextureSample:
                    case NodeKind::TextureSampleParameter2D: {
                        std::string uv = inExpr(0, "float3(baseUV, 0.0f)");
                        const char* texReg = (n->samplerType == 2) ? "gNormalMap" : ((n->samplerType == 3) ? "gRoughnessMetalMap" : "gAlbedoMap");
                        std::ostringstream samp;
                        if (n->mipValueMode == 1) {
                            samp << texReg << ".SampleLevel(gLinearWrap, " << uv << ".xy, " << n->mipValue << "f)";
                        } else if (n->mipValueMode == 2) {
                            samp << texReg << ".SampleBias(gLinearWrap, " << uv << ".xy, " << n->mipValue << "f)";
                        } else {
                            samp << texReg << ".Sample(gLinearWrap, " << uv << ".xy)";
                        }
                        if (n->samplerType == 0) {
                            expr << "pow(max(" << samp.str() << ".rgb, 0.0f), 2.2f)";
                        } else if (n->samplerType == 2) {
                            expr << "(" << samp.str() << ".rgb * 2.0f - 1.0f)";
                        } else if (n->samplerType == 4) {
                            expr << "dot(" << samp.str() << ".rgb, float3(0.2126f, 0.7152f, 0.0722f)).xxx";
                        } else {
                            expr << samp.str() << ".rgb";
                        }
                        break;
                    }
                    case NodeKind::SceneTexture:
                        expr << "float3(input.pos.xy / max(gGraphTimeAndViewport.zw, 1.0f), 0.5f)";
                        break;
                    case NodeKind::PixelDepth:
                    case NodeKind::SceneDepth:
                        expr << "length(gCameraPosAndMode.xyz - input.worldPos).xxx";
                        break;
                    case NodeKind::DepthFade: {
                        std::string op = inExpr(0, ("float3(" + std::to_string(n->vecVal.x) + "f, 0, 0)").c_str());
                        std::string fd = inExpr(1, ("float3(" + std::to_string(std::max(n->vecVal.y, 0.01f)) + "f, 0, 0)").c_str());
                        expr << "saturate(" << op << ".x * saturate(length(gCameraPosAndMode.xyz - input.worldPos) / max(" << fd << ".x, 0.01f))).xxx";
                        break;
                    }
                    case NodeKind::Noise: {
                        std::string p = inExpr(0, "input.worldPos");
                        std::string s = inExpr(1, ("float3(" + std::to_string(n->vecVal.x) + "f, 1.0f, 1.0f)").c_str());
                        expr << "StrataNoise3D(" << p << " * " << s << ".x).xxx";
                        break;
                    }
                    case NodeKind::TexCoord: {
                        std::ostringstream uvExpr;
                        uvExpr << "(input.uv * float2(" << n->vecVal.x << "f, " << n->vecVal.y << "f) + float2(" << n->vecVal.z << "f, " << n->vecVal.w << "f))";
                        std::string s = uvExpr.str();
                        if (std::abs(n->uvRotation) > 1e-4f) {
                            const f32 rad = DegToRad(n->uvRotation);
                            s = "StrataRotateUV(" + s + ", float2(0.5f, 0.5f), " + std::to_string(rad) + "f)";
                        }
                        if (n->unMirrorU || n->unMirrorV) {
                            s = "StrataUnMirrorUV(" + s + ", " + (n->unMirrorU ? "1.0f" : "0.0f") + ", " + (n->unMirrorV ? "1.0f" : "0.0f") + ")";
                        }
                        expr << "float3(" << s << ", 0.0f)";
                        break;
                    }
                    case NodeKind::Panner: {
                        std::string uv = inExpr(0, "float3(input.uv, 0.0f)");
                        std::string t  = inExpr(1, "float3(gGraphTimeAndViewport.x, 0.0f, 0.0f)");
                        expr << "float3(" << uv << ".xy + float2(" << n->vecVal.x << "f, " << n->vecVal.y << "f) * " << t << ".x, 0.0f)";
                        break;
                    }
                    case NodeKind::Rotator: {
                        std::string uv = inExpr(0, "float3(input.uv, 0.0f)");
                        std::string t  = inExpr(1, "float3(gGraphTimeAndViewport.x, 0.0f, 0.0f)");
                        expr << "float3(StrataRotateUV(" << uv << ".xy, float2(" << n->vecVal.x << "f, " << n->vecVal.y << "f), " << t << ".x * " << n->vecVal.z << "f), 0.0f)";
                        break;
                    }
                    case NodeKind::WorldPosition:      expr << "input.worldPos"; break;
                    case NodeKind::ObjectPosition:     expr << "mul(gWorld, float4(0.0f, 0.0f, 0.0f, 1.0f)).xyz"; break;
                    case NodeKind::ScreenPosition:     expr << "float3(input.pos.xy / max(gGraphTimeAndViewport.zw, 1.0f), 0.0f)"; break;
                    case NodeKind::VertexNormalWS:     expr << "normalize(input.normal)"; break;
                    case NodeKind::PixelNormalWS:      expr << "N"; break;
                    case NodeKind::CameraVectorWS:     expr << "V"; break;
                    case NodeKind::ReflectionVectorWS: expr << "reflect(-V, N)"; break;
                    case NodeKind::TransformVector:    expr << "normalize(mul((float3x3)gWorld, " << inExpr(0, "float3(0,1,0)") << "))"; break;
                    case NodeKind::FlattenNormal: {
                        std::string nn = inExpr(0, "float3(0,0,1)");
                        std::string fl = inExpr(1, ("float3(" + std::to_string(n->vecVal.x) + "f, 0.0f, 0.0f)").c_str());
                        expr << "normalize(lerp(" << nn << ", float3(0.0f, 0.0f, 1.0f), saturate(" << fl << ".x)))";
                        break;
                    }
                    case NodeKind::BlendAngleCorrectedNormals:
                        expr << "StrataBlendNormals(" << inExpr(0, "float3(0,0,1)") << ", " << inExpr(1, "float3(0,0,1)") << ")";
                        break;
                    case NodeKind::DeriveNormalZ: {
                        std::string xy = inExpr(0, "float3(0,0,0)");
                        expr << "float3(" << xy << ".xy, sqrt(saturate(1.0f - dot(" << xy << ".xy, " << xy << ".xy))))";
                        break;
                    }
                    case NodeKind::Add:          expr << "(" << inExpr(0, "0.0f") << " + " << inExpr(1, "0.0f") << ")"; break;
                    case NodeKind::Subtract:     expr << "(" << inExpr(0, "0.0f") << " - " << inExpr(1, "0.0f") << ")"; break;
                    case NodeKind::Multiply:     expr << "(" << inExpr(0, "1.0f") << " * " << inExpr(1, "1.0f") << ")"; break;
                    case NodeKind::Divide:       expr << "(" << inExpr(0, "1.0f") << " / max(" << inExpr(1, "1.0f") << ", 1e-5f))"; break;
                    case NodeKind::Lerp:         expr << "lerp(" << inExpr(0, "0.0f") << ", " << inExpr(1, "1.0f") << ", saturate(" << inExpr(2, "0.5f") << ".x))"; break;
                    case NodeKind::OneMinus:     expr << "(1.0f - " << inExpr(0, "0.5f") << ")"; break;
                    case NodeKind::Power:        expr << "pow(max(" << inExpr(0, "0.5f") << ", 0.0f), " << inExpr(1, "2.0f") << ".x)"; break;
                    case NodeKind::Clamp:        expr << "clamp(" << inExpr(0, "0.5f") << ", " << n->clampMin << "f, " << n->clampMax << "f)"; break;
                    case NodeKind::Saturate:     expr << "saturate(" << inExpr(0, "0.5f") << ")"; break;
                    case NodeKind::Abs:          expr << "abs(" << inExpr(0, "0.0f") << ")"; break;
                    case NodeKind::Floor:        expr << "floor(" << inExpr(0, "0.0f") << ")"; break;
                    case NodeKind::Ceil:         expr << "ceil(" << inExpr(0, "0.0f") << ")"; break;
                    case NodeKind::Frac:         expr << "frac(" << inExpr(0, "0.0f") << ")"; break;
                    case NodeKind::Min:          expr << "min(" << inExpr(0, "0.0f") << ", " << inExpr(1, "1.0f") << ")"; break;
                    case NodeKind::Max:          expr << "max(" << inExpr(0, "0.0f") << ", " << inExpr(1, "1.0f") << ")"; break;
                    case NodeKind::Sine:         expr << "sin(" << inExpr(0, "0.0f") << ")"; break;
                    case NodeKind::Cosine:       expr << "cos(" << inExpr(0, "0.0f") << ")"; break;
                    case NodeKind::DotProduct:   expr << "dot(" << inExpr(0, "float3(0,1,0)") << ", " << inExpr(1, "float3(0,1,0)") << ").xxx"; break;
                    case NodeKind::CrossProduct: expr << "cross(" << inExpr(0, "float3(1,0,0)") << ", " << inExpr(1, "float3(0,1,0)") << ")"; break;
                    case NodeKind::Normalize:    expr << "normalize(" << inExpr(0, "float3(0,1,0)") << ")"; break;
                    case NodeKind::Fresnel: {
                        std::string e = inExpr(0, ("float3(" + std::to_string(n->vecVal.x) + "f, 1.0f, 1.0f)").c_str());
                        std::string b = inExpr(1, ("float3(" + std::to_string(n->vecVal.y) + "f, 1.0f, 1.0f)").c_str());
                        expr << "saturate(" << b << ".x + (1.0f - " << b << ".x) * pow(1.0f - saturate(dot(N, V)), " << e << ".x)).xxx";
                        break;
                    }
                    case NodeKind::Desaturation: {
                        std::string c = inExpr(0, "float3(1,1,1)");
                        std::string f = inExpr(1, ("float3(" + std::to_string(n->vecVal.x) + "," + std::to_string(n->vecVal.x) + "," + std::to_string(n->vecVal.x) + ")").c_str());
                        expr << "lerp(" << c << ", dot(" << c << ", float3(0.2126f, 0.7152f, 0.0722f)).xxx, saturate(" << f << ".x))";
                        break;
                    }
                    case NodeKind::HueShift: {
                        std::string c = inExpr(0, "float3(1,1,1)");
                        std::string h = inExpr(1, ("float3(" + std::to_string(n->vecVal.x) + ",0,0)").c_str());
                        expr << "StrataHueShift(" << c << ", " << h << ".x)";
                        break;
                    }
                    case NodeKind::HSVAdjust: {
                        std::string c = inExpr(0, "float3(1,1,1)");
                        std::string h = inExpr(1, ("float3(" + std::to_string(n->vecVal.x) + ",0,0)").c_str());
                        std::string s = inExpr(2, ("float3(" + std::to_string(n->vecVal.y) + ",0,0)").c_str());
                        std::string v = inExpr(3, ("float3(" + std::to_string(n->vecVal.z) + ",0,0)").c_str());
                        expr << "StrataHSVAdjust(" << c << ", " << h << ".x, " << s << ".x, " << v << ".x)";
                        break;
                    }
                    case NodeKind::BrightnessContrast: {
                        std::string c  = inExpr(0, "float3(1,1,1)");
                        std::string br = inExpr(1, ("float3(" + std::to_string(n->vecVal.x) + ",0,0)").c_str());
                        std::string ct = inExpr(2, ("float3(" + std::to_string(n->vecVal.y) + ",0,0)").c_str());
                        expr << "StrataBrightnessContrast(" << c << ", " << br << ".x, " << ct << ".x, " << n->vecVal.z << "f)";
                        break;
                    }
                    case NodeKind::CheapContrast: {
                        std::string c  = inExpr(0, "float3(0.5f,0.5f,0.5f)");
                        std::string ct = inExpr(1, ("float3(" + std::to_string(n->vecVal.x) + ",0,0)").c_str());
                        expr << "saturate(lerp(-" << ct << ".xxx, 1.0f + " << ct << ".xxx, " << c << "))";
                        break;
                    }
                    case NodeKind::ColorBalance: {
                        std::string c  = inExpr(0, "float3(1,1,1)");
                        std::string tp = inExpr(1, ("float3(" + std::to_string(n->vecVal.x) + ",0,0)").c_str());
                        std::string tn = inExpr(2, ("float3(" + std::to_string(n->vecVal.y) + ",0,0)").c_str());
                        std::string gm = inExpr(3, ("float3(" + std::to_string(n->vecVal.z) + ",0,0)").c_str());
                        expr << "StrataColorBalance(" << c << ", " << tp << ".x, " << tn << ".x, " << gm << ".x, " << n->vecVal.w << "f)";
                        break;
                    }
                    case NodeKind::Levels: {
                        std::string c  = inExpr(0, "float3(0.5f,0.5f,0.5f)");
                        std::string mn = inExpr(1, ("float3(" + std::to_string(n->vecVal.x) + ",0,0)").c_str());
                        std::string mx = inExpr(2, ("float3(" + std::to_string(n->vecVal.y) + ",0,0)").c_str());
                        std::string gm = inExpr(3, ("float3(" + std::to_string(n->vecVal.z) + ",0,0)").c_str());
                        expr << "StrataLevels(" << c << ", " << mn << ".x, " << mx << ".x, " << gm << ".x)";
                        break;
                    }
                    case NodeKind::InvertColor: {
                        std::string c = inExpr(0, "float3(1,1,1)");
                        std::string f = inExpr(1, ("float3(" + std::to_string(n->vecVal.x) + ",0,0)").c_str());
                        expr << "lerp(" << c << ", 1.0f - saturate(" << c << "), saturate(" << f << ".x))";
                        break;
                    }
                    case NodeKind::If: {
                        std::string a = inExpr(0, "0.0f");
                        std::string b = inExpr(1, "0.0f");
                        expr << "((" << a << ".x > " << b << ".x) ? " << inExpr(2, "1.0f") << " : ((" << a << ".x < " << b << ".x) ? " << inExpr(4, "0.0f") << " : " << inExpr(3, "0.5f") << "))";
                        break;
                    }
                    case NodeKind::ComponentMask: {
                        std::string x = inExpr(0, "float3(1,1,1)");
                        expr << "float3("
                             << ((n->maskFlags & 1u) ? (x + ".x") : "0.0f") << ", "
                             << ((n->maskFlags & 2u) ? (x + ".y") : "0.0f") << ", "
                             << ((n->maskFlags & 4u) ? (x + ".z") : "0.0f") << ")";
                        break;
                    }
                    case NodeKind::AppendVector:
                        expr << "float3(" << inExpr(0, "0.0f") << ".xy, " << inExpr(1, "0.0f") << ".x)";
                        break;
                    case NodeKind::Reroute:
                    case NodeKind::Custom:
                        expr << inExpr(0, "float3(1,1,1)");
                        break;
                    default:
                        expr << "float3(1.0f, 1.0f, 1.0f)";
                        break;
                }

                body << "    float3 " << varName << " = " << expr.str() << ";\n";
                visiting.erase(nodeId);
                emitted.insert(nodeId);
            }

            if (n->kind == NodeKind::TextureSample || n->kind == NodeKind::TextureSampleParameter2D) {
                if (outPin == 1u) return varName + ".xxx";
                if (outPin == 2u) return varName + ".yyy";
                if (outPin == 3u) return varName + ".zzz";
            }
            return varName;
        };

        auto outExpr = [&](u32 pin, const char* defExpr) -> std::string {
            if (const auto* l = g.FindInputLink(g.outputNodeId, pin)) return emitNode(l->fromNode, l->fromPin);
            return defExpr;
        };

        const std::string globalUv = outExpr(13, "float3(baseUV, 0.0f)");
        const std::string baseCol  = outExpr(0,  "gBaseColorAndMetallic.rgb");
        const std::string metallic = outExpr(1,  "gBaseColorAndMetallic.www");
        const std::string rough    = outExpr(2,  "gGlobalParams.zzz");
        const std::string emissive = outExpr(3,  "gEmissiveAndIntensity.rgb");
        const std::string emInt    = outExpr(4,  "gEmissiveAndIntensity.www");
        const std::string specExpr = outExpr(9,  "float3(gUvAndMatParams.z, gUvAndMatParams.z, gUvAndMatParams.z)");
        const std::string aoExpr   = outExpr(10, "float3(gUvAndMatParams.y, gUvAndMatParams.y, gUvAndMatParams.y)");

        std::ostringstream ss;
        ss << "// Auto-generated by Strata Material Graph v3 (StrataEngine Strata Parity + UV Transform)\n";
        ss << "cbuffer PerObject : register(b0) {\n";
        ss << "    float4x4 gMVP;\n";
        ss << "    float4x4 gWorld;\n";
        ss << "    float4   gBaseColorAndMetallic;\n";
        ss << "    float4   gEmissiveAndIntensity;\n";
        ss << "    float4   gCameraPosAndMode;\n";
        ss << "    float4   gCamForwardAndNear;\n";
        ss << "    float4   gGlobalParams;\n";
        ss << "    float4   gClusterParams;\n";
        ss << "    float4   gLobeParams0;\n";
        ss << "    float4   gLobeParams1;\n";
        ss << "    float4   gWeatherParams;\n";
        ss << "    float4   gEnvParams;\n";
        ss << "    float4x4 gLightViewProj[16];\n";
        ss << "    float4   gUvTilingOffset;\n";
        ss << "    float4   gUvAndMatParams;\n";
        ss << "    float4   gColorGrade0;\n";
        ss << "    float4   gColorGrade1;\n";
        ss << "    float4   gGraphTimeAndViewport;\n";
        ss << "};\n\n";
        ss << "Texture2D<float4> gAlbedoMap         : register(t6);\n";
        ss << "Texture2D<float4> gNormalMap         : register(t7);\n";
        ss << "Texture2D<float4> gRoughnessMetalMap : register(t8);\n";
        ss << "SamplerState      gLinearWrap        : register(s2);\n\n";
        ss << "struct PSIn {\n";
        ss << "    float4 pos      : SV_POSITION;\n";
        ss << "    float3 normal   : NORMAL;\n";
        ss << "    float3 worldPos : TEXCOORD0;\n";
        ss << "    float2 uv       : TEXCOORD1;\n";
        ss << "};\n\n";
        ss << "struct MatAttr { float3 baseColor; float metallic; float roughness; float3 emissive; };\n";
        ss << "MatAttr DefaultMatAttr() { MatAttr a; a.baseColor = float3(0.75f,0.78f,0.85f); a.metallic = 0.1f; a.roughness = 0.5f; a.emissive = 0.0f; return a; }\n";
        ss << "MatAttr BlendMatAttr(MatAttr a, MatAttr b, float t) {\n";
        ss << "    MatAttr o; o.baseColor = lerp(a.baseColor, b.baseColor, t); o.metallic = lerp(a.metallic, b.metallic, t);\n";
        ss << "    o.roughness = lerp(a.roughness, b.roughness, t); o.emissive = lerp(a.emissive, b.emissive, t); return o;\n";
        ss << "}\n";
        ss << "float StrataHash31(float3 p) { p = frac(p * 0.1031f); p += dot(p, p.yzx + 33.33f); return frac((p.x + p.y) * p.z); }\n";
        ss << "float StrataNoise3D(float3 p) {\n";
        ss << "    float3 i = floor(p); float3 f = frac(p); f = f * f * (3.0f - 2.0f * f);\n";
        ss << "    return lerp(lerp(lerp(StrataHash31(i+float3(0,0,0)), StrataHash31(i+float3(1,0,0)), f.x),\n";
        ss << "                     lerp(StrataHash31(i+float3(0,1,0)), StrataHash31(i+float3(1,1,0)), f.x), f.y),\n";
        ss << "                lerp(lerp(StrataHash31(i+float3(0,0,1)), StrataHash31(i+float3(1,0,1)), f.x),\n";
        ss << "                     lerp(StrataHash31(i+float3(0,1,1)), StrataHash31(i+float3(1,1,1)), f.x), f.y), f.z);\n";
        ss << "}\n";
        ss << "float2 StrataRotateUV(float2 uv, float2 center, float angle) { float s, c; sincos(angle, s, c); float2 d = uv - center; return float2(d.x*c - d.y*s, d.x*s + d.y*c) + center; }\n";
        ss << "float2 StrataUnMirrorUV(float2 uv, float mu, float mv) { if (mu > 0.5f) uv.x = abs(uv.x); if (mv > 0.5f) uv.y = abs(uv.y); return uv; }\n";
        ss << "float3 StrataBlendNormals(float3 baseN, float3 detailN) { float3 t = baseN + float3(0,0,1); float3 u = detailN * float3(-1,-1,1); return normalize(t * dot(t, u) - u * t.z); }\n";
        ss << "float3 MF_EdgeWear(float3 col, float3 N, float3 V, float amt) { float f = pow(1.0f - saturate(dot(N, V)), 3.0f); return lerp(col, float3(0.92f, 0.90f, 0.85f), saturate(f * amt * 1.5f)); }\n";
        ss << "float3 MF_PulseGlow(float3 col, float t, float spd) { return col * (0.4f + 0.6f * abs(sin(t * (1.0f + spd * 4.0f)))); }\n";
        ss << "float3 MF_TriplanarMask(float3 col, float3 wp, float3 N, float scale) { float n = StrataNoise3D(wp * max(scale, 0.25f)); return lerp(col * 0.5f, col, smoothstep(0.25f, 0.75f, n * (0.5f + 0.5f * abs(N.y)))); }\n";
        ss << "float3 StrataHueShift(float3 col, float shift) { float s, c; sincos(shift * 6.2831853f, s, c); float3 k = float3(0.57735027f, 0.57735027f, 0.57735027f); return saturate(col * c + cross(k, col) * s + k * dot(k, col) * (1.0f - c)); }\n";
        ss << "float3 StrataHSVAdjust(float3 col, float h, float s, float v) { float3 r = StrataHueShift(col, h); float l = dot(r, float3(0.2126f, 0.7152f, 0.0722f)); return max(lerp(float3(l,l,l), r, max(s, 0.0f)) * max(v, 0.0f), 0.0f); }\n";
        ss << "float3 StrataBrightnessContrast(float3 col, float br, float ct, float ev) { return max(((col - 0.5f) * max(ct, 0.0f) + 0.5f + br) * exp2(ev), 0.0f); }\n";
        ss << "float3 StrataColorBalance(float3 col, float temp, float tint, float gamma, float gain) { float3 c = col * max(gain, 0.0f); c.r *= (1.0f + temp * 0.25f + tint * 0.10f); c.g *= (1.0f - tint * 0.20f); c.b *= (1.0f - temp * 0.25f + tint * 0.10f); return pow(max(c, 0.0f), rcp(max(gamma, 0.05f))); }\n";
        ss << "float3 StrataLevels(float3 col, float inMin, float inMax, float gamma) { float3 t = saturate((col - inMin) / max(inMax - inMin, 0.001f)); return pow(t, rcp(max(gamma, 0.05f))); }\n\n";
        ss << "float4 PSMain(PSIn input) : SV_TARGET {\n";
        ss << "    float3 N = normalize(input.normal);\n";
        ss << "    float3 V = normalize(gCameraPosAndMode.xyz - input.worldPos);\n";
        ss << "    float2 uvTile = (abs(gUvTilingOffset.x) > 1e-5f || abs(gUvTilingOffset.y) > 1e-5f) ? gUvTilingOffset.xy : float2(1.0f, 1.0f);\n";
        ss << "    float2 baseUV = input.uv * uvTile + gUvTilingOffset.zw;\n";
        ss << "    if (abs(gUvAndMatParams.x) > 1e-4f) baseUV = StrataRotateUV(baseUV, float2(0.5f, 0.5f), gUvAndMatParams.x);\n";
        ss << body.str();
        ss << "    float2 finalUV   = " << globalUv << ".xy;\n";
        ss << "    float3 albedo    = saturate(" << baseCol << ");\n";
        ss << "    float  metallic  = saturate(" << metallic << ".x);\n";
        ss << "    float  roughness = clamp(" << rough << ".x, 0.05f, 1.0f);\n";
        ss << "    float  specular  = saturate(" << specExpr << ".x);\n";
        ss << "    float  matAO     = saturate(" << aoExpr << ".x);\n";
        ss << "    float3 emissive  = max(" << emissive << ", 0.0f) * max(" << emInt << ".x, 0.0f);\n\n";
        ss << "    if (gUvAndMatParams.w > 0.5f) return float4(max(albedo + emissive, 0.0f), 1.0f);\n";
        ss << "    float3 L = normalize(float3(0.55f, 0.80f, 0.35f));\n";
        ss << "    float3 H = normalize(V + L);\n";
        ss << "    float  ndotl = saturate(dot(N, L));\n";
        ss << "    float  ndoth = saturate(dot(N, H));\n";
        ss << "    float  specPow = lerp(128.0f, 4.0f, roughness);\n";
        ss << "    float  dF0 = 0.08f * specular;\n";
        ss << "    float3 f0 = lerp(float3(dF0, dF0, dF0), albedo, metallic);\n";
        ss << "    float3 diff = albedo * (1.0f - metallic) * (gGlobalParams.x + ndotl * 0.85f + (0.5f + 0.5f * N.y) * 0.15f);\n";
        ss << "    float3 spec = f0 * pow(ndoth, specPow) * ndotl * 1.25f;\n";
        ss << "    return float4(max((diff + spec) * matAO + emissive, 0.0f), 1.0f);\n";
        ss << "}\n";
        return ss.str();
    }
};

} // namespace StrataEngine::MaterialGraph
