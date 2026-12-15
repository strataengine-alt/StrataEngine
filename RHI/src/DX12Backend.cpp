#include "RHI/DX12Backend.hpp"
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>

namespace StrataEngine::RHI {

namespace {

D3D12_RESOURCE_STATES ToD3D12State(ResourceState s) noexcept {
    switch (s) {
        case ResourceState::VertexBuffer:
        case ResourceState::ConstantBuffer:  return D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
        case ResourceState::IndexBuffer:     return D3D12_RESOURCE_STATE_INDEX_BUFFER;
        case ResourceState::ShaderResource:  return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        case ResourceState::UnorderedAccess: return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        case ResourceState::RenderTarget:    return D3D12_RESOURCE_STATE_RENDER_TARGET;
        case ResourceState::DepthWrite:      return D3D12_RESOURCE_STATE_DEPTH_WRITE;
        case ResourceState::DepthRead:       return D3D12_RESOURCE_STATE_DEPTH_READ;
        case ResourceState::CopySource:      return D3D12_RESOURCE_STATE_COPY_SOURCE;
        case ResourceState::CopyDest:        return D3D12_RESOURCE_STATE_COPY_DEST;
        case ResourceState::Present:         return D3D12_RESOURCE_STATE_PRESENT;
        case ResourceState::Common:
        default:                             return D3D12_RESOURCE_STATE_COMMON;
    }
}

std::string WideToUtf8(const wchar_t* w) {
    if (!w || w[0] == L'\0') return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), len - 1, nullptr, nullptr);
    return out;
}

} // namespace

void DX12RHICommandList::SetViewport(const ViewportRect& vp) noexcept {
    if (auto* cmd = GpuDevice::Get().GetCommandList()) {
        D3D12_VIEWPORT dv{ vp.x, vp.y, vp.width, vp.height, vp.minDepth, vp.maxDepth };
        cmd->RSSetViewports(1, &dv);
    }
}

void DX12RHICommandList::SetScissor(const ScissorRect& rect) noexcept {
    if (auto* cmd = GpuDevice::Get().GetCommandList()) {
        D3D12_RECT r{ rect.left, rect.top, rect.right, rect.bottom };
        cmd->RSSetScissorRects(1, &r);
    }
}

void DX12RHICommandList::BindGraphicsPipeline(Handle pipeline) noexcept {
    auto& gpu = GpuDevice::Get();
    auto* cmd = gpu.GetCommandList();
    const auto* p = gpu.GetPipeline(pipeline);
    if (cmd && p && p->pso && p->rootSignature) {
        cmd->SetGraphicsRootSignature(p->rootSignature);
        cmd->SetPipelineState(p->pso);
    }
}

void DX12RHICommandList::BindComputePipeline(Handle pipeline) noexcept {
    auto& gpu = GpuDevice::Get();
    auto* cmd = gpu.GetCommandList();
    const auto* p = gpu.GetPipeline(pipeline);
    if (cmd && p && p->pso && p->rootSignature) {
        cmd->SetComputeRootSignature(p->rootSignature);
        cmd->SetPipelineState(p->pso);
    }
}

void DX12RHICommandList::BindVertexBuffer(Handle buffer, u32 slot) noexcept {
    auto& gpu = GpuDevice::Get();
    auto* cmd = gpu.GetCommandList();
    const auto* b = gpu.GetBuffer(buffer);
    if (cmd && b && b->resource) {
        D3D12_VERTEX_BUFFER_VIEW vbv{ b->resource->GetGPUVirtualAddress(), static_cast<UINT>(b->size), b->stride };
        cmd->IASetVertexBuffers(slot, 1, &vbv);
    }
}

