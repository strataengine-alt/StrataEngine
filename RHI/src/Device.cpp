#include "RHI/Device.hpp"
#include "RHI/OpenXRSession.hpp"
#include "Core/StrataCompat.hpp"
#include <Windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <dxgidebug.h>
#include <algorithm>
#include <cstring>

namespace StrataEngine::RHI {

namespace {

DXGI_SAMPLE_DESC ResolveSampleDesc(ID3D12Device* dev, DXGI_FORMAT fmt, u32 requestedCount, u32 requestedQuality, DXGI_FORMAT secondaryFmt = DXGI_FORMAT_UNKNOWN) noexcept {
    DXGI_SAMPLE_DESC out{ 1u, 0u };
    if (!dev || requestedCount <= 1u) return out;

    auto normalizeFmt = [](DXGI_FORMAT f) noexcept {
        return (f == DXGI_FORMAT_R32_TYPELESS) ? DXGI_FORMAT_D32_FLOAT : f;
    };
    const DXGI_FORMAT queryFmt1 = normalizeFmt(fmt);
    const DXGI_FORMAT queryFmt2 = normalizeFmt(secondaryFmt);
    u32 count = (requestedCount >= 8u) ? 8u : ((requestedCount >= 4u) ? 4u : 2u);

    while (count > 1u) {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS q1{};
        q1.Format = queryFmt1;
        q1.SampleCount = count;
        q1.Flags = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE;
        const bool ok1 = SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &q1, sizeof(q1))) && q1.NumQualityLevels > 0u;

        u32 minQualityLevels = q1.NumQualityLevels;
        bool ok2 = true;
        if (ok1 && queryFmt2 != DXGI_FORMAT_UNKNOWN && queryFmt2 != queryFmt1) {
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS q2{};
            q2.Format = queryFmt2;
            q2.SampleCount = count;
            q2.Flags = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE;
            ok2 = SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &q2, sizeof(q2))) && q2.NumQualityLevels > 0u;
            if (ok2) {
                minQualityLevels = std::min(minQualityLevels, q2.NumQualityLevels);
            }
        }

        if (ok1 && ok2 && minQualityLevels > 0u) {
            out.Count = count;
            if (requestedQuality == 0xFFFFFFFFu) {
                out.Quality = (minQualityLevels > 1u) ? (minQualityLevels - 1u) : 0u;
            } else {
                out.Quality = (requestedQuality < minQualityLevels) ? requestedQuality : (minQualityLevels - 1u);
            }
            return out;
        }
        count /= 2u;
    }
    return out;
}

} // namespace

GpuDevice& GpuDevice::Get() noexcept {
    static GpuDevice instance;
    return instance;
}

GpuDevice::~GpuDevice() { Shutdown(); }

bool GpuDevice::Initialize() {
    if (device_) return true;
    if (!CreateDevice()) return false;
    if (!CreateCommandQueue()) return false;
    if (!CreateCopyQueue()) return false;
    if (!CreateDescriptorHeaps()) return false;
    if (!CreateCommandAllocators()) return false;
    if (!CreateFence()) return false;
    return true;
}

bool GpuDevice::CreateDevice() {
    UINT dxgiFlags = 0;
#if STRATA_DEBUG
    ID3D12Debug* debugController = nullptr;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugController)))) {
        debugController->EnableDebugLayer();
        // GPU-Based Validation (GBV) instruments every PSO on CPU and can stall startup for >10s;
        // keep standard Debug Layer always on in Debug, and enable GBV on demand via STRATA_DX12_GBV=1.
        if (const char* gbvEnv = std::getenv("STRATA_DX12_GBV"); gbvEnv && gbvEnv[0] == '1') {
            ID3D12Debug1* debug1 = nullptr;
            if (SUCCEEDED(debugController->QueryInterface(IID_PPV_ARGS(&debug1))) && debug1) {
                debug1->SetEnableGPUBasedValidation(TRUE);
                debug1->Release();
            }
        }
        debugController->Release();
        dxgiFlags |= DXGI_CREATE_FACTORY_DEBUG;
    }
#endif

    IDXGIFactory4* factory = nullptr;
    HRESULT hr = CreateDXGIFactory2(dxgiFlags, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return false;

    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_12_1,
        D3D_FEATURE_LEVEL_12_0,
        D3D_FEATURE_LEVEL_11_0
    };

    IDXGIAdapter1* selectedAdapter = nullptr;
    D3D_FEATURE_LEVEL selectedLevel = D3D_FEATURE_LEVEL_11_0;

    auto trySelectAdapter = [&](IDXGIAdapter1* candidate) -> bool {
        if (!candidate) return false;
        DXGI_ADAPTER_DESC1 desc{};
        candidate->GetDesc1(&desc);
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            return false;
        }
        for (auto lvl : levels) {
            if (SUCCEEDED(D3D12CreateDevice(candidate, lvl, _uuidof(ID3D12Device), nullptr))) {
                selectedLevel = lvl;
                selectedAdapter = candidate;
                return true;
            }
        }
        return false;
    };

    // Prefer discrete / high-performance GPU on hybrid systems
    IDXGIFactory6* factory6 = nullptr;
    if (SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&factory6))) && factory6) {
        IDXGIAdapter1* candidate = nullptr;
        for (UINT i = 0; !selectedAdapter && factory6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&candidate)) != DXGI_ERROR_NOT_FOUND; ++i) {
            if (!trySelectAdapter(candidate)) {
                candidate->Release();
            }
            candidate = nullptr;
        }
        factory6->Release();
    }

    if (!selectedAdapter) {
        IDXGIAdapter1* candidate = nullptr;
        for (UINT i = 0; !selectedAdapter && factory->EnumAdapters1(i, &candidate) != DXGI_ERROR_NOT_FOUND; ++i) {
            if (!trySelectAdapter(candidate)) {
                candidate->Release();
            }
            candidate = nullptr;
        }
    }

    if (selectedAdapter) {
        hr = D3D12CreateDevice(selectedAdapter, selectedLevel, IID_PPV_ARGS(&device_));
        selectedAdapter->Release();
    } else {
        IDXGIAdapter* warp = nullptr;
        if (SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))) {
            hr = D3D12CreateDevice(warp, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device_));
            warp->Release();
        }
    }

    factory->Release();
    return SUCCEEDED(hr) && device_ != nullptr;
}

