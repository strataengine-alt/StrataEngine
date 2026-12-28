#pragma once

#include "Core/Types.hpp"

struct ID3D12Resource;
struct ID3D12PipelineState;
struct ID3D12RootSignature;

namespace StrataEngine::RHI {

using Handle = StrataEngine::ResourceHandle;

enum class CpuAccess : u32 { None = 0, Write, Read };
enum class BufferUsage : u32 { Vertex = 0, Index, Constant, Storage };

enum class TextureFormat : u32 {
    Unknown     = 0,
    RGBA16F     = 10,
    R11G11B10F  = 26,
    RGBA8       = 28,
    R16G16F     = 34,
    R32Typeless = 39,
    D32F        = 40,
    BGRA8       = 87
};

enum class TextureUsage : u32 {
    ShaderResource = 0,
    RenderTarget,
    DepthStencil,
    UnorderedAccess
};

struct BufferDesc {
    u64 size = 0;
    u32 stride = 0;
    BufferUsage usage = BufferUsage::Vertex;
    CpuAccess cpuAccess = CpuAccess::None;
};

struct TextureDesc {
    u32 width = 1;
    u32 height = 1;
    u16 arraySize = 1;
    u16 mipLevels = 1;
    TextureFormat format = TextureFormat::RGBA8;
    TextureUsage usage = TextureUsage::ShaderResource;
    f32 depthClearValue = 1.0f;
    u32 sampleCount = 1;
    u32 sampleQuality = 0; // 0xFFFFFFFFu = max hardware coverage quality (CSAA/EQAA)
};

enum class BlendMode : u8 {
    Opaque             = 0,
    PremultipliedAlpha = 1, // Physical glass / translucency: Src=ONE, Dst=INV_SRC_ALPHA
    Additive           = 2  // Glow / additive VFX: Src=SRC_ALPHA, Dst=ONE
};

struct PipelineDesc {
    const void* vertexShaderBytecode = nullptr;
    size_t vertexShaderSize = 0;
    const void* pixelShaderBytecode = nullptr;
    size_t pixelShaderSize = 0;
    TextureFormat renderTargetFormat = TextureFormat::RGBA8;
    TextureFormat depthFormat = TextureFormat::D32F;
    bool depthEnable = true;
    bool depthWrite = true;
    bool reversedZ = false;
    bool lineList = false;
    bool wireframe = false;
    bool depthOnly = false;
    bool noInputLayout = false;
    bool twoSided = false;
    BlendMode blendMode = BlendMode::Opaque;
    u32 sampleCount = 1;
    u32 sampleQuality = 0; // 0xFFFFFFFFu = max hardware coverage quality (CSAA/EQAA)
};

struct ComputePipelineDesc {
    const void* computeShaderBytecode = nullptr;
    size_t computeShaderSize = 0;
};

struct SamplerDesc {
    bool linearFilter = true;
    bool wrap = true;
};

struct DescriptorHandle {
    u64 cpuPtr = 0;
    u64 gpuPtr = 0;
    u32 index = 0xFFFFFFFFu;
    constexpr bool Valid() const noexcept { return index != 0xFFFFFFFFu; }
};

struct Buffer {
    ID3D12Resource* resource = nullptr;
    u64 size = 0;
    u32 stride = 0;
    CpuAccess cpuAccess = CpuAccess::None;
    u32 generation = 0;
};

struct Texture {
    ID3D12Resource* resource = nullptr;
    u32 width = 0;
    u32 height = 0;
    TextureFormat format = TextureFormat::Unknown;
    u16 mipLevels = 1;
    u32 sampleCount = 1;
    u32 sampleQuality = 0;
    u32 generation = 0;
};

struct Pipeline {
    ID3D12PipelineState* pso = nullptr;
    ID3D12RootSignature* rootSignature = nullptr;
    u32 generation = 0;
};

} // namespace StrataEngine::RHI
