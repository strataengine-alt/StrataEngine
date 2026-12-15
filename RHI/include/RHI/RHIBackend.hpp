#pragma once

#include "Core/Types.hpp"
#include "RHI/Resources.hpp"
#include <memory>
#include <string>

namespace StrataEngine::RHI {

enum class GraphicsBackend : u8 {
    DirectX12 = 0,
    Vulkan    = 1
};

inline const char* GraphicsBackendName(GraphicsBackend b) noexcept {
    return (b == GraphicsBackend::Vulkan) ? "Vulkan 1.3" : "DirectX 12";
}

enum class ResourceState : u32 {
    Common          = 0,
    VertexBuffer    = 1,
    IndexBuffer     = 2,
    ConstantBuffer  = 3,
    ShaderResource  = 4,
    UnorderedAccess = 5,
    RenderTarget    = 6,
    DepthWrite      = 7,
    DepthRead       = 8,
    CopySource      = 9,
    CopyDest        = 10,
    Present         = 11
};

struct RHICapabilities {
    GraphicsBackend backend                  = GraphicsBackend::DirectX12;
    std::string     deviceName               = "Unknown GPU";
    bool            supportsBindless         = false;
    bool            supportsDynamicRendering = true;
    bool            supportsRayQuery         = false; // Used for offline StrataBake acceleration
    bool            supportsMeshShaders      = false;
    bool            supportsAllowTearing     = false;
    u32             maxMsaaSamples           = 4;
};

struct ViewportRect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 width = 1280.0f;
    f32 height = 720.0f;
    f32 minDepth = 0.0f;
    f32 maxDepth = 1.0f;
};

struct ScissorRect {
    i32 left = 0;
    i32 top = 0;
    i32 right = 1280;
    i32 bottom = 720;
};

class IRHICommandList {
public:
    virtual ~IRHICommandList() = default;

    virtual void SetViewport(const ViewportRect& vp) noexcept = 0;
    virtual void SetScissor(const ScissorRect& rect) noexcept = 0;
    virtual void BindGraphicsPipeline(Handle pipeline) noexcept = 0;
    virtual void BindComputePipeline(Handle pipeline) noexcept = 0;
    virtual void BindVertexBuffer(Handle buffer, u32 slot = 0) noexcept = 0;
    virtual void BindIndexBuffer(Handle buffer) noexcept = 0;
    virtual void Draw(u32 vertexCount, u32 instanceCount = 1, u32 startVertex = 0, u32 startInstance = 0) noexcept = 0;
    virtual void DrawIndexed(u32 indexCount, u32 instanceCount = 1, u32 startIndex = 0, i32 baseVertex = 0, u32 startInstance = 0) noexcept = 0;
    virtual void Dispatch(u32 groupX, u32 groupY, u32 groupZ) noexcept = 0;
    virtual void TransitionTexture(Handle texture, ResourceState before, ResourceState after) noexcept = 0;
    virtual void TransitionBuffer(Handle buffer, ResourceState before, ResourceState after) noexcept = 0;
    virtual void UavBarrier(Handle resource) noexcept = 0;
};

class IRHISwapChain {
public:
    virtual ~IRHISwapChain() = default;

    virtual bool Initialize(void* nativeWindowHandle, u32 width, u32 height, bool vsync = true) = 0;
    virtual void Shutdown() noexcept = 0;
    virtual bool Resize(u32 width, u32 height) = 0;
    virtual void Present() noexcept = 0;
    virtual u32  GetCurrentBackBufferIndex() const noexcept = 0;
    virtual u32  GetWidth() const noexcept = 0;
    virtual u32  GetHeight() const noexcept = 0;
};

class IRHIDevice {
public:
    virtual ~IRHIDevice() = default;

    virtual GraphicsBackend GetBackend() const noexcept = 0;
    virtual const RHICapabilities& GetCapabilities() const noexcept = 0;

    virtual bool Initialize() = 0;
    virtual void Shutdown() noexcept = 0;

    virtual Handle CreateBuffer(const BufferDesc& desc) = 0;
    virtual Handle CreateBufferWithData(const BufferDesc& desc, const void* initialData, u64 dataSize) = 0;
    virtual Handle CreateTexture(const TextureDesc& desc) = 0;
    virtual Handle CreatePipeline(const PipelineDesc& desc) = 0;
    virtual Handle CreateComputePipeline(const ComputePipelineDesc& desc) = 0;
    virtual Handle CreateSampler(const SamplerDesc& desc) = 0;

    virtual void* MapBuffer(Handle handle) noexcept = 0;
    virtual void  UnmapBuffer(Handle handle) noexcept = 0;

    virtual void DestroyBuffer(Handle handle) noexcept = 0;
    virtual void DestroyTexture(Handle handle) noexcept = 0;
    virtual void DestroyPipeline(Handle handle) noexcept = 0;

    virtual void BeginFrame() noexcept = 0;
    virtual void EndFrame() noexcept = 0;
    virtual void WaitForGPU() noexcept = 0;
    virtual u32  GetCurrentFrameIndex() const noexcept = 0;

    virtual IRHICommandList* GetCommandList() noexcept = 0;
    virtual std::unique_ptr<IRHISwapChain> CreateSwapChain() = 0;
};

} // namespace StrataEngine::RHI
