#pragma once

#include "Assets/MaterialAssetManager.hpp"
#include "Core/ECS.hpp"
#include "Core/Types.hpp"

#include <imgui.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace StrataEngine::MaterialGraph {

enum class PinType : u8 {
    Float      = 0,
    Vec2       = 1,
    Vec3       = 2,
    Vec4       = 3,
    Tex2D      = 4,
    Bool       = 5,
    Attributes = 6
};

enum class NodeKind : u8 {
    PbrOutput = 0,

    // 1. Constants
    Constant,
    Constant2Vector,
    Constant3Vector,
    Constant4Vector,
    Time,

    // 2. Parameters
    ScalarParameter,
    VectorParameter,
    TextureSampleParameter2D,
    StaticBoolParameter,
    StaticSwitchParameter,
    CollectionParameter,

    // 3. Textures & Scene
    TextureSample,
    TextureObject,
    Noise,
    SceneTexture,
    SceneDepth,
    PixelDepth,
    DepthFade,

    // 4. Math
    Add,
    Subtract,
    Multiply,
    Divide,
    Lerp,
    OneMinus,
    Power,
    Clamp,
    Saturate,
    Abs,
    Floor,
    Ceil,
    Frac,
    Min,
    Max,
    Sine,
    Cosine,
    DotProduct,
    CrossProduct,
    Normalize,
    Fresnel,
    Desaturation,

    // 5. Coordinates & Vectors
    TexCoord,
    Panner,
    Rotator,
    WorldPosition,
    ObjectPosition,
    ScreenPosition,
    VertexNormalWS,
    PixelNormalWS,
    CameraVectorWS,
    ReflectionVectorWS,
    TransformVector,

    // 6. Normals
    FlattenNormal,
    BlendAngleCorrectedNormals,
    DeriveNormalZ,

    // 7. Utility & Attributes
    If,
    ComponentMask,
    AppendVector,
    Custom,
    Reroute,
    Comment,
    MakeMaterialAttributes,
    BreakMaterialAttributes,
    BlendMaterialAttributes,
    MaterialFunctionCall,
    QualitySwitch,
    FeatureLevelSwitch,

    // 8. Color Correction (StrataEngine + Artist Grading)
    HueShift,
    HSVAdjust,
    BrightnessContrast,
    CheapContrast,
    ColorBalance,
    Levels,
    InvertColor
};

// Colección global de parámetros compartidos (Material Parameter Collection)
struct MaterialParameterCollection {
    Vec4 globalTint      = Vec4(1.0f, 0.95f, 0.85f, 1.0f);
    f32  globalWetness   = 0.0f;
    f32  globalWindSpeed = 1.0f;
    f32  globalEmission  = 1.0f;
    int  qualityTier     = 2; // 0=Low, 1=Medium, 2=High/Epic

    static MaterialParameterCollection& Get() noexcept {
        static MaterialParameterCollection instance;
        return instance;
    }
};

struct PinDef {
    const char* name = "";
    PinType     type = PinType::Float;
};

struct MatNode {
    u32         id    = 0;
    NodeKind    kind  = NodeKind::Constant;
    std::string title;
    std::string paramName;
    std::string paramGroup = "Default";
    ImVec2      pos   = ImVec2(0.0f, 0.0f);
    ImVec2      size  = ImVec2(175.0f, 95.0f);

    Vec4        vecVal        = Vec4(0.8f, 0.8f, 0.85f, 1.0f);
    bool        boolVal       = true;
    f32         clampMin      = 0.0f;
    f32         clampMax      = 1.0f;
    u8          maskFlags     = 0x7;
    int         modeIndex     = 0; // CollectionParameter, MaterialFunctionCall, SceneTexture, Switches
    // StrataEngine TexCoord & Sampler properties
    f32         uvRotation    = 0.0f;
    int         coordIndex    = 0;
    bool        unMirrorU     = false;
    bool        unMirrorV     = false;
    bool        lockUniformUV = true;
    int         samplerType   = 0; // 0=Color(sRGB), 1=Linear, 2=Normal, 3=Masks(ORM), 4=Grayscale
    int         samplerSource = 0; // 0=Wrap, 1=Clamp, 2=Mirror
    int         mipValueMode  = 0; // 0=None, 1=MipLevel, 2=MipBias
    f32         mipValue      = 0.0f;
    std::string texPath;
    std::string customCode    = "return A * 0.5f;";
};

struct MaterialDetails {
    int  domain               = 0; // 0=Surface, 1=PostProcess, 2=Decal, 3=UI
    int  blendMode            = 0; // 0=Opaque, 1=Masked, 2=Translucent, 3=Additive
    int  shadingModel         = 0; // 0=DefaultLit, 1=Unlit, 2=ClearCoat, 3=Cloth, 4=Anisotropic
    bool twoSided             = false;
    bool castShadow           = true;
    f32  opacityMaskClipValue = 0.3333f;
    f32  opacity              = 1.0f;
    f32  ior                  = 1.52f;
    f32  specular             = 0.5f;
    f32  ambientOcclusion     = 1.0f;
    f32  clearCoatWeight      = 0.0f;
    f32  clearCoatRoughness   = 0.15f;
    f32  clearCoatF0          = 0.04f;
    f32  anisotropy           = 0.0f;
    f32  anisotropyAngle      = 0.0f;
    f32  porosity             = 0.5f;
    Vec3 sheenColor           = Vec3(0.95f, 0.90f, 0.85f);
    // Built-in Material UV Transform (typed + slider, overridden if a TexCoord is wired)
    Vec2 uvTiling             = Vec2(1.0f, 1.0f);
    Vec2 uvOffset             = Vec2(0.0f, 0.0f);
    f32  uvRotationDeg        = 0.0f;
    bool uvLockUniform        = true;
};

struct MatLink {
    u32 id       = 0;
    u32 fromNode = 0;
    u32 fromPin  = 0;
    u32 toNode   = 0;
    u32 toPin    = 0;
};

struct GraphData {
    std::vector<MatNode> nodes;
    std::vector<MatLink> links;
    MaterialDetails      details;
    u32 nextNodeId   = 1;
    u32 nextLinkId   = 1;
    u32 outputNodeId = 0;

