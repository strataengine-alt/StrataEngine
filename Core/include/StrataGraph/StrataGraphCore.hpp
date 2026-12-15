#pragma once

#include "Core/Types.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace StrataEngine::StrataGraph {

enum class GraphDomain : u8 {
    Gameplay,   // Bytecode VM (32-bit ISA) / AOT C++20
    Material,   // HLSL (Fox Engine 2.0 / Strata-GI)
    Animation,  // Pose Graph SIMD + Full-Body IK
    AudioDSP,   // Bloques de señal en hilo de audio
    Procedural  // Compute Shader / Lote PCG
};

enum class PinDataType : u8 {
    Exec,
    Bool, Float, Int, Vec2, Vec3, ColorRGBA,
    EntityRef,
    Pose,
    AudioBuffer,
    PointCloud
};

using PinValue = std::variant<bool, f32, i32, Vec3, std::string>;

struct PinDesc {
    u32 id = 0;
    std::string displayName;
    std::string tooltip;
    PinDataType type = PinDataType::Float;
    PinValue defaultValue = 0.0f;
    bool isAdvanced = false; // Oculto por defecto en Modo Creador
};

struct NodeIR {
    u64 nodeId = 0;
    std::string typeKey; // Ej: "Physics.ApplyImpulse", "Light.SetIntensity"
    std::string title;
    std::vector<PinDesc> inputs;
    std::vector<PinDesc> outputs;
};

struct LinkIR {
    u64 linkId = 0;
    u64 fromNode = 0;
    u32 fromPin  = 0;
    u64 toNode   = 0;
    u32 toPin    = 0;
};

struct GraphAsset {
    std::string name = "NewGraph";
    GraphDomain domain = GraphDomain::Gameplay;
    std::vector<NodeIR> nodes;
    std::vector<LinkIR> links;
};

} // namespace StrataEngine::StrataGraph