bool GpuDevice::CreateCommandQueue() {
    D3D12_COMMAND_QUEUE_DESC desc{};
    desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    return SUCCEEDED(device_->CreateCommandQueue(&desc, IID_PPV_ARGS(&commandQueue_)));
}

bool GpuDevice::CreateCopyQueue() {
    D3D12_COMMAND_QUEUE_DESC qdesc{};
    qdesc.Type = D3D12_COMMAND_LIST_TYPE_COPY;
    qdesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    if (FAILED(device_->CreateCommandQueue(&qdesc, IID_PPV_ARGS(&copyQueue_)))) {
        return false;
    }
    if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COPY, IID_PPV_ARGS(&copyAllocator_)))) {
        return false;
    }
    if (FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COPY, copyAllocator_, nullptr, IID_PPV_ARGS(&copyCmdList_)))) {
        return false;
    }
    copyCmdList_->Close();

    if (FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&copyFence_)))) {
        return false;
    }
    copyFenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    return copyFenceEvent_ != nullptr;
}

bool GpuDevice::CreateDescriptorHeaps() {
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = MAX_RTV_DESCRIPTORS;
    if (FAILED(device_->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&rtvHeap_)))) return false;

    D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
    dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvDesc.NumDescriptors = MAX_DSV_DESCRIPTORS;
    if (FAILED(device_->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&dsvHeap_)))) return false;

    D3D12_DESCRIPTOR_HEAP_DESC cbvDesc{};
    cbvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    cbvDesc.NumDescriptors = MAX_CBV_SRV_UAV;
    cbvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device_->CreateDescriptorHeap(&cbvDesc, IID_PPV_ARGS(&cbvSrvUavHeap_)))) return false;

    D3D12_DESCRIPTOR_HEAP_DESC sampDesc{};
    sampDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
    sampDesc.NumDescriptors = MAX_SAMPLERS;
    sampDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device_->CreateDescriptorHeap(&sampDesc, IID_PPV_ARGS(&samplerHeap_)))) return false;

    rtvDescSize_       = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    dsvDescSize_       = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    cbvSrvUavDescSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    samplerDescSize_   = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);

    rtvInUse_.assign(MAX_RTV_DESCRIPTORS, 0u);
    dsvInUse_.assign(MAX_DSV_DESCRIPTORS, 0u);
    cbvSrvUavInUse_.assign(MAX_CBV_SRV_UAV, 0u);
    cbvSrvUavInUse_[0] = 1u; // Slot 0 reserved for ImGui font atlas
    return true;
}

bool GpuDevice::CreateCommandAllocators() {
    for (u32 i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&commandAllocators_[i])))) {
            return false;
        }
    }
    if (FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, commandAllocators_[0], nullptr, IID_PPV_ARGS(&commandList_)))) {
        return false;
    }
    commandList_->Close();
    return true;
}

bool GpuDevice::CreateFence() {
    if (FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)))) return false;
    fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    return fenceEvent_ != nullptr;
}

void GpuDevice::Shutdown() noexcept {
    if (!device_) return;

    WaitForGPU();
    DrainDeferredDeletions(UINT64_MAX);

    for (auto& b : buffers_) { if (b.resource) { b.resource->Release(); b.resource = nullptr; } }
    buffers_.clear(); freeBuffers_.clear();

    for (auto& t : textures_) { if (t.resource) { t.resource->Release(); t.resource = nullptr; } }
    textures_.clear(); freeTextures_.clear();

    for (auto& p : pipelines_) {
        if (p.pso) { p.pso->Release(); p.pso = nullptr; }
        if (p.rootSignature) { p.rootSignature->Release(); p.rootSignature = nullptr; }
    }
    pipelines_.clear(); freePipelines_.clear();

    if (copyCmdList_)    { copyCmdList_->Release();    copyCmdList_ = nullptr; }
    if (copyAllocator_)  { copyAllocator_->Release();  copyAllocator_ = nullptr; }
    if (copyFenceEvent_) { CloseHandle(static_cast<HANDLE>(copyFenceEvent_)); copyFenceEvent_ = nullptr; }
    if (copyFence_)      { copyFence_->Release();      copyFence_ = nullptr; }
    if (copyQueue_)      { copyQueue_->Release();      copyQueue_ = nullptr; }

    if (commandList_) { commandList_->Release(); commandList_ = nullptr; }
    for (u32 i = 0; i < FRAME_COUNT; ++i) {
        if (commandAllocators_[i]) { commandAllocators_[i]->Release(); commandAllocators_[i] = nullptr; }
    }

    if (fenceEvent_) { CloseHandle(static_cast<HANDLE>(fenceEvent_)); fenceEvent_ = nullptr; }
    if (fence_) { fence_->Release(); fence_ = nullptr; }

    if (rtvHeap_)       { rtvHeap_->Release();       rtvHeap_ = nullptr; }
    if (dsvHeap_)       { dsvHeap_->Release();       dsvHeap_ = nullptr; }
    if (cbvSrvUavHeap_) { cbvSrvUavHeap_->Release(); cbvSrvUavHeap_ = nullptr; }
    if (samplerHeap_)   { samplerHeap_->Release();   samplerHeap_ = nullptr; }

    if (commandQueue_) { commandQueue_->Release(); commandQueue_ = nullptr; }
    device_->Release();
    device_ = nullptr;

    rtvCursor_ = 0;
    dsvCursor_ = 0;
    cbvSrvUavCursor_ = 1;
    samplerCursor_ = 0;
    freeRtv_.clear();
    freeDsv_.clear();
    freeCbvSrvUav_.clear();
    rtvInUse_.clear();
    dsvInUse_.clear();
    cbvSrvUavInUse_.clear();
    pendingReleases_.clear();
    pendingRtvFrees_.clear();
    pendingDsvFrees_.clear();
    pendingCbvSrvUavFrees_.clear();
    fenceValue_ = 0;
    copyFenceValue_ = 0;
    for (u32 i = 0; i < FRAME_COUNT; ++i) frameFenceValues_[i] = 0;
    currentFrame_ = 0;
}