    MatNode* FindNode(u32 id) noexcept {
        for (auto& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }

    const MatNode* FindNode(u32 id) const noexcept {
        for (const auto& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }

    const MatLink* FindInputLink(u32 toNode, u32 toPin) const noexcept {
        for (const auto& l : links) {
            if (l.toNode == toNode && l.toPin == toPin) return &l;
        }
        return nullptr;
    }
};

inline const char* GetDefaultNodeTitle(NodeKind k) noexcept {
    switch (k) {
        case NodeKind::PbrOutput:                  return "PBR Output";
        case NodeKind::Constant:                   return "Constant";
        case NodeKind::Constant2Vector:            return "Constant2Vector";
        case NodeKind::Constant3Vector:            return "Constant3Vector";
        case NodeKind::Constant4Vector:            return "Constant4Vector";
        case NodeKind::Time:                       return "Time";
        case NodeKind::ScalarParameter:            return "ScalarParameter";
        case NodeKind::VectorParameter:            return "VectorParameter";
        case NodeKind::TextureSampleParameter2D:   return "TextureSampleParam2D";
        case NodeKind::StaticBoolParameter:        return "StaticBoolParam";
        case NodeKind::StaticSwitchParameter:      return "StaticSwitchParam";
        case NodeKind::CollectionParameter:        return "CollectionParam";
        case NodeKind::TextureSample:              return "TextureSample";
        case NodeKind::TextureObject:              return "TextureObject";
        case NodeKind::Noise:                      return "Noise (3D)";
        case NodeKind::SceneTexture:               return "SceneTexture";
        case NodeKind::SceneDepth:                 return "SceneDepth";
        case NodeKind::PixelDepth:                 return "PixelDepth";
        case NodeKind::DepthFade:                  return "DepthFade";
        case NodeKind::Add:                        return "Add";
        case NodeKind::Subtract:                   return "Subtract";
        case NodeKind::Multiply:                   return "Multiply";
        case NodeKind::Divide:                     return "Divide";
        case NodeKind::Lerp:                       return "Lerp";
        case NodeKind::OneMinus:                   return "OneMinus (1-X)";
        case NodeKind::Power:                      return "Power";
        case NodeKind::Clamp:                      return "Clamp";
        case NodeKind::Saturate:                   return "Saturate";
        case NodeKind::Abs:                        return "Abs";
        case NodeKind::Floor:                      return "Floor";
        case NodeKind::Ceil:                       return "Ceil";
        case NodeKind::Frac:                       return "Frac";
        case NodeKind::Min:                        return "Min";
        case NodeKind::Max:                        return "Max";
        case NodeKind::Sine:                       return "Sine";
        case NodeKind::Cosine:                     return "Cosine";
        case NodeKind::DotProduct:                 return "DotProduct";
        case NodeKind::CrossProduct:               return "CrossProduct";
        case NodeKind::Normalize:                  return "Normalize";
        case NodeKind::Fresnel:                    return "Fresnel";
        case NodeKind::Desaturation:               return "Desaturation";
        case NodeKind::TexCoord:                   return "TexCoord";
        case NodeKind::Panner:                     return "Panner";
        case NodeKind::Rotator:                    return "Rotator";
        case NodeKind::WorldPosition:              return "WorldPosition";
        case NodeKind::ObjectPosition:             return "ObjectPosition";
        case NodeKind::ScreenPosition:             return "ScreenPosition";
        case NodeKind::VertexNormalWS:             return "VertexNormalWS";
        case NodeKind::PixelNormalWS:              return "PixelNormalWS";
        case NodeKind::CameraVectorWS:             return "CameraVectorWS";
        case NodeKind::ReflectionVectorWS:         return "ReflectionVectorWS";
        case NodeKind::TransformVector:            return "TransformVector";
        case NodeKind::FlattenNormal:              return "FlattenNormal";
        case NodeKind::BlendAngleCorrectedNormals: return "BlendNormals";
        case NodeKind::DeriveNormalZ:              return "DeriveNormalZ";
        case NodeKind::If:                         return "If (Compare)";
        case NodeKind::ComponentMask:              return "ComponentMask";
        case NodeKind::AppendVector:               return "AppendVector";
        case NodeKind::Custom:                     return "Custom HLSL";
        case NodeKind::Reroute:                    return "Reroute";
        case NodeKind::Comment:                    return "Comment";
        case NodeKind::MakeMaterialAttributes:     return "MakeMatAttributes";
        case NodeKind::BreakMaterialAttributes:    return "BreakMatAttributes";
        case NodeKind::BlendMaterialAttributes:    return "BlendMatAttributes";
        case NodeKind::MaterialFunctionCall:       return "MaterialFunction";
        case NodeKind::QualitySwitch:              return "QualitySwitch";
        case NodeKind::FeatureLevelSwitch:         return "FeatureLevelSwitch";
        case NodeKind::HueShift:                   return "HueShift";
        case NodeKind::HSVAdjust:                  return "HSV Adjust";
        case NodeKind::BrightnessContrast:         return "Brightness/Contrast";
        case NodeKind::CheapContrast:              return "CheapContrast";
        case NodeKind::ColorBalance:               return "Color Balance";
        case NodeKind::Levels:                     return "Levels";
        case NodeKind::InvertColor:                return "Invert Color";
        default:                                   return "Node";
    }
}

inline std::vector<PinDef> GetInputPins(NodeKind k) {
    switch (k) {
        case NodeKind::PbrOutput:
            return {
                {"Base Color",   PinType::Vec3},
                {"Metallic",     PinType::Float},
                {"Roughness",    PinType::Float},
                {"Emissive",     PinType::Vec3},
                {"Emissive I",   PinType::Float},
                {"Albedo Map",   PinType::Tex2D},
                {"Normal Map",   PinType::Tex2D},
                {"M/R Map",      PinType::Tex2D},
                {"Normal",       PinType::Vec3},
                {"Specular",     PinType::Float},
                {"Ambient Occl", PinType::Float},
                {"Clear Coat",   PinType::Float},
                {"Coat Rough",   PinType::Float},
                {"UV (TexCoord)",PinType::Vec2}
            };
        case NodeKind::StaticSwitchParameter:
            return { {"True", PinType::Vec3}, {"False", PinType::Vec3}, {"Cond", PinType::Bool} };
        case NodeKind::TextureSample:
        case NodeKind::TextureSampleParameter2D:
            return { {"UVs", PinType::Vec2}, {"Tex", PinType::Tex2D} };
        case NodeKind::SceneTexture:
            return { {"UVs", PinType::Vec2} };
        case NodeKind::DepthFade:
            return { {"Opacity", PinType::Float}, {"FadeDist", PinType::Float} };
        case NodeKind::Noise:
            return { {"Pos", PinType::Vec3}, {"Scale", PinType::Float} };
        case NodeKind::Panner:
        case NodeKind::Rotator:
            return { {"UV", PinType::Vec2}, {"Time", PinType::Float} };
        case NodeKind::FlattenNormal:
            return { {"Normal", PinType::Vec3}, {"Flatness", PinType::Float} };
        case NodeKind::BlendAngleCorrectedNormals:
            return { {"BaseN", PinType::Vec3}, {"DetailN", PinType::Vec3} };
        case NodeKind::DeriveNormalZ:
            return { {"XY", PinType::Vec2} };
        case NodeKind::TransformVector:
            return { {"Vec", PinType::Vec3} };
        case NodeKind::MakeMaterialAttributes:
            return { {"BaseColor", PinType::Vec3}, {"Metallic", PinType::Float}, {"Roughness", PinType::Float}, {"Emissive", PinType::Vec3} };
        case NodeKind::BreakMaterialAttributes:
            return { {"Attrs", PinType::Attributes} };
        case NodeKind::BlendMaterialAttributes:
            return { {"A", PinType::Attributes}, {"B", PinType::Attributes}, {"Alpha", PinType::Float} };
        case NodeKind::MaterialFunctionCall:
            return { {"InColor", PinType::Vec3}, {"Param", PinType::Float} };
        case NodeKind::QualitySwitch:
            return { {"Low", PinType::Vec3}, {"Medium", PinType::Vec3}, {"High", PinType::Vec3} };
        case NodeKind::FeatureLevelSwitch:
            return { {"SM5", PinType::Vec3}, {"SM6", PinType::Vec3} };
        case NodeKind::Add:
        case NodeKind::Subtract:
        case NodeKind::Multiply:
        case NodeKind::Divide:
        case NodeKind::Min:
        case NodeKind::Max:
        case NodeKind::DotProduct:
        case NodeKind::CrossProduct:
            return { {"A", PinType::Vec3}, {"B", PinType::Vec3} };
        case NodeKind::Lerp:
            return { {"A", PinType::Vec3}, {"B", PinType::Vec3}, {"Alpha", PinType::Float} };
        case NodeKind::Power:
            return { {"Base", PinType::Vec3}, {"Exp", PinType::Float} };
        case NodeKind::OneMinus:
        case NodeKind::Clamp:
        case NodeKind::Saturate:
        case NodeKind::Abs:
        case NodeKind::Floor:
        case NodeKind::Ceil:
        case NodeKind::Frac:
        case NodeKind::Sine:
        case NodeKind::Cosine:
        case NodeKind::Normalize:
        case NodeKind::ComponentMask:
            return { {"In", PinType::Vec3} };
        case NodeKind::Fresnel:
            return { {"Exp", PinType::Float}, {"BaseRefl", PinType::Float} };
        case NodeKind::Desaturation:
            return { {"Color", PinType::Vec3}, {"Fraction", PinType::Float} };
        case NodeKind::HueShift:
            return { {"Color", PinType::Vec3}, {"HueShift", PinType::Float} };
        case NodeKind::HSVAdjust:
            return { {"Color", PinType::Vec3}, {"Hue", PinType::Float}, {"Sat", PinType::Float}, {"Val", PinType::Float} };
        case NodeKind::BrightnessContrast:
            return { {"Color", PinType::Vec3}, {"Bright", PinType::Float}, {"Contrast", PinType::Float} };
        case NodeKind::CheapContrast:
            return { {"In", PinType::Vec3}, {"Contrast", PinType::Float} };
        case NodeKind::ColorBalance:
            return { {"Color", PinType::Vec3}, {"Temp", PinType::Float}, {"Tint", PinType::Float}, {"Gamma", PinType::Float} };
        case NodeKind::Levels:
            return { {"Color", PinType::Vec3}, {"InMin", PinType::Float}, {"InMax", PinType::Float}, {"Gamma", PinType::Float} };
        case NodeKind::InvertColor:
            return { {"Color", PinType::Vec3}, {"Factor", PinType::Float} };
        case NodeKind::If:
            return { {"A", PinType::Float}, {"B", PinType::Float}, {"A>B", PinType::Vec3}, {"A==B", PinType::Vec3}, {"A<B", PinType::Vec3} };
        case NodeKind::AppendVector:
            return { {"A", PinType::Vec2}, {"B", PinType::Float} };
        case NodeKind::Custom:
            return { {"A", PinType::Vec3}, {"B", PinType::Vec3} };
        case NodeKind::Reroute:
            return { {"", PinType::Vec3} };
        default:
            return {};
    }
}

inline std::vector<PinDef> GetOutputPins(NodeKind k) {
    switch (k) {
        case NodeKind::PbrOutput:
        case NodeKind::Comment:                  return {};
        case NodeKind::Constant:
        case NodeKind::Time:
        case NodeKind::ScalarParameter:
        case NodeKind::DotProduct:
        case NodeKind::Fresnel:
        case NodeKind::Noise:
        case NodeKind::SceneDepth:
        case NodeKind::PixelDepth:
        case NodeKind::DepthFade:                return { {"Out", PinType::Float} };
        case NodeKind::Constant2Vector:
        case NodeKind::TexCoord:
        case NodeKind::Panner:
        case NodeKind::Rotator:
        case NodeKind::ScreenPosition:           return { {"UV",  PinType::Vec2} };
        case NodeKind::Constant3Vector:
        case NodeKind::WorldPosition:
        case NodeKind::ObjectPosition:
        case NodeKind::VertexNormalWS:
        case NodeKind::PixelNormalWS:
        case NodeKind::CameraVectorWS:
        case NodeKind::ReflectionVectorWS:
        case NodeKind::TransformVector:
        case NodeKind::FlattenNormal:
        case NodeKind::BlendAngleCorrectedNormals:
        case NodeKind::DeriveNormalZ:
        case NodeKind::SceneTexture:             return { {"RGB", PinType::Vec3} };
        case NodeKind::Constant4Vector:
        case NodeKind::VectorParameter:
        case NodeKind::CollectionParameter:      return { {"RGBA", PinType::Vec4} };
        case NodeKind::TextureObject:            return { {"Tex", PinType::Tex2D} };
        case NodeKind::TextureSample:
        case NodeKind::TextureSampleParameter2D:
            return { {"RGB", PinType::Vec3}, {"R", PinType::Float}, {"G", PinType::Float}, {"B", PinType::Float}, {"A", PinType::Float}, {"Tex", PinType::Tex2D} };
        case NodeKind::StaticBoolParameter:      return { {"Bool", PinType::Bool} };
        case NodeKind::MakeMaterialAttributes:
        case NodeKind::BlendMaterialAttributes:  return { {"Attrs", PinType::Attributes} };
        case NodeKind::BreakMaterialAttributes:
            return { {"BaseColor", PinType::Vec3}, {"Metallic", PinType::Float}, {"Roughness", PinType::Float}, {"Emissive", PinType::Vec3} };
        case NodeKind::Reroute:                  return { {"", PinType::Vec3} };
        default:                                 return { {"Out", PinType::Vec3} };
    }
}

inline ImU32 PinColor(PinType t) noexcept {
    switch (t) {
        case PinType::Float:      return IM_COL32(130, 215, 255, 255);
        case PinType::Vec2:       return IM_COL32(130, 235, 165, 255);
        case PinType::Vec3:       return IM_COL32(255, 195,  90, 255);
        case PinType::Vec4:       return IM_COL32(255, 130, 110, 255);
        case PinType::Tex2D:      return IM_COL32(235, 110, 185, 255);
        case PinType::Bool:       return IM_COL32(220,  75,  75, 255);
        case PinType::Attributes: return IM_COL32(105, 235, 225, 255);
        default:                  return IM_COL32(200, 200, 200, 255);
    }
}

inline ImU32 HeaderColor(NodeKind k) noexcept {
    switch (k) {
        case NodeKind::PbrOutput:                  return IM_COL32( 55, 125,  75, 255);
        case NodeKind::Constant:
        case NodeKind::Constant2Vector:
        case NodeKind::Constant3Vector:
        case NodeKind::Constant4Vector:
        case NodeKind::Time:                       return IM_COL32(140,  95,  45, 255);
        case NodeKind::ScalarParameter:
        case NodeKind::VectorParameter:
        case NodeKind::TextureSampleParameter2D:
        case NodeKind::StaticBoolParameter:
        case NodeKind::StaticSwitchParameter:
        case NodeKind::CollectionParameter:        return IM_COL32( 45, 115, 150, 255);
        case NodeKind::TextureSample:
        case NodeKind::TextureObject:
        case NodeKind::Noise:
        case NodeKind::SceneTexture:
        case NodeKind::SceneDepth:
        case NodeKind::PixelDepth:
        case NodeKind::DepthFade:                  return IM_COL32(145,  55, 105, 255);
        case NodeKind::TexCoord:
        case NodeKind::Panner:
        case NodeKind::Rotator:
        case NodeKind::WorldPosition:
        case NodeKind::ObjectPosition:
        case NodeKind::ScreenPosition:
        case NodeKind::VertexNormalWS:
        case NodeKind::PixelNormalWS:
        case NodeKind::CameraVectorWS:
        case NodeKind::ReflectionVectorWS:
        case NodeKind::TransformVector:            return IM_COL32( 45, 130, 110, 255);
        case NodeKind::FlattenNormal:
        case NodeKind::BlendAngleCorrectedNormals:
        case NodeKind::DeriveNormalZ:              return IM_COL32( 90,  80, 165, 255);
        case NodeKind::MakeMaterialAttributes:
        case NodeKind::BreakMaterialAttributes:
        case NodeKind::BlendMaterialAttributes:
        case NodeKind::MaterialFunctionCall:       return IM_COL32( 40, 135, 135, 255);
        case NodeKind::Custom:
        case NodeKind::If:
        case NodeKind::ComponentMask:
        case NodeKind::AppendVector:
        case NodeKind::QualitySwitch:
        case NodeKind::FeatureLevelSwitch:         return IM_COL32(110,  70, 145, 255);
        case NodeKind::Desaturation:
        case NodeKind::HueShift:
        case NodeKind::HSVAdjust:
        case NodeKind::BrightnessContrast:
        case NodeKind::CheapContrast:
        case NodeKind::ColorBalance:
        case NodeKind::Levels:
        case NodeKind::InvertColor:                return IM_COL32(175,  72, 118, 255);
        case NodeKind::Comment:                    return IM_COL32( 70,  78,  92, 200);
        default:                                   return IM_COL32( 75,  88, 125, 255);
    }
}

inline ImVec2 DefaultNodeSize(NodeKind k) noexcept {
    switch (k) {
        case NodeKind::PbrOutput:                return ImVec2(215.0f, 352.0f);
        case NodeKind::Comment:                  return ImVec2(320.0f, 200.0f);
        case NodeKind::Reroute:                  return ImVec2( 32.0f,  32.0f);
        case NodeKind::If:                       return ImVec2(175.0f, 155.0f);
        case NodeKind::TextureSample:
        case NodeKind::TextureSampleParameter2D: return ImVec2(210.0f, 174.0f);
        case NodeKind::MakeMaterialAttributes:
        case NodeKind::BreakMaterialAttributes:
        case NodeKind::HSVAdjust:
        case NodeKind::ColorBalance:
        case NodeKind::Levels:                   return ImVec2(195.0f, 132.0f);
        case NodeKind::BlendMaterialAttributes:
        case NodeKind::QualitySwitch:
        case NodeKind::BrightnessContrast:       return ImVec2(190.0f, 118.0f);
        case NodeKind::MaterialFunctionCall:     return ImVec2(195.0f, 118.0f);
        case NodeKind::Custom:                   return ImVec2(225.0f, 130.0f);
        case NodeKind::Clamp:
        case NodeKind::ComponentMask:
        case NodeKind::Panner:
        case NodeKind::Rotator:
        case NodeKind::TexCoord:
        case NodeKind::Noise:
        case NodeKind::DepthFade:
        case NodeKind::CollectionParameter:      return ImVec2(185.0f, 118.0f);
        case NodeKind::TextureObject:            return ImVec2(205.0f, 108.0f);
        case NodeKind::Constant4Vector:
        case NodeKind::VectorParameter:          return ImVec2(195.0f, 112.0f);
        default:                                 return ImVec2(175.0f, 102.0f);
    }
}

inline u32 CreateNode(GraphData& g, NodeKind kind, ImVec2 pos, const std::string& customTitle = {}) {
    MatNode n{};
    n.id    = g.nextNodeId++;
    n.kind  = kind;
    n.title = customTitle.empty() ? GetDefaultNodeTitle(kind) : customTitle;
    n.pos   = pos;
    n.size  = DefaultNodeSize(kind);

    if (kind == NodeKind::Constant || kind == NodeKind::ScalarParameter) {
        n.vecVal = Vec4(0.5f, 0.5f, 0.5f, 1.0f);
    } else if (kind == NodeKind::Fresnel) {
        n.vecVal = Vec4(5.0f, 0.04f, 0.0f, 1.0f);
    } else if (kind == NodeKind::TexCoord) {
        n.vecVal = Vec4(1.0f, 1.0f, 0.0f, 0.0f);
    } else if (kind == NodeKind::Panner) {
        n.vecVal = Vec4(0.25f, 0.0f, 0.0f, 0.0f);
    } else if (kind == NodeKind::Rotator) {
        n.vecVal = Vec4(0.5f, 0.5f, 0.5f, 0.0f);
    } else if (kind == NodeKind::Noise) {
        n.vecVal = Vec4(4.0f, 1.0f, 0.0f, 0.0f);
    } else if (kind == NodeKind::DepthFade) {
        n.vecVal = Vec4(1.0f, 2.0f, 0.0f, 0.0f); // Opacity, FadeDist
    } else if (kind == NodeKind::FlattenNormal) {
        n.vecVal = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    } else if (kind == NodeKind::Desaturation) {
        n.vecVal = Vec4(0.5f, 0.0f, 0.0f, 0.0f); // Fraction
    } else if (kind == NodeKind::HueShift) {
        n.vecVal = Vec4(0.0f, 0.0f, 0.0f, 0.0f); // HueShift (-1..1)
    } else if (kind == NodeKind::HSVAdjust) {
        n.vecVal = Vec4(0.0f, 1.0f, 1.0f, 1.0f); // Hue, Saturation, Value
    } else if (kind == NodeKind::BrightnessContrast) {
        n.vecVal = Vec4(0.0f, 1.0f, 0.0f, 1.0f); // Brightness, Contrast, ExposureEV
    } else if (kind == NodeKind::CheapContrast) {
        n.vecVal = Vec4(0.25f, 0.0f, 0.0f, 0.0f); // Contrast amount
    } else if (kind == NodeKind::ColorBalance) {
        n.vecVal = Vec4(0.0f, 0.0f, 1.0f, 1.0f); // Temp, Tint, Gamma, Gain
    } else if (kind == NodeKind::Levels) {
        n.vecVal = Vec4(0.0f, 1.0f, 1.0f, 0.0f); // InMin, InMax, Gamma
    } else if (kind == NodeKind::InvertColor) {
        n.vecVal = Vec4(1.0f, 0.0f, 0.0f, 0.0f); // Factor
    } else if (kind == NodeKind::ScalarParameter || kind == NodeKind::VectorParameter ||
               kind == NodeKind::TextureSampleParameter2D || kind == NodeKind::StaticBoolParameter ||
               kind == NodeKind::StaticSwitchParameter) {
        n.paramName = "Param_" + std::to_string(n.id);
    }
    g.nodes.push_back(std::move(n));
    return g.nodes.back().id;
}

inline void ConnectNodes(GraphData& g, u32 fromNode, u32 fromPin, u32 toNode, u32 toPin) {
    if (fromNode == toNode) return;
    g.links.erase(std::remove_if(g.links.begin(), g.links.end(),
        [&](const MatLink& l) { return l.toNode == toNode && l.toPin == toPin; }), g.links.end());
    g.links.push_back({ g.nextLinkId++, fromNode, fromPin, toNode, toPin });
}

inline nlohmann::json SerializeGraphToJson(const GraphData& g) {
    nlohmann::json j;
    j["outputNodeId"] = g.outputNodeId;
    j["nextNodeId"]   = g.nextNodeId;
    j["nextLinkId"]   = g.nextLinkId;
    j["details"] = {
        {"domain",               g.details.domain},
        {"blendMode",            g.details.blendMode},
        {"shadingModel",         g.details.shadingModel},
        {"twoSided",             g.details.twoSided},
        {"castShadow",           g.details.castShadow},
        {"opacityMaskClipValue", g.details.opacityMaskClipValue},
        {"specular",             g.details.specular},
        {"ambientOcclusion",     g.details.ambientOcclusion},
        {"clearCoatWeight",      g.details.clearCoatWeight},
        {"clearCoatRoughness",   g.details.clearCoatRoughness},
        {"clearCoatF0",          g.details.clearCoatF0},
        {"anisotropy",           g.details.anisotropy},
        {"anisotropyAngle",      g.details.anisotropyAngle},
        {"porosity",             g.details.porosity},
        {"sheenColor",           { g.details.sheenColor.x, g.details.sheenColor.y, g.details.sheenColor.z }},
        {"uvTiling",             { g.details.uvTiling.x, g.details.uvTiling.y }},
        {"uvOffset",             { g.details.uvOffset.x, g.details.uvOffset.y }},
        {"uvRotationDeg",        g.details.uvRotationDeg},
        {"uvLockUniform",        g.details.uvLockUniform}
    };

    nlohmann::json nodesArr = nlohmann::json::array();
    for (const auto& n : g.nodes) {
        nodesArr.push_back({
            {"id",            n.id},
            {"kind",          static_cast<u32>(n.kind)},
            {"title",         n.title},
            {"paramName",     n.paramName},
            {"paramGroup",    n.paramGroup},
            {"pos",           { n.pos.x,  n.pos.y }},
            {"size",          { n.size.x, n.size.y }},
            {"vecVal",        { n.vecVal.x, n.vecVal.y, n.vecVal.z, n.vecVal.w }},
            {"boolVal",       n.boolVal},
            {"clampMin",      n.clampMin},
            {"clampMax",      n.clampMax},
            {"maskFlags",     n.maskFlags},
            {"modeIndex",     n.modeIndex},
            {"uvRotation",    n.uvRotation},
            {"coordIndex",    n.coordIndex},
            {"unMirrorU",     n.unMirrorU},
            {"unMirrorV",     n.unMirrorV},
            {"lockUniformUV", n.lockUniformUV},
            {"samplerType",   n.samplerType},
            {"samplerSource", n.samplerSource},
            {"mipValueMode",  n.mipValueMode},
            {"mipValue",      n.mipValue},
            {"texPath",       n.texPath},
            {"customCode",    n.customCode}
        });
    }
    j["nodes"] = std::move(nodesArr);

    nlohmann::json linksArr = nlohmann::json::array();
    for (const auto& l : g.links) {
        linksArr.push_back({
            {"id",       l.id},
            {"fromNode", l.fromNode},
            {"fromPin",  l.fromPin},
            {"toNode",   l.toNode},
            {"toPin",    l.toPin}
        });
    }
    j["links"] = std::move(linksArr);
    return j;
}

inline bool DeserializeGraphFromJson(const nlohmann::json& j, GraphData& out) {
    if (!j.is_object() || !j.contains("nodes") || !j["nodes"].is_array()) return false;
    GraphData g{};
    g.outputNodeId = j.value("outputNodeId", 0u);
    g.nextNodeId   = j.value("nextNodeId", 1u);
    g.nextLinkId   = j.value("nextLinkId", 1u);

    if (j.contains("details") && j["details"].is_object()) {
        const auto& dj = j["details"];
        g.details.domain               = dj.value("domain",               0);
        g.details.blendMode            = dj.value("blendMode",            0);
        g.details.shadingModel         = dj.value("shadingModel",         0);
        g.details.twoSided             = dj.value("twoSided",             false);
        g.details.castShadow           = dj.value("castShadow",           true);
        g.details.opacityMaskClipValue = dj.value("opacityMaskClipValue", 0.3333f);
        g.details.specular             = dj.value("specular",             0.5f);
        g.details.ambientOcclusion     = dj.value("ambientOcclusion",     1.0f);
        g.details.clearCoatWeight      = dj.value("clearCoatWeight",      0.0f);
        g.details.clearCoatRoughness   = dj.value("clearCoatRoughness",   0.15f);
        g.details.clearCoatF0          = dj.value("clearCoatF0",          0.04f);
        g.details.anisotropy           = dj.value("anisotropy",           0.0f);
        g.details.anisotropyAngle      = dj.value("anisotropyAngle",      0.0f);
        g.details.porosity             = dj.value("porosity",             0.5f);
        if (dj.contains("sheenColor") && dj["sheenColor"].is_array() && dj["sheenColor"].size() == 3) {
            g.details.sheenColor = Vec3(dj["sheenColor"][0], dj["sheenColor"][1], dj["sheenColor"][2]);
        }
        if (dj.contains("uvTiling") && dj["uvTiling"].is_array() && dj["uvTiling"].size() == 2) {
            g.details.uvTiling = Vec2(dj["uvTiling"][0], dj["uvTiling"][1]);
        }
        if (dj.contains("uvOffset") && dj["uvOffset"].is_array() && dj["uvOffset"].size() == 2) {
            g.details.uvOffset = Vec2(dj["uvOffset"][0], dj["uvOffset"][1]);
        }
        g.details.uvRotationDeg = dj.value("uvRotationDeg", 0.0f);
        g.details.uvLockUniform = dj.value("uvLockUniform", true);
    }

    for (const auto& nj : j["nodes"]) {
        MatNode n{};
        n.id         = nj.value("id", g.nextNodeId++);
        n.kind       = static_cast<NodeKind>(nj.value("kind", 0u));
        n.title      = nj.value("title", std::string(GetDefaultNodeTitle(n.kind)));
        n.paramName  = nj.value("paramName", "");
        n.paramGroup = nj.value("paramGroup", std::string("Default"));
        if (nj.contains("pos") && nj["pos"].is_array() && nj["pos"].size() == 2) {
            n.pos = ImVec2(nj["pos"][0], nj["pos"][1]);
        }
        if (nj.contains("size") && nj["size"].is_array() && nj["size"].size() == 2) {
            n.size = ImVec2(nj["size"][0], nj["size"][1]);
        } else {
            n.size = DefaultNodeSize(n.kind);
        }
        if (n.kind == NodeKind::PbrOutput) {
            n.size.y = std::max(n.size.y, DefaultNodeSize(NodeKind::PbrOutput).y);
        } else if (n.kind == NodeKind::TextureSampleParameter2D || n.kind == NodeKind::TextureSample) {
            n.size.y = std::max(n.size.y, DefaultNodeSize(NodeKind::TextureSample).y);
        }
        if (nj.contains("vecVal") && nj["vecVal"].is_array() && nj["vecVal"].size() == 4) {
            n.vecVal = Vec4(nj["vecVal"][0], nj["vecVal"][1], nj["vecVal"][2], nj["vecVal"][3]);
        }
        n.boolVal       = nj.value("boolVal", true);
        n.clampMin      = nj.value("clampMin", 0.0f);
        n.clampMax      = nj.value("clampMax", 1.0f);
        n.maskFlags     = static_cast<u8>(nj.value("maskFlags", 7u));
        n.modeIndex     = nj.value("modeIndex", 0);
        n.uvRotation    = nj.value("uvRotation", 0.0f);
        n.coordIndex    = nj.value("coordIndex", 0);
        n.unMirrorU     = nj.value("unMirrorU", false);
        n.unMirrorV     = nj.value("unMirrorV", false);
        n.lockUniformUV = nj.value("lockUniformUV", true);
        n.samplerType   = nj.value("samplerType", 0);
        n.samplerSource = nj.value("samplerSource", 0);
        n.mipValueMode  = nj.value("mipValueMode", 0);
        n.mipValue      = nj.value("mipValue", 0.0f);
        n.texPath       = nj.value("texPath", "");
        n.customCode    = nj.value("customCode", "return A * 0.5f;");
        if (n.kind == NodeKind::PbrOutput && g.outputNodeId == 0u) g.outputNodeId = n.id;
        g.nextNodeId = std::max(g.nextNodeId, n.id + 1u);
        g.nodes.push_back(std::move(n));
    }

    if (j.contains("links") && j["links"].is_array()) {
        for (const auto& lj : j["links"]) {
            MatLink l{};
            l.id       = lj.value("id", g.nextLinkId++);
            l.fromNode = lj.value("fromNode", 0u);
            l.fromPin  = lj.value("fromPin", 0u);
            l.toNode   = lj.value("toNode", 0u);
            l.toPin    = lj.value("toPin", 0u);
            g.nextLinkId = std::max(g.nextLinkId, l.id + 1u);
            g.links.push_back(l);
        }
    }

    if (g.nodes.empty() || g.outputNodeId == 0u) return false;
    out = std::move(g);
    return true;
}

inline bool SaveMaterialWithGraph(const std::string& path, const MaterialComponent& mat, const GraphData& g) {
    if (!Assets::MaterialAssetManager::SaveMaterialToFile(mat, path)) return false;
    std::ifstream in(path);
    if (!in.is_open()) return false;
    try {
        nlohmann::json root;
        in >> root;
        in.close();
        root["graph"] = SerializeGraphToJson(g);
        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << root.dump(2);
        return true;
    } catch (...) {
        return false;
    }
}

inline bool LoadMaterialGraphFromFile(const std::string& path, GraphData& outGraph) {
    std::ifstream in(path);
    if (!in.is_open()) return false;
    try {
        nlohmann::json root;
        in >> root;
        if (root.contains("graph")) {
            return DeserializeGraphFromJson(root["graph"], outGraph);
        }
    } catch (...) {
    }
    return false;
}

inline bool LoadGraphFromJsonString(const std::string& jsonStr, GraphData& outGraph) {
    if (jsonStr.empty()) return false;
    try {
        return DeserializeGraphFromJson(nlohmann::json::parse(jsonStr), outGraph);
    } catch (...) {
        return false;
    }
}

// Cross-panel request so Inspector & Asset Browser can open/focus a specific Material Graph tab
struct MaterialGraphRequest {
    std::string  pendingAssetPath;
    entt::entity pendingEntity   = entt::null;
    bool         hasPendingOpen  = false;
    bool         focusRequested  = false;

    static MaterialGraphRequest& Get() noexcept {
        static MaterialGraphRequest instance;
        return instance;
    }

    void RequestOpenEntity(entt::entity e) {
        pendingAssetPath.clear();
        pendingEntity  = e;
        hasPendingOpen = true;
        focusRequested = true;
    }

    void RequestOpenAsset(const std::string& path) {
        pendingAssetPath = path;
        pendingEntity    = entt::null;
        hasPendingOpen   = true;
        focusRequested   = true;
    }
};

inline bool IsColorGradeNode(NodeKind k) noexcept {
    return k == NodeKind::Desaturation || k == NodeKind::HueShift || k == NodeKind::HSVAdjust ||
           k == NodeKind::BrightnessContrast || k == NodeKind::CheapContrast || k == NodeKind::ColorBalance ||
           k == NodeKind::Levels || k == NodeKind::InvertColor;
}

inline bool IsAnimatedGraph(const GraphData& g) noexcept {
    for (const auto& n : g.nodes) {
        if (n.kind == NodeKind::Time || n.kind == NodeKind::Panner || n.kind == NodeKind::Rotator ||
            (n.kind == NodeKind::MaterialFunctionCall && n.modeIndex == 1)) {
            return true;
        }
    }
    return false;
}

// FNV-1a hash over every semantic field (used for dirty tracking & change-driven live sync)
inline u64 HashGraph(const GraphData& g) noexcept {
    u64 h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        const u8* b = static_cast<const u8*>(p);
        for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    };
    auto mixF = [&](f32 v) { mix(&v, sizeof(v)); };
    auto mixI = [&](i64 v) { mix(&v, sizeof(v)); };
    auto mixS = [&](const std::string& s) { mixI(static_cast<i64>(s.size())); mix(s.data(), s.size()); };

    const auto& d = g.details;
    mixI(d.domain); mixI(d.blendMode); mixI(d.shadingModel); mixI(d.twoSided); mixI(d.castShadow);
    mixF(d.opacityMaskClipValue); mixF(d.specular); mixF(d.ambientOcclusion);
    mixF(d.clearCoatWeight); mixF(d.clearCoatRoughness); mixF(d.clearCoatF0);
    mixF(d.anisotropy); mixF(d.anisotropyAngle); mixF(d.porosity);
    mixF(d.sheenColor.x); mixF(d.sheenColor.y); mixF(d.sheenColor.z);
    mixF(d.uvTiling.x); mixF(d.uvTiling.y); mixF(d.uvOffset.x); mixF(d.uvOffset.y); mixF(d.uvRotationDeg);
    mixI(g.outputNodeId);

    for (const auto& n : g.nodes) {
        mixI(n.id); mixI(static_cast<i64>(n.kind)); mixS(n.title); mixS(n.paramName);
        mixF(n.pos.x); mixF(n.pos.y); mixF(n.size.x); mixF(n.size.y);
        mixF(n.vecVal.x); mixF(n.vecVal.y); mixF(n.vecVal.z); mixF(n.vecVal.w);
        mixI(n.boolVal); mixF(n.clampMin); mixF(n.clampMax); mixI(n.maskFlags); mixI(n.modeIndex);
        mixF(n.uvRotation); mixI(n.coordIndex); mixI(n.unMirrorU); mixI(n.unMirrorV);
        mixI(n.samplerType); mixI(n.samplerSource); mixI(n.mipValueMode); mixF(n.mipValue);
        mixS(n.texPath); mixS(n.customCode);
    }
    for (const auto& l : g.links) {
        mixI(l.fromNode); mixI(l.fromPin); mixI(l.toNode); mixI(l.toPin);
    }
    return h;
}

// Reverse-engineers an editable node graph from an existing MaterialComponent (StrataEngine-style "open material")
inline GraphData BuildGraphFromMaterial(const MaterialComponent& mat) {
    GraphData g{};
    auto& d = g.details;
    d.uvTiling             = mat.uvTiling;
    d.uvOffset             = mat.uvOffset;
    d.uvRotationDeg        = mat.uvRotationDeg;
    d.uvLockUniform        = std::abs(mat.uvTiling.x - mat.uvTiling.y) < 1e-5f;
    d.specular             = mat.specular;
    d.ambientOcclusion     = mat.ambientOcclusion;
    d.blendMode            = static_cast<int>(mat.blendMode);
    d.twoSided             = mat.twoSided;
    d.opacityMaskClipValue = mat.opacityMaskClip;
    d.opacity              = mat.opacity;
    d.ior                  = mat.ior;
    int sm = static_cast<int>(mat.shadingModel);
    if (sm == 0) {
        if (mat.lobeModel == MaterialComponent::LobeModel::Clearcoat)           sm = 2;
        else if (mat.lobeModel == MaterialComponent::LobeModel::CharlieSheen)   sm = 3;
        else if (mat.lobeModel == MaterialComponent::LobeModel::AnisotropicGGX) sm = 4;
    }
    d.shadingModel       = sm;
    d.clearCoatWeight    = mat.clearcoatWeight;
    d.clearCoatRoughness = mat.secondaryRoughness;
    d.clearCoatF0        = mat.clearcoatF0;
    d.anisotropy         = mat.anisotropy;
    d.anisotropyAngle    = mat.anisotropyAngle;
    d.porosity           = mat.porosity;
    d.sheenColor         = mat.sheenColor;

    g.outputNodeId = CreateNode(g, NodeKind::PbrOutput, ImVec2(1180.0f, 40.0f));
    const u32 out = g.outputNodeId;

    // --- Base Color chain ---
    u32 srcNode = 0;
    const bool hasAlbedoTex = !mat.albedoMapPath.empty();
    const bool tinted = std::abs(mat.albedo.x - 1.0f) > 1e-3f || std::abs(mat.albedo.y - 1.0f) > 1e-3f || std::abs(mat.albedo.z - 1.0f) > 1e-3f;
    if (hasAlbedoTex) {
        const u32 tex = CreateNode(g, NodeKind::TextureSampleParameter2D, ImVec2(280.0f, 20.0f), "Albedo Texture");
        if (auto* n = g.FindNode(tex)) { n->texPath = mat.albedoMapPath; n->paramName = "AlbedoTex"; n->samplerType = 0; }
        ConnectNodes(g, tex, 5, out, 5);
        srcNode = tex;
        if (tinted) {
            const u32 tint = CreateNode(g, NodeKind::Constant3Vector, ImVec2(280.0f, 215.0f), "Albedo Tint");
            if (auto* n = g.FindNode(tint)) n->vecVal = Vec4(mat.albedo.x, mat.albedo.y, mat.albedo.z, 1.0f);
            const u32 mul = CreateNode(g, NodeKind::Multiply, ImVec2(530.0f, 70.0f), "Tint Multiply");
            ConnectNodes(g, tex, 0, mul, 0);
            ConnectNodes(g, tint, 0, mul, 1);
            srcNode = mul;
        }
    } else {
        const u32 col = CreateNode(g, NodeKind::Constant3Vector, ImVec2(280.0f, 20.0f), "Base Color");
        if (auto* n = g.FindNode(col)) n->vecVal = Vec4(mat.albedo.x, mat.albedo.y, mat.albedo.z, 1.0f);
        srcNode = col;
    }

    // --- Color Correction chain (only for non-default grading) ---
    f32 gy = 20.0f;
    auto chain = [&](NodeKind k, const char* title, const Vec4& v) {
        const u32 id = CreateNode(g, k, ImVec2(760.0f, gy), title);
        if (auto* n = g.FindNode(id)) n->vecVal = v;
        ConnectNodes(g, srcNode, 0, id, 0);
        srcNode = id;
        gy += 150.0f;
    };
    if (std::abs(mat.colorHueShift) > 1e-4f || std::abs(mat.colorSaturation - 1.0f) > 1e-4f) {
        chain(NodeKind::HSVAdjust, "HSV Adjust", Vec4(mat.colorHueShift, mat.colorSaturation, 1.0f, 1.0f));
    }
    if (std::abs(mat.colorBrightness) > 1e-4f || std::abs(mat.colorContrast - 1.0f) > 1e-4f) {
        chain(NodeKind::BrightnessContrast, "Brightness/Contrast", Vec4(mat.colorBrightness, mat.colorContrast, 0.0f, 1.0f));
    }
    if (std::abs(mat.colorTemperature) > 1e-4f || std::abs(mat.colorTint) > 1e-4f || std::abs(mat.colorGamma - 1.0f) > 1e-4f) {
        chain(NodeKind::ColorBalance, "Color Balance", Vec4(mat.colorTemperature, mat.colorTint, mat.colorGamma, 1.0f));
    }
    if (mat.colorInvert > 1e-4f) {
        chain(NodeKind::InvertColor, "Invert Color", Vec4(mat.colorInvert, 0.0f, 0.0f, 0.0f));
    }
    ConnectNodes(g, srcNode, 0, out, 0);

    // --- Metallic / Roughness ---
    const u32 met = CreateNode(g, NodeKind::ScalarParameter, ImVec2(280.0f, 330.0f), "Metallic");
    if (auto* n = g.FindNode(met)) { n->vecVal = Vec4(mat.metallic, mat.metallic, mat.metallic, 1.0f); n->paramName = "Metallic"; }
    ConnectNodes(g, met, 0, out, 1);
    const u32 rough = CreateNode(g, NodeKind::ScalarParameter, ImVec2(280.0f, 450.0f), "Roughness");
    if (auto* n = g.FindNode(rough)) { n->vecVal = Vec4(mat.roughness, mat.roughness, mat.roughness, 1.0f); n->paramName = "Roughness"; }
    ConnectNodes(g, rough, 0, out, 2);

    // --- Emissive ---
    const bool hasEmissive = mat.emissiveIntensity > 1e-4f || mat.emissive.x > 1e-4f || mat.emissive.y > 1e-4f || mat.emissive.z > 1e-4f;
    if (hasEmissive) {
        const u32 em = CreateNode(g, NodeKind::Constant3Vector, ImVec2(530.0f, 330.0f), "Emissive Color");
        if (auto* n = g.FindNode(em)) n->vecVal = Vec4(mat.emissive.x, mat.emissive.y, mat.emissive.z, 1.0f);
        ConnectNodes(g, em, 0, out, 3);
        const u32 ei = CreateNode(g, NodeKind::Constant, ImVec2(530.0f, 460.0f), "Emissive Intensity");
        if (auto* n = g.FindNode(ei)) {
            n->vecVal   = Vec4(mat.emissiveIntensity, mat.emissiveIntensity, mat.emissiveIntensity, 1.0f);
            n->clampMin = 0.0f;
            n->clampMax = std::max(10.0f, mat.emissiveIntensity);
        }
        ConnectNodes(g, ei, 0, out, 4);
    }

    // --- Normal & Metal/Rough maps ---
    f32 my = 580.0f;
    if (!mat.normalMapPath.empty()) {
        const u32 nm = CreateNode(g, NodeKind::TextureSample, ImVec2(280.0f, my), "Normal Map");
        if (auto* n = g.FindNode(nm)) { n->texPath = mat.normalMapPath; n->samplerType = 2; }
        ConnectNodes(g, nm, 5, out, 6);
        my += 195.0f;
    }
    if (!mat.metallicRoughnessMapPath.empty()) {
        const u32 mr = CreateNode(g, NodeKind::TextureSample, ImVec2(280.0f, my), "Metal/Rough Map");
        if (auto* n = g.FindNode(mr)) { n->texPath = mat.metallicRoughnessMapPath; n->samplerType = 3; }
        ConnectNodes(g, mr, 5, out, 7);
    }
    return g;
}

} // namespace StrataEngine::MaterialGraph
