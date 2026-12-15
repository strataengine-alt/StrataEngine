#pragma once

#include "RHI/RHIBackend.hpp"
#include <memory>
#include <string>

namespace StrataEngine::RHI {

// Native Vulkan 1.3 Backend (Dynamic Rendering + Synchronization2 + Bindless Descriptor Indexing)
// Automatically enabled when STRATA_HAS_VULKAN=1 (LunarG Vulkan SDK or vcpkg vulkan-headers/vulkan-loader).
class VulkanRHIDevice final : public IRHIDevice {
public:
    VulkanRHIDevice();
    ~VulkanRHIDevice() override;

    static bool IsCompiledWithVulkanSDK() noexcept;

    GraphicsBackend GetBackend() const noexcept override { return GraphicsBackend::Vulkan; }
    const RHICapabilities& GetCapabilities() const noexcept override { return caps_; }
    const std::string& GetLastError() const noexcept { return lastError_; }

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

    IRHICommandList* GetCommandList() noexcept override;
    std::unique_ptr<IRHISwapChain> CreateSwapChain() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    RHICapabilities caps_{};
    std::string lastError_;
};

} // namespace StrataEngine::RHI