Handle GpuDevice::CreateBuffer(const BufferDesc& desc) {
    if (!device_ || desc.size == 0) return Handle{};

    u64 alignedSize = desc.size;
    if (desc.usage == BufferUsage::Constant) {
        alignedSize = (alignedSize + 255ull) & ~255ull;
    }

    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_STATES initialState = D3D12_RESOURCE_STATE_COMMON;
    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;

    if (desc.cpuAccess == CpuAccess::Write) {
        heapProps.Type = D3D12_HEAP_TYPE_UPLOAD;
        initialState = D3D12_RESOURCE_STATE_GENERIC_READ;
    } else if (desc.cpuAccess == CpuAccess::Read) {
        heapProps.Type = D3D12_HEAP_TYPE_READBACK;
        initialState = D3D12_RESOURCE_STATE_COPY_DEST;
    } else if (desc.usage == BufferUsage::Storage) {
        flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    }

    D3D12_RESOURCE_DESC resDesc{};
    resDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    resDesc.Width = alignedSize;
    resDesc.Height = 1;
    resDesc.DepthOrArraySize = 1;
    resDesc.MipLevels = 1;
    resDesc.Format = DXGI_FORMAT_UNKNOWN;
    resDesc.SampleDesc.Count = 1;
    resDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    resDesc.Flags = flags;

    ID3D12Resource* resource = nullptr;
    if (FAILED(device_->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &resDesc, initialState, nullptr, IID_PPV_ARGS(&resource)))) {
        return Handle{};
    }

    u32 idx = 0;
    if (!freeBuffers_.empty()) {
        idx = freeBuffers_.back();
        freeBuffers_.pop_back();
    } else {
        idx = static_cast<u32>(buffers_.size());
        buffers_.push_back(Buffer{});
    }

    auto& buf = buffers_[idx];
    buf.resource = resource;
    buf.size = alignedSize;
    buf.stride = desc.stride;
    buf.cpuAccess = desc.cpuAccess;
    buf.generation = (buf.generation == 0) ? 1u : buf.generation;

    return Handle{ idx, buf.generation };
}

Handle GpuDevice::CreateBufferWithData(const BufferDesc& desc, const void* initialData, u64 dataSize) {
    if (!device_ || desc.size == 0) return Handle{};
    if (!initialData || dataSize == 0) {
        return CreateBuffer(desc);
    }

    const u64 copyBytes = std::min(desc.size, dataSize);

    // If caller explicitly requested UPLOAD heap, map and copy directly
    if (desc.cpuAccess == CpuAccess::Write || !copyQueue_ || !copyAllocator_ || !copyCmdList_ || !copyFence_) {
        BufferDesc uploadDesc = desc;
        if (uploadDesc.cpuAccess == CpuAccess::None) {
            uploadDesc.cpuAccess = CpuAccess::Write;
        }
        Handle h = CreateBuffer(uploadDesc);
        if (!h.Valid()) return Handle{};
        if (void* mapped = MapBuffer(h)) {
            std::memcpy(mapped, initialData, static_cast<size_t>(copyBytes));
            UnmapBuffer(h);
        }
        return h;
    }

    // Create destination buffer in VRAM (D3D12_HEAP_TYPE_DEFAULT, initial state COMMON)
    BufferDesc defaultDesc = desc;
    defaultDesc.cpuAccess = CpuAccess::None;
    Handle dstHandle = CreateBuffer(defaultDesc);
    if (!dstHandle.Valid()) return Handle{};
    const Buffer* dstBuf = GetBuffer(dstHandle);
    if (!dstBuf || !dstBuf->resource) {
        DestroyBuffer(dstHandle);
        return Handle{};
    }

    // Transient staging UPLOAD buffer
    D3D12_HEAP_PROPERTIES uploadHeap{};
    uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC stagingDesc{};
    stagingDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    stagingDesc.Width = copyBytes;
    stagingDesc.Height = 1;
    stagingDesc.DepthOrArraySize = 1;
    stagingDesc.MipLevels = 1;
    stagingDesc.Format = DXGI_FORMAT_UNKNOWN;
    stagingDesc.SampleDesc.Count = 1;
    stagingDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ID3D12Resource* staging = nullptr;
    if (FAILED(device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &stagingDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&staging)))) {
        DestroyBuffer(dstHandle);
        return Handle{};
    }

    void* mapped = nullptr;
    D3D12_RANGE readRange{ 0, 0 };
    if (FAILED(staging->Map(0, &readRange, &mapped)) || !mapped) {
        staging->Release();
        DestroyBuffer(dstHandle);
        return Handle{};
    }
    std::memcpy(mapped, initialData, static_cast<size_t>(copyBytes));
    staging->Unmap(0, nullptr);

    // Execute DMA transfer on dedicated Copy Queue (no stall on Direct rendering queue)
    copyAllocator_->Reset();
    copyCmdList_->Reset(copyAllocator_, nullptr);
    copyCmdList_->CopyBufferRegion(dstBuf->resource, 0, staging, 0, copyBytes);
    copyCmdList_->Close();

    ID3D12CommandList* lists[] = { copyCmdList_ };
    copyQueue_->ExecuteCommandLists(1, lists);
    const u64 signalVal = ++copyFenceValue_;
    if (SUCCEEDED(copyQueue_->Signal(copyFence_, signalVal))) {
        if (copyFence_->GetCompletedValue() < signalVal) {
            copyFence_->SetEventOnCompletion(signalVal, static_cast<HANDLE>(copyFenceEvent_));
            WaitForSingleObject(static_cast<HANDLE>(copyFenceEvent_), INFINITE);
        }
    }

    staging->Release();
    return dstHandle;
}

