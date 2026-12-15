#pragma once

#include "Core/Types.hpp"
#include "StrataGraph/StrataGameplayVM.hpp"
#include <nlohmann/json.hpp>
#include <memory>
#include <string>

namespace StrataEngine::Gameplay {

// Standardized Host Function table indices shared by NodeCodeCompiler & StrataScriptRuntime
namespace HostFnId {
inline constexpr u8 kPrintString          = 1;
inline constexpr u8 kEmitSignal           = 2;
inline constexpr u8 kGetSelf              = 3;
inline constexpr u8 kFindEntityByName     = 4;
inline constexpr u8 kFindEntityByTag      = 5;
inline constexpr u8 kGetActorLocation     = 6;
inline constexpr u8 kSetActorLocation     = 7;
inline constexpr u8 kAddActorWorldOffset  = 8;
inline constexpr u8 kGetActorRotation     = 9;
inline constexpr u8 kSetActorRotation     = 10;
inline constexpr u8 kAddActorLocalRot     = 11;
inline constexpr u8 kGetActorScale        = 12;
inline constexpr u8 kSetActorScale        = 13;
inline constexpr u8 kSetMaterialColor     = 14;
inline constexpr u8 kSetMaterialScalar    = 15;
inline constexpr u8 kAddImpulse           = 16;
inline constexpr u8 kAddForce             = 17;
inline constexpr u8 kSetSimulatePhysics   = 18;
inline constexpr u8 kDestroyActor         = 19;
} // namespace HostFnId

struct NodeCodeCompileResult {
    std::shared_ptr<StrataGraph::BytecodeChunk> chunk;
    std::string errorMessage;
    u32 compiledEvents = 0;
    u32 compiledInstructions = 0;

    bool Valid() const noexcept { return chunk != nullptr && !chunk->code.empty(); }
};

class NodeCodeCompiler {
public:
    // Compiles a raw NodeCode graph JSON object (containing "nodes", "links", "variables")
    static NodeCodeCompileResult CompileFromJson(const nlohmann::json& graphJson, const std::string& graphName = "Graph");

    // Compiles from a .ncode.json file or a .scon.json ConstructAsset (reads embedded "nodeGraph")
    static NodeCodeCompileResult CompileFromFile(const std::string& filePath);

    // Compiles a .ncode.json/.scon.json source file directly to a binary .sbc bytecode file
    static bool CompileFileToSbc(const std::string& sourcePath, const std::string& outputSbcPath, std::string* outError = nullptr);
};

} // namespace StrataEngine::Gameplay