void DX12RHICommandList::BindIndexBuffer(Handle buffer) noexcept {
    auto& gpu = GpuDevice::Get();
    auto* cmd = gpu.GetCommandList();
    const auto* b = gpu.GetBuffer(buffer);
    if (cmd && b && b->resource) {
        D3D12_INDEX_BUFFER_VIEW ibv{ b->resource->GetGPUVirtualAddress(), static_cast<UINT>(b->size), DXGI_FORMAT_R32_UINT };
        cmd->IASetIndexBuffer(&ibv);
    }
}

void DX12RHICommandList::Draw(u32 vertexCount, u32 instanceCount, u32 startVertex, u32 startInstance) noexcept {
    if (auto* cmd = GpuDevice::Get().GetCommandList()) {
        cmd->DrawInstanced(vertexCount, instanceCount, startVertex, startInstance);
    }
}

void DX12RHICommandList::DrawIndexed(u32 indexCount, u32 instanceCount, u32 startIndex, i32 baseVertex, u32 startInstance) noexcept {
    if (auto* cmd = GpuDevice::Get().GetCommandList()) {
        cmd->DrawIndexedInstanced(indexCount, instanceCount, startIndex, baseVertex, startInstance);
    }
}

void DX12RHICommandList::Dispatch(u32 groupX, u32 groupY, u32 groupZ) noexcept {
    if (auto* cmd = GpuDevice::Get().GetCommandList()) {
        cmd->Dispatch(groupX, groupY, groupZ);
    }
}

void DX12RHICommandList::TransitionTexture(Handle texture, ResourceState before, ResourceState after) noexcept {
    if (before == after) return;
    auto& gpu = GpuDevice::Get();
    auto* cmd = gpu.GetCommandList();
    const auto* t = gpu.GetTexture(texture);
    if (cmd && t && t->resource) {
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource   = t->resource;
        b.Transition.StateBefore = ToD3D12State(before);
        b.Transition.StateAfter  = ToD3D12State(after);
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmd->ResourceBarrier(1, &b);
    }
}

void DX12RHICommandList::TransitionBuffer(Handle buffer, ResourceState before, ResourceState after) noexcept {
    if (before == after) return;
    auto& gpu = GpuDevice::Get();
    auto* cmd = gpu.GetCommandList();
    const auto* buf = gpu.GetBuffer(buffer);
    if (cmd && buf && buf->resource) {
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource   = buf->resource;
        b.Transition.StateBefore = ToD3D12State(before);
        b.Transition.StateAfter  = ToD3D12State(after);
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmd->ResourceBarrier(1, &b);
    }
}

void DX12RHICommandList::UavBarrier(Handle resource) noexcept {
    auto& gpu = GpuDevice::Get();
    auto* cmd = gpu.GetCommandList();
    if (!cmd) return;
    ID3D12Resource* res = nullptr;
    if (const auto* b = gpu.GetBuffer(resource)) res = b->resource;
    else if (const auto* t = gpu.GetTexture(resource)) res = t->resource;
    D3D12_RESOURCE_BARRIER ub{};
    ub.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    ub.UAV.pResource = res;
    cmd->ResourceBarrier(1, &ub);
}

bool DX12RHISwapChain::Initialize(void* nativeWindowHandle, u32 width, u32 height, bool vsync) {
    width_ = width;
    height_ = height;
    return swapChain_.Initialize(nativeWindowHandle, width, height, vsync);
}

void DX12RHISwapChain::Shutdown() noexcept { swapChain_.Shutdown(); }

bool DX12RHISwapChain::Resize(u32 width, u32 height) {
    if (!swapChain_.Resize(width, height)) return false;
    width_ = width;
    height_ = height;
    return true;
}

void DX12RHISwapChain::Present() noexcept { swapChain_.Present(); }

bool DX12RHIDevice::Initialize() {
    if (!GpuDevice::Get().Initialize()) return false;
    QueryCapabilities();
    return true;
}

void DX12RHIDevice::Shutdown() noexcept { GpuDevice::Get().Shutdown(); }