Handle GpuDevice::CreateTexture(const TextureDesc& desc) {
    if (!device_ || desc.width == 0 || desc.height == 0) return Handle{};

    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

    const DXGI_FORMAT dxgiFmt = static_cast<DXGI_FORMAT>(desc.format);
    const DXGI_SAMPLE_DESC sampleDesc = ResolveSampleDesc(device_, dxgiFmt, desc.sampleCount, desc.sampleQuality);

    D3D12_RESOURCE_DESC resDesc{};
    resDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    resDesc.Width = desc.width;
    resDesc.Height = desc.height;
    resDesc.DepthOrArraySize = desc.arraySize;
    resDesc.MipLevels = (sampleDesc.Count > 1u) ? 1u : desc.mipLevels;
    resDesc.Format = dxgiFmt;
    resDesc.SampleDesc = sampleDesc;
    resDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    D3D12_CLEAR_VALUE clearValue{};
    const D3D12_CLEAR_VALUE* clearPtr = nullptr;
    D3D12_RESOURCE_STATES initialState = D3D12_RESOURCE_STATE_COMMON;

    if (desc.usage == TextureUsage::DepthStencil) {
        resDesc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        initialState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        clearValue.Format = (desc.format == TextureFormat::R32Typeless) ? DXGI_FORMAT_D32_FLOAT : resDesc.Format;
        clearValue.DepthStencil.Depth = desc.depthClearValue;
        clearValue.DepthStencil.Stencil = 0;
        clearPtr = &clearValue;
    } else if (desc.usage == TextureUsage::RenderTarget) {
        resDesc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        initialState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        clearValue.Format = resDesc.Format;
        clearValue.Color[0] = 0.0f;
        clearValue.Color[1] = 0.0f;
        clearValue.Color[2] = 0.0f;
        clearValue.Color[3] = 1.0f;
        clearPtr = &clearValue;
    } else if (desc.usage == TextureUsage::UnorderedAccess) {
        resDesc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    }

    ID3D12Resource* resource = nullptr;
    if (FAILED(device_->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &resDesc, initialState, clearPtr, IID_PPV_ARGS(&resource)))) {
        return Handle{};
    }

    u32 idx = 0;
    if (!freeTextures_.empty()) {
        idx = freeTextures_.back();
        freeTextures_.pop_back();
    } else {
        idx = static_cast<u32>(textures_.size());
        textures_.push_back(Texture{});
    }

    auto& tex = textures_[idx];
    tex.resource = resource;
    tex.width = desc.width;
    tex.height = desc.height;
    tex.format = desc.format;
    tex.mipLevels = static_cast<u16>(resDesc.MipLevels);
    tex.sampleCount = sampleDesc.Count;
    tex.sampleQuality = sampleDesc.Quality;
    tex.generation = (tex.generation == 0) ? 1u : tex.generation;

    return Handle{ idx, tex.generation };
}

