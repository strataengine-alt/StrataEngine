#pragma once

#include "Core/Types.hpp"
#include "RHI/Resources.hpp"
#include <vector>

struct ID3D12Device;
struct ID3D12CommandQueue;
struct ID3D12CommandAllocator;
struct ID3D12GraphicsCommandList;
struct ID3D12DescriptorHeap;
struct ID3D12Fence;
struct ID3D12Object;

namespace StrataEngine::RHI {

class GpuDevice {
public:
    static constexpr u32 FRAME_COUNT         = 2;
    static constexpr u32 MAX_RTV_DESCRIPTORS = 256;
    static constexpr u32 MAX_DSV_DESCRIPTORS = 64;
    static constexpr u32 MAX_CBV_SRV_UAV     = 16384;
    static constexpr u32 MAX_SAMPLERS        = 256;

    static GpuDevice& Get() noexcept;

    bool Initialize();
    void Shutdown() noexcept;

    Handle CreateBuffer(const BufferDesc& desc);
    Handle CreateBufferWithData(const BufferDesc& desc, const void* initialData, u64 dataSize);
    Handle CreateTexture(const TextureDesc& desc);
    Handle CreatePipeline(const PipelineDesc& desc);
    Handle CreateComputePipeline(const ComputePipelineDesc& desc);
    Handle CreateSampler(const SamplerDesc& desc);

    const Buffer*   GetBuffer(Handle handle) const noexcept;
    const Texture*  GetTexture(Handle handle) const noexcept;
    const Pipeline* GetPipeline(Handle handle) const noexcept;

    void* MapBuffer(Handle handle) noexcept;
    void  UnmapBuffer(Handle handle) noexcept;

    void DestroyBuffer(Handle handle) noexcept;
    void DestroyTexture(Handle handle) noexcept;
    void DestroyPipeline(Handle handle) noexcept;

    DescriptorHandle AllocateRtv() noexcept;
    void             FreeRtv(u64 cpuPtr) noexcept;
    DescriptorHandle AllocateDsv() noexcept;
    void             FreeDsv(u64 cpuPtr) noexcept;
    DescriptorHandle AllocateCbvSrvUav() noexcept;
    void             FreeCbvSrvUav(u64 cpuPtr) noexcept;
    DescriptorHandle AllocateSampler() noexcept;

    void BeginFrame() noexcept;
    void EndFrame() noexcept;
    void WaitForGPU() noexcept;
    void FlushDeferredDeletions() noexcept;

    ID3D12Device*              GetDevice() const noexcept { return device_; }
    ID3D12CommandQueue*        GetCommandQueue() const noexcept { return commandQueue_; }
    ID3D12GraphicsCommandList* GetCommandList() const noexcept { return commandList_; }
    ID3D12DescriptorHeap*      GetCbvSrvUavHeap() const noexcept { return cbvSrvUavHeap_; }
    u32                        GetCurrentFrameIndex() const noexcept { return currentFrame_; }

    u32 GetRtvUsage() const noexcept { return rtvCursor_ - static_cast<u32>(freeRtv_.size()); }
    u32 GetDsvUsage() const noexcept { return dsvCursor_ - static_cast<u32>(freeDsv_.size()); }
    u32 GetCbvSrvUavUsage() const noexcept { return cbvSrvUavCursor_ - static_cast<u32>(freeCbvSrvUav_.size()); }

private:
    struct PendingObjectRelease {
        ID3D12Object* object = nullptr;
        u64           fenceValue = 0;
    };

    struct PendingDescriptorFree {
        u32 index = 0;
        u64 fenceValue = 0;
    };

    GpuDevice() = default;
    ~GpuDevice();

    bool CreateDevice();
    bool CreateCommandQueue();
    bool CreateCopyQueue();
    bool CreateDescriptorHeaps();
    bool CreateCommandAllocators();
    bool CreateFence();
    void WaitForFenceValue(u64 value) noexcept;
    void EnqueueObjectRelease(ID3D12Object* obj) noexcept;
    void DrainDeferredDeletions(u64 completedFence) noexcept;

    ID3D12Device*              device_ = nullptr;
    ID3D12CommandQueue*        commandQueue_ = nullptr;
    ID3D12CommandAllocator*    commandAllocators_[FRAME_COUNT] = {};
    ID3D12GraphicsCommandList* commandList_ = nullptr;

    // Dedicated Copy Queue for VRAM (DEFAULT heap) uploads without stalling Direct rendering
    ID3D12CommandQueue*        copyQueue_ = nullptr;
    ID3D12CommandAllocator*    copyAllocator_ = nullptr;
    ID3D12GraphicsCommandList* copyCmdList_ = nullptr;
    ID3D12Fence*               copyFence_ = nullptr;
    void*                      copyFenceEvent_ = nullptr;
    u64                        copyFenceValue_ = 0;

    ID3D12DescriptorHeap* rtvHeap_ = nullptr;
    ID3D12DescriptorHeap* dsvHeap_ = nullptr;
    ID3D12DescriptorHeap* cbvSrvUavHeap_ = nullptr;
    ID3D12DescriptorHeap* samplerHeap_ = nullptr;

    u32 rtvDescSize_ = 0;
    u32 dsvDescSize_ = 0;
    u32 cbvSrvUavDescSize_ = 0;
    u32 samplerDescSize_ = 0;

    u32 rtvCursor_ = 0;
    u32 dsvCursor_ = 0;
    u32 cbvSrvUavCursor_ = 1;
    u32 samplerCursor_ = 0;
    std::vector<u32> freeRtv_;
    std::vector<u32> freeDsv_;
    std::vector<u32> freeCbvSrvUav_;
    std::vector<u8>  rtvInUse_;
    std::vector<u8>  dsvInUse_;
    std::vector<u8>  cbvSrvUavInUse_;

    ID3D12Fence* fence_ = nullptr;
    void* fenceEvent_ = nullptr;
    u64 fenceValue_ = 0;
    u64 frameFenceValues_[FRAME_COUNT] = {};
    u32 currentFrame_ = 0;

    std::vector<PendingObjectRelease>  pendingReleases_;
    std::vector<PendingDescriptorFree> pendingRtvFrees_;
    std::vector<PendingDescriptorFree> pendingDsvFrees_;
    std::vector<PendingDescriptorFree> pendingCbvSrvUavFrees_;

    std::vector<Buffer>   buffers_;
    std::vector<u32>      freeBuffers_;
    std::vector<Texture>  textures_;
    std::vector<u32>      freeTextures_;
    std::vector<Pipeline> pipelines_;
    std::vector<u32>      freePipelines_;
};

} // namespace StrataEngine::RHI