Handle DX12RHIDevice::CreateBuffer(const BufferDesc& desc) { return GpuDevice::Get().CreateBuffer(desc); }
Handle DX12RHIDevice::CreateBufferWithData(const BufferDesc& desc, const void* initialData, u64 dataSize) {
    return GpuDevice::Get().CreateBufferWithData(desc, initialData, dataSize);
}
Handle DX12RHIDevice::CreateTexture(const TextureDesc& desc) { return GpuDevice::Get().CreateTexture(desc); }
Handle DX12RHIDevice::CreatePipeline(const PipelineDesc& desc) { return GpuDevice::Get().CreatePipeline(desc); }
Handle DX12RHIDevice::CreateComputePipeline(const ComputePipelineDesc& desc) { return GpuDevice::Get().CreateComputePipeline(desc); }
Handle DX12RHIDevice::CreateSampler(const SamplerDesc& desc) { return GpuDevice::Get().CreateSampler(desc); }

void* DX12RHIDevice::MapBuffer(Handle handle) noexcept { return GpuDevice::Get().MapBuffer(handle); }
void  DX12RHIDevice::UnmapBuffer(Handle handle) noexcept { GpuDevice::Get().UnmapBuffer(handle); }

void DX12RHIDevice::DestroyBuffer(Handle handle) noexcept { GpuDevice::Get().DestroyBuffer(handle); }
void DX12RHIDevice::DestroyTexture(Handle handle) noexcept { GpuDevice::Get().DestroyTexture(handle); }
void DX12RHIDevice::DestroyPipeline(Handle handle) noexcept { GpuDevice::Get().DestroyPipeline(handle); }

void DX12RHIDevice::BeginFrame() noexcept { GpuDevice::Get().BeginFrame(); }
void DX12RHIDevice::EndFrame() noexcept { GpuDevice::Get().EndFrame(); }
void DX12RHIDevice::WaitForGPU() noexcept { GpuDevice::Get().WaitForGPU(); }
u32  DX12RHIDevice::GetCurrentFrameIndex() const noexcept { return GpuDevice::Get().GetCurrentFrameIndex(); }

std::unique_ptr<IRHISwapChain> DX12RHIDevice::CreateSwapChain() {
    return std::make_unique<DX12RHISwapChain>();
}

void DX12RHIDevice::QueryCapabilities() noexcept {
    caps_ = {};
    caps_.backend = GraphicsBackend::DirectX12;
    caps_.supportsDynamicRendering = true;

    ID3D12Device* dev = GpuDevice::Get().GetDevice();
    if (!dev) return;

    // Adapter name via LUID
    const LUID luid = dev->GetAdapterLuid();
    IDXGIFactory4* factory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) && factory) {
        IDXGIAdapter1* adapter = nullptr;
        if (SUCCEEDED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter))) && adapter) {
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc))) {
                caps_.deviceName = WideToUtf8(desc.Description);
            }
            adapter->Release();
        }
        IDXGIFactory5* f5 = nullptr;
        if (SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&f5))) && f5) {
            BOOL tearing = FALSE;
            if (SUCCEEDED(f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing)))) {
                caps_.supportsAllowTearing = (tearing == TRUE);
            }
            f5->Release();
        }
        factory->Release();
    }

    D3D12_FEATURE_DATA_SHADER_MODEL sm{ D3D_SHADER_MODEL_6_6 };
    if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm)))) {
        caps_.supportsBindless = (sm.HighestShaderModel >= D3D_SHADER_MODEL_6_6);
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS5 opt5{};
    if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &opt5, sizeof(opt5)))) {
        caps_.supportsRayQuery = (opt5.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1);
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS7 opt7{};
    if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &opt7, sizeof(opt7)))) {
        caps_.supportsMeshShaders = (opt7.MeshShaderTier >= D3D12_MESH_SHADER_TIER_1);
    }

    caps_.maxMsaaSamples = 8;
}

} // namespace StrataEngine::RHI