Handle GpuDevice::CreatePipeline(const PipelineDesc& desc) {
    if (!device_ || !desc.vertexShaderBytecode || (!desc.depthOnly && !desc.pixelShaderBytecode)) {
        return Handle{};
    }

    D3D12_DESCRIPTOR_RANGE srvStaticRange{};
    srvStaticRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvStaticRange.NumDescriptors = 1;
    srvStaticRange.BaseShaderRegister = 0;
    srvStaticRange.RegisterSpace = 0;
    srvStaticRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_DESCRIPTOR_RANGE srvDynamicRange{};
    srvDynamicRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvDynamicRange.NumDescriptors = 1;
    srvDynamicRange.BaseShaderRegister = 1;
    srvDynamicRange.RegisterSpace = 0;
    srvDynamicRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_DESCRIPTOR_RANGE srvExtraRange{};
    srvExtraRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvExtraRange.NumDescriptors = 1;
    srvExtraRange.BaseShaderRegister = 5;
    srvExtraRange.RegisterSpace = 0;
    srvExtraRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_DESCRIPTOR_RANGE srvAlbedoRange{};
    srvAlbedoRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvAlbedoRange.NumDescriptors = 1;
    srvAlbedoRange.BaseShaderRegister = 6;
    srvAlbedoRange.RegisterSpace = 0;
    srvAlbedoRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_DESCRIPTOR_RANGE srvNormalRange{};
    srvNormalRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvNormalRange.NumDescriptors = 1;
    srvNormalRange.BaseShaderRegister = 7;
    srvNormalRange.RegisterSpace = 0;
    srvNormalRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_DESCRIPTOR_RANGE srvMrRange{};
    srvMrRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvMrRange.NumDescriptors = 1;
    srvMrRange.BaseShaderRegister = 8;
    srvMrRange.RegisterSpace = 0;
    srvMrRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    // Tier 1 AAA Translucency: SceneColorCopy (t10) & SceneDepthCopy (t11)
    D3D12_DESCRIPTOR_RANGE srvSceneColorRange{};
    srvSceneColorRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvSceneColorRange.NumDescriptors = 1;
    srvSceneColorRange.BaseShaderRegister = 10;
    srvSceneColorRange.RegisterSpace = 0;
    srvSceneColorRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_DESCRIPTOR_RANGE srvSceneDepthRange{};
    srvSceneDepthRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvSceneDepthRange.NumDescriptors = 1;
    srvSceneDepthRange.BaseShaderRegister = 11;
    srvSceneDepthRange.RegisterSpace = 0;
    srvSceneDepthRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_ROOT_PARAMETER rootParams[14]{};
    rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    rootParams[0].Descriptor.ShaderRegister = 0;
    rootParams[0].Descriptor.RegisterSpace = 0;
    rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rootParams[1].DescriptorTable.NumDescriptorRanges = 1;
    rootParams[1].DescriptorTable.pDescriptorRanges = &srvStaticRange;
    rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rootParams[2].DescriptorTable.NumDescriptorRanges = 1;
    rootParams[2].DescriptorTable.pDescriptorRanges = &srvDynamicRange;
    rootParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    rootParams[3].Descriptor.ShaderRegister = 2;
    rootParams[3].Descriptor.RegisterSpace = 0;
    rootParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    rootParams[4].Descriptor.ShaderRegister = 3;
    rootParams[4].Descriptor.RegisterSpace = 0;
    rootParams[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    rootParams[5].Descriptor.ShaderRegister = 4;
    rootParams[5].Descriptor.RegisterSpace = 0;
    rootParams[5].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rootParams[6].DescriptorTable.NumDescriptorRanges = 1;
    rootParams[6].DescriptorTable.pDescriptorRanges = &srvExtraRange;
    rootParams[6].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[7].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rootParams[7].DescriptorTable.NumDescriptorRanges = 1;
    rootParams[7].DescriptorTable.pDescriptorRanges = &srvAlbedoRange;
    rootParams[7].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[8].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rootParams[8].DescriptorTable.NumDescriptorRanges = 1;
    rootParams[8].DescriptorTable.pDescriptorRanges = &srvNormalRange;
    rootParams[8].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[9].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rootParams[9].DescriptorTable.NumDescriptorRanges = 1;
    rootParams[9].DescriptorTable.pDescriptorRanges = &srvMrRange;
    rootParams[9].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    // StrataBake Volumetric GI Volume CB (b1) + Probe StructuredBuffer SRV (t9)
    rootParams[10].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    rootParams[10].Descriptor.ShaderRegister = 1;
    rootParams[10].Descriptor.RegisterSpace = 0;
    rootParams[10].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[11].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    rootParams[11].Descriptor.ShaderRegister = 9;
    rootParams[11].Descriptor.RegisterSpace = 0;
    rootParams[11].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[12].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rootParams[12].DescriptorTable.NumDescriptorRanges = 1;
    rootParams[12].DescriptorTable.pDescriptorRanges = &srvSceneColorRange;
    rootParams[12].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[13].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rootParams[13].DescriptorTable.NumDescriptorRanges = 1;
    rootParams[13].DescriptorTable.pDescriptorRanges = &srvSceneDepthRange;
    rootParams[13].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC samplers[4]{};
    samplers[0].Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    samplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[0].MaxAnisotropy = 1;
    samplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    samplers[0].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    samplers[0].MinLOD = 0.0f;
    samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
    samplers[0].ShaderRegister = 0;
    samplers[0].RegisterSpace = 0;
    samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samplers[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].MaxAnisotropy = 1;
    samplers[1].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    samplers[1].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK;
    samplers[1].MinLOD = 0.0f;
    samplers[1].MaxLOD = D3D12_FLOAT32_MAX;
    samplers[1].ShaderRegister = 1;
    samplers[1].RegisterSpace = 0;
    samplers[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    samplers[2].Filter = D3D12_FILTER_ANISOTROPIC;
    samplers[2].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[2].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[2].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[2].MaxAnisotropy = 8;
    samplers[2].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    samplers[2].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    samplers[2].MinLOD = 0.0f;
    samplers[2].MaxLOD = D3D12_FLOAT32_MAX;
    samplers[2].ShaderRegister = 2;
    samplers[2].RegisterSpace = 0;
    samplers[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    // s3: Pixel-Perfect Point/Nearest sampler (zero bilinear/trilinear/anisotropic filtering)
    samplers[3].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    samplers[3].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[3].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[3].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[3].MaxAnisotropy = 1;
    samplers[3].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    samplers[3].BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
    samplers[3].MinLOD = 0.0f;
    samplers[3].MaxLOD = D3D12_FLOAT32_MAX;
    samplers[3].ShaderRegister = 3;
    samplers[3].RegisterSpace = 0;
    samplers[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters = 14;
    rsDesc.pParameters = rootParams;
    rsDesc.NumStaticSamplers = 4;
    rsDesc.pStaticSamplers = samplers;
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ID3DBlob* rsBlob = nullptr;
    ID3DBlob* errBlob = nullptr;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &errBlob))) {
        if (errBlob) errBlob->Release();
        return Handle{};
    }

    ID3D12RootSignature* rootSignature = nullptr;
    HRESULT hr = device_->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(), IID_PPV_ARGS(&rootSignature));
    rsBlob->Release();
    if (errBlob) errBlob->Release();
    if (FAILED(hr)) return Handle{};

    D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
    };

    const DXGI_FORMAT rtvFmt = desc.depthOnly ? DXGI_FORMAT_UNKNOWN : static_cast<DXGI_FORMAT>(desc.renderTargetFormat);
    const DXGI_FORMAT dsvFmt = desc.depthEnable ? static_cast<DXGI_FORMAT>(desc.depthFormat) : DXGI_FORMAT_UNKNOWN;
    const DXGI_FORMAT sampleCheckFmt = desc.depthOnly ? dsvFmt : rtvFmt;
    const DXGI_FORMAT sampleCheckSecondary = desc.depthOnly ? DXGI_FORMAT_UNKNOWN : dsvFmt;
    const DXGI_SAMPLE_DESC sampleDesc = ResolveSampleDesc(device_, sampleCheckFmt, desc.sampleCount, desc.sampleQuality, sampleCheckSecondary);

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = rootSignature;
    psoDesc.VS = { desc.vertexShaderBytecode, desc.vertexShaderSize };
    if (desc.pixelShaderBytecode && desc.pixelShaderSize > 0) {
        psoDesc.PS = { desc.pixelShaderBytecode, desc.pixelShaderSize };
    }
    if (desc.noInputLayout) {
        psoDesc.InputLayout = { nullptr, 0 };
    } else {
        psoDesc.InputLayout = { inputLayout, 3 };
    }
    psoDesc.PrimitiveTopologyType = desc.lineList ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    psoDesc.NumRenderTargets = desc.depthOnly ? 0u : 1u;
    psoDesc.RTVFormats[0] = rtvFmt;
    psoDesc.DSVFormat = dsvFmt;
    psoDesc.SampleDesc = sampleDesc;
    psoDesc.SampleMask = UINT_MAX;

    psoDesc.RasterizerState.FillMode = desc.wireframe ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
    psoDesc.RasterizerState.CullMode = (desc.lineList || desc.wireframe || desc.noInputLayout || desc.twoSided) ? D3D12_CULL_MODE_NONE : D3D12_CULL_MODE_BACK;
    psoDesc.RasterizerState.FrontCounterClockwise = TRUE;
    psoDesc.RasterizerState.DepthClipEnable = TRUE;
    psoDesc.RasterizerState.MultisampleEnable = (sampleDesc.Count > 1u) ? TRUE : FALSE;
    psoDesc.RasterizerState.AntialiasedLineEnable = (sampleDesc.Count > 1u && desc.lineList) ? TRUE : FALSE;
    if (desc.depthOnly) {
        psoDesc.RasterizerState.DepthBias = 1000;
        psoDesc.RasterizerState.DepthBiasClamp = 0.0f;
        psoDesc.RasterizerState.SlopeScaledDepthBias = 1.5f;
    }

    auto& rtBlend = psoDesc.BlendState.RenderTarget[0];
    rtBlend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    if (desc.blendMode == BlendMode::PremultipliedAlpha) {
        rtBlend.BlendEnable           = TRUE;
        rtBlend.SrcBlend              = D3D12_BLEND_ONE;
        rtBlend.DestBlend             = D3D12_BLEND_INV_SRC_ALPHA;
        rtBlend.BlendOp               = D3D12_BLEND_OP_ADD;
        rtBlend.SrcBlendAlpha         = D3D12_BLEND_ONE;
        rtBlend.DestBlendAlpha        = D3D12_BLEND_INV_SRC_ALPHA;
        rtBlend.BlendOpAlpha          = D3D12_BLEND_OP_ADD;
    } else if (desc.blendMode == BlendMode::Additive) {
        rtBlend.BlendEnable           = TRUE;
        rtBlend.SrcBlend              = D3D12_BLEND_SRC_ALPHA;
        rtBlend.DestBlend             = D3D12_BLEND_ONE;
        rtBlend.BlendOp               = D3D12_BLEND_OP_ADD;
        rtBlend.SrcBlendAlpha         = D3D12_BLEND_ONE;
        rtBlend.DestBlendAlpha        = D3D12_BLEND_ONE;
        rtBlend.BlendOpAlpha          = D3D12_BLEND_OP_ADD;
    }

    psoDesc.DepthStencilState.DepthEnable = desc.depthEnable ? TRUE : FALSE;
    psoDesc.DepthStencilState.DepthWriteMask = (desc.depthEnable && desc.depthWrite) ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    psoDesc.DepthStencilState.DepthFunc = desc.reversedZ ? D3D12_COMPARISON_FUNC_GREATER_EQUAL : D3D12_COMPARISON_FUNC_LESS;

    ID3D12PipelineState* pso = nullptr;
    hr = device_->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&pso));
    if (FAILED(hr)) {
        rootSignature->Release();
        return Handle{};
    }

    u32 idx = 0;
    if (!freePipelines_.empty()) {
        idx = freePipelines_.back();
        freePipelines_.pop_back();
    } else {
        idx = static_cast<u32>(pipelines_.size());
        pipelines_.push_back(Pipeline{});
    }

    auto& p = pipelines_[idx];
    p.pso = pso;
    p.rootSignature = rootSignature;
    p.generation = (p.generation == 0) ? 1u : p.generation;
    return Handle{ idx, p.generation };
}

