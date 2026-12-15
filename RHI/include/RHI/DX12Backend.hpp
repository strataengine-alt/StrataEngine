#pragma once

#include "RHI/Device.hpp"
#include "RHI/RHIBackend.hpp"
#include "RHI/SwapChain.hpp"

namespace StrataEngine::RHI {

class DX12RHICommandList final : public IRHICommandList {
public:
    void SetViewport(const ViewportRect& vp) noexcept override;
    void SetScissor(const ScissorRect& rect) noexcept override;
    void BindGraphicsPipeline(Handle pipeline) noexcept override;
    void BindComputePipeline(Handle pipeline) noexcept override;
    void BindVertexBuffer(Handle buffer, u32 slot = 0) noexcept override;
    void BindIndexBuffer(Handle buffer) noexcept override;
    void Draw(u32 vertexCount, u32 instanceCount = 1, u32 startVertex = 0, u32 startInstance = 0) noexcept override;
    void DrawIndexed(u32 indexCount, u32 instanceCount = 1, u32 startIndex = 0, i32 baseVertex = 0, u32 startInstance = 0) noexcept override;
    void Dispatch(u32 groupX, u32 groupY, u32 groupZ) noexcept override;
    void TransitionTexture(Handle texture, ResourceState before, ResourceState after) noexcept override;
    void TransitionBuffer(Handle buffer, ResourceState before, ResourceState after) noexcept override;
    void UavBarrier(Handle resource) noexcept override;
};

class DX12RHISwapChain final : public IRHISwapChain {
public:
    bool Initialize(void* nativeWindowHandle, u32 width, u32 height, bool vsync = true) override;
    void Shutdown() noexcept override;
    bool Resize(u32 width, u32 height) override;
    void Present() noexcept override;
    u32  GetCurrentBackBufferIndex() const noexcept override { return swapChain_.GetCurrentBackBufferIndex(); }
    u32  GetWidth() const noexcept override { return width_; }
    u32  GetHeight() const noexcept override { return height_; }

    SwapChain& GetNative() noexcept { return swapChain_; }

private:
    SwapChain swapChain_;
    u32 width_ = 0;
    u32 height_ = 0;
};

class DX12RHIDevice final : public IRHIDevice {
public:
    GraphicsBackend GetBackend() const noexcept override { return GraphicsBackend::DirectX12; }
    const RHICapabilities& GetCapabilities() const noexcept override { return caps_; }

    bool Initialize() override;
    void Shutdown() noexcept override;

    Handle CreateBuffer(const BufferDesc& desc) override;
    Handle CreateBufferWithData(const BufferDesc& desc, const void* initialData, u64 dataSize) override;
    Handle CreateTexture(const TextureDesc& desc) override;
    Handle CreatePipeline(const PipelineDesc& desc) override;
    Handle CreateComputePipeline(const ComputePipelineDesc& desc) override;
    Handle CreateSampler(const SamplerDesc& desc) override;

    void* MapBuffer(Handle handle) noexcept override;
    void  UnmapBuffer(Handle handle) noexcept override;

    void DestroyBuffer(Handle handle) noexcept override;
    void DestroyTexture(Handle handle) noexcept override;
    void DestroyPipeline(Handle handle) noexcept override;

    void BeginFrame() noexcept override;
    void EndFrame() noexcept override;
    void WaitForGPU() noexcept override;
    u32  GetCurrentFrameIndex() const noexcept override;

    IRHICommandList* GetCommandList() noexcept override { return &cmdList_; }
    std::unique_ptr<IRHISwapChain> CreateSwapChain() override;

private:
    void QueryCapabilities() noexcept;

    RHICapabilities caps_{};
    DX12RHICommandList cmdList_{};
};

} // namespace StrataEngine::RHI