Handle GpuDevice::CreateComputePipeline(const ComputePipelineDesc& desc) {
    if (!device_ || !desc.computeShaderBytecode || desc.computeShaderSize == 0) {
        return Handle{};
    }

    D3D12_ROOT_PARAMETER rootParams[6]{};
    rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    rootParams[0].Descriptor.ShaderRegister = 0;
    rootParams[0].Descriptor.RegisterSpace = 0;
    rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    rootParams[1].Descriptor.ShaderRegister = 0;
    rootParams[1].Descriptor.RegisterSpace = 0;
    rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    rootParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    rootParams[2].Descriptor.ShaderRegister = 1;
    rootParams[2].Descriptor.RegisterSpace = 0;
    rootParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    rootParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    rootParams[3].Descriptor.ShaderRegister = 0;
    rootParams[3].Descriptor.RegisterSpace = 0;
    rootParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    rootParams[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    rootParams[4].Descriptor.ShaderRegister = 1;
    rootParams[4].Descriptor.RegisterSpace = 0;
    rootParams[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    rootParams[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    rootParams[5].Descriptor.ShaderRegister = 2;
    rootParams[5].Descriptor.RegisterSpace = 0;
    rootParams[5].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters = 6;
    rsDesc.pParameters = rootParams;
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

    ID3DBlob* rsBlob = nullptr;
    ID3DBlob* errBlob = nullptr;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &errBlob))) {
        if (errBlob) errBlob->Release();
        return Handle{};
    }

    ID3D12RootSignature* rootSignature = nullptr;
    HRESULT hr = device_->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(), IID_PPV_ARGS(&rootSignature));
    rsBlob->Release();
    if (errBlob) errBlob->Release();
    if (FAILED(hr)) return Handle{};

    D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = rootSignature;
    psoDesc.CS = { desc.computeShaderBytecode, desc.computeShaderSize };

    ID3D12PipelineState* pso = nullptr;
    hr = device_->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(&pso));
    if (FAILED(hr)) {
        rootSignature->Release();
        return Handle{};
    }

    u32 idx = 0;
    if (!freePipelines_.empty()) {
        idx = freePipelines_.back();
        freePipelines_.pop_back();
    } else {
        idx = static_cast<u32>(pipelines_.size());
        pipelines_.push_back(Pipeline{});
    }

    auto& p = pipelines_[idx];
    p.pso = pso;
    p.rootSignature = rootSignature;
    p.generation = (p.generation == 0) ? 1u : p.generation;
    return Handle{ idx, p.generation };
}

Handle GpuDevice::CreateSampler(const SamplerDesc& desc) {
    DescriptorHandle slot = AllocateSampler();
    if (!slot.Valid() || !device_) return Handle{};

    D3D12_SAMPLER_DESC sdesc{};
    sdesc.Filter = desc.linearFilter ? D3D12_FILTER_MIN_MAG_MIP_LINEAR : D3D12_FILTER_MIN_MAG_MIP_POINT;
    auto addr = desc.wrap ? D3D12_TEXTURE_ADDRESS_MODE_WRAP : D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sdesc.AddressU = addr;
    sdesc.AddressV = addr;
    sdesc.AddressW = addr;
    sdesc.MaxLOD = D3D12_FLOAT32_MAX;

    D3D12_CPU_DESCRIPTOR_HANDLE cpu{ static_cast<SIZE_T>(slot.cpuPtr) };
    device_->CreateSampler(&sdesc, cpu);
    return Handle{ slot.index, 1 };
}

const Buffer* GpuDevice::GetBuffer(Handle handle) const noexcept {
    if (!handle.Valid() || handle.id >= buffers_.size()) return nullptr;
    const auto& b = buffers_[handle.id];
    return (b.resource && b.generation == handle.generation) ? &b : nullptr;
}

const Texture* GpuDevice::GetTexture(Handle handle) const noexcept {
    if (!handle.Valid() || handle.id >= textures_.size()) return nullptr;
    const auto& t = textures_[handle.id];
    return (t.resource && t.generation == handle.generation) ? &t : nullptr;
}

const Pipeline* GpuDevice::GetPipeline(Handle handle) const noexcept {
    if (!handle.Valid() || handle.id >= pipelines_.size()) return nullptr;
    const auto& p = pipelines_[handle.id];
    return (p.pso && p.generation == handle.generation) ? &p : nullptr;
}

void* GpuDevice::MapBuffer(Handle handle) noexcept {
    if (!handle.Valid() || handle.id >= buffers_.size()) return nullptr;
    auto& buf = buffers_[handle.id];
    if (!buf.resource || buf.generation != handle.generation) return nullptr;

    void* data = nullptr;
    if (buf.cpuAccess == CpuAccess::Read) {
        return SUCCEEDED(buf.resource->Map(0, nullptr, &data)) ? data : nullptr;
    }
    D3D12_RANGE readRange{ 0, 0 };
    return SUCCEEDED(buf.resource->Map(0, &readRange, &data)) ? data : nullptr;
}

void GpuDevice::UnmapBuffer(Handle handle) noexcept {
    if (!handle.Valid() || handle.id >= buffers_.size()) return;
    auto& buf = buffers_[handle.id];
    if (buf.resource && buf.generation == handle.generation) {
        if (buf.cpuAccess == CpuAccess::Read) {
            D3D12_RANGE writtenRange{ 0, 0 };
            buf.resource->Unmap(0, &writtenRange);
        } else {
            buf.resource->Unmap(0, nullptr);
        }
    }
}

void GpuDevice::EnqueueObjectRelease(ID3D12Object* obj) noexcept {
    if (!obj) return;
    if (!device_ || !fence_) {
        obj->Release();
        return;
    }
    pendingReleases_.push_back(PendingObjectRelease{ obj, fenceValue_ + 1ull });
}

void GpuDevice::DrainDeferredDeletions(u64 completedFence) noexcept {
    auto drainObjects = [&]() {
        size_t writeIdx = 0;
        for (size_t i = 0; i < pendingReleases_.size(); ++i) {
            if (pendingReleases_[i].fenceValue <= completedFence) {
                if (pendingReleases_[i].object) {
                    pendingReleases_[i].object->Release();
                }
            } else {
                pendingReleases_[writeIdx++] = pendingReleases_[i];
            }
        }
        pendingReleases_.resize(writeIdx);
    };

    auto drainDescriptors = [&](std::vector<PendingDescriptorFree>& pending, std::vector<u32>& freeList, std::vector<u8>& inUse) {
        size_t writeIdx = 0;
        for (size_t i = 0; i < pending.size(); ++i) {
            if (pending[i].fenceValue <= completedFence) {
                const u32 idx = pending[i].index;
                if (idx < inUse.size() && inUse[idx]) {
                    inUse[idx] = 0u;
                    freeList.push_back(idx);
                }
            } else {
                pending[writeIdx++] = pending[i];
            }
        }
        pending.resize(writeIdx);
    };

    drainObjects();
    drainDescriptors(pendingRtvFrees_, freeRtv_, rtvInUse_);
    drainDescriptors(pendingDsvFrees_, freeDsv_, dsvInUse_);
    drainDescriptors(pendingCbvSrvUavFrees_, freeCbvSrvUav_, cbvSrvUavInUse_);
}

void GpuDevice::FlushDeferredDeletions() noexcept {
    if (!fence_) return;
    DrainDeferredDeletions(fence_->GetCompletedValue());
}

void GpuDevice::DestroyBuffer(Handle handle) noexcept {
    if (!handle.Valid() || handle.id >= buffers_.size()) return;
    auto& buf = buffers_[handle.id];
    if (buf.resource && buf.generation == handle.generation) {
        EnqueueObjectRelease(buf.resource);
        buf.resource = nullptr;
        buf.cpuAccess = CpuAccess::None;
        buf.generation++;
        freeBuffers_.push_back(handle.id);
    }
}

void GpuDevice::DestroyTexture(Handle handle) noexcept {
    if (!handle.Valid() || handle.id >= textures_.size()) return;
    auto& tex = textures_[handle.id];
    if (tex.resource && tex.generation == handle.generation) {
        EnqueueObjectRelease(tex.resource);
        tex.resource = nullptr;
        tex.generation++;
        freeTextures_.push_back(handle.id);
    }
}

void GpuDevice::DestroyPipeline(Handle handle) noexcept {
    if (!handle.Valid() || handle.id >= pipelines_.size()) return;
    auto& p = pipelines_[handle.id];
    if (p.generation == handle.generation) {
        if (p.pso) { EnqueueObjectRelease(p.pso); p.pso = nullptr; }
        if (p.rootSignature) { EnqueueObjectRelease(p.rootSignature); p.rootSignature = nullptr; }
        p.generation++;
        freePipelines_.push_back(handle.id);
    }
}

DescriptorHandle GpuDevice::AllocateRtv() noexcept {
    if (!rtvHeap_) return DescriptorHandle{};
    u32 idx = 0;
    if (!freeRtv_.empty()) {
        idx = freeRtv_.back();
        freeRtv_.pop_back();
    } else {
        if (rtvCursor_ >= MAX_RTV_DESCRIPTORS) return DescriptorHandle{};
        idx = rtvCursor_++;
    }
    if (idx < rtvInUse_.size()) rtvInUse_[idx] = 1u;
    u64 cpu = rtvHeap_->GetCPUDescriptorHandleForHeapStart().ptr + static_cast<u64>(idx) * rtvDescSize_;
    return DescriptorHandle{ cpu, 0, idx };
}

void GpuDevice::FreeRtv(u64 cpuPtr) noexcept {
    if (!rtvHeap_ || rtvDescSize_ == 0 || cpuPtr == 0) return;
    u64 start = rtvHeap_->GetCPUDescriptorHandleForHeapStart().ptr;
    if (cpuPtr < start) return;
    u32 idx = static_cast<u32>((cpuPtr - start) / rtvDescSize_);
    if (idx < rtvCursor_ && idx < rtvInUse_.size() && rtvInUse_[idx] == 1u) {
        rtvInUse_[idx] = 2u; // Marked pending-free to prevent double-free
        pendingRtvFrees_.push_back(PendingDescriptorFree{ idx, fenceValue_ + 1ull });
    }
}

DescriptorHandle GpuDevice::AllocateDsv() noexcept {
    if (!dsvHeap_) return DescriptorHandle{};
    u32 idx = 0;
    if (!freeDsv_.empty()) {
        idx = freeDsv_.back();
        freeDsv_.pop_back();
    } else {
        if (dsvCursor_ >= MAX_DSV_DESCRIPTORS) return DescriptorHandle{};
        idx = dsvCursor_++;
    }
    if (idx < dsvInUse_.size()) dsvInUse_[idx] = 1u;
    u64 cpu = dsvHeap_->GetCPUDescriptorHandleForHeapStart().ptr + static_cast<u64>(idx) * dsvDescSize_;
    return DescriptorHandle{ cpu, 0, idx };
}

void GpuDevice::FreeDsv(u64 cpuPtr) noexcept {
    if (!dsvHeap_ || dsvDescSize_ == 0 || cpuPtr == 0) return;
    u64 start = dsvHeap_->GetCPUDescriptorHandleForHeapStart().ptr;
    if (cpuPtr < start) return;
    u32 idx = static_cast<u32>((cpuPtr - start) / dsvDescSize_);
    if (idx < dsvCursor_ && idx < dsvInUse_.size() && dsvInUse_[idx] == 1u) {
        dsvInUse_[idx] = 2u;
        pendingDsvFrees_.push_back(PendingDescriptorFree{ idx, fenceValue_ + 1ull });
    }
}

DescriptorHandle GpuDevice::AllocateCbvSrvUav() noexcept {
    if (!cbvSrvUavHeap_) return DescriptorHandle{};
    u32 idx = 0;
    if (!freeCbvSrvUav_.empty()) {
        idx = freeCbvSrvUav_.back();
        freeCbvSrvUav_.pop_back();
    } else {
        if (cbvSrvUavCursor_ >= MAX_CBV_SRV_UAV) return DescriptorHandle{};
        idx = cbvSrvUavCursor_++;
    }
    if (idx < cbvSrvUavInUse_.size()) cbvSrvUavInUse_[idx] = 1u;
    u64 cpu = cbvSrvUavHeap_->GetCPUDescriptorHandleForHeapStart().ptr + static_cast<u64>(idx) * cbvSrvUavDescSize_;
    u64 gpu = cbvSrvUavHeap_->GetGPUDescriptorHandleForHeapStart().ptr + static_cast<u64>(idx) * cbvSrvUavDescSize_;
    return DescriptorHandle{ cpu, gpu, idx };
}

void GpuDevice::FreeCbvSrvUav(u64 cpuPtr) noexcept {
    if (!cbvSrvUavHeap_ || cbvSrvUavDescSize_ == 0 || cpuPtr == 0) return;
    u64 start = cbvSrvUavHeap_->GetCPUDescriptorHandleForHeapStart().ptr;
    if (cpuPtr < start) return;
    u32 idx = static_cast<u32>((cpuPtr - start) / cbvSrvUavDescSize_);
    if (idx > 0 && idx < cbvSrvUavCursor_ && idx < cbvSrvUavInUse_.size() && cbvSrvUavInUse_[idx] == 1u) {
        cbvSrvUavInUse_[idx] = 2u; // Marked pending-free to prevent double-free
        pendingCbvSrvUavFrees_.push_back(PendingDescriptorFree{ idx, fenceValue_ + 1ull });
    }
}

DescriptorHandle GpuDevice::AllocateSampler() noexcept {
    if (!samplerHeap_ || samplerCursor_ >= MAX_SAMPLERS) return DescriptorHandle{};
    u32 idx = samplerCursor_++;
    u64 cpu = samplerHeap_->GetCPUDescriptorHandleForHeapStart().ptr + static_cast<u64>(idx) * samplerDescSize_;
    u64 gpu = samplerHeap_->GetGPUDescriptorHandleForHeapStart().ptr + static_cast<u64>(idx) * samplerDescSize_;
    return DescriptorHandle{ cpu, gpu, idx };
}

void GpuDevice::WaitForFenceValue(u64 value) noexcept {
    if (!fence_ || !fenceEvent_ || value == 0) return;
    if (fence_->GetCompletedValue() < value) {
        fence_->SetEventOnCompletion(value, static_cast<HANDLE>(fenceEvent_));
        WaitForSingleObject(static_cast<HANDLE>(fenceEvent_), INFINITE);
    }
}

void GpuDevice::WaitForGPU() noexcept {
    if (!commandQueue_ || !fence_) return;
    const u64 signalVal = ++fenceValue_;
    if (SUCCEEDED(commandQueue_->Signal(fence_, signalVal))) {
        WaitForFenceValue(signalVal);
        DrainDeferredDeletions(signalVal);
    }
}

void GpuDevice::BeginFrame() noexcept {
    if (!commandList_) return;
    WaitForFenceValue(frameFenceValues_[currentFrame_]);
    if (fence_) {
        DrainDeferredDeletions(fence_->GetCompletedValue());
    }
    commandAllocators_[currentFrame_]->Reset();
    commandList_->Reset(commandAllocators_[currentFrame_], nullptr);
}

void GpuDevice::EndFrame() noexcept {
    if (!commandList_ || !commandQueue_ || !fence_) return;
    commandList_->Close();
    ID3D12CommandList* lists[] = { commandList_ };
    commandQueue_->ExecuteCommandLists(1, lists);

    const u64 signalVal = ++fenceValue_;
    commandQueue_->Signal(fence_, signalVal);
    frameFenceValues_[currentFrame_] = signalVal;
    currentFrame_ = (currentFrame_ + 1) % FRAME_COUNT;
}

} // namespace StrataEngine::RHI
