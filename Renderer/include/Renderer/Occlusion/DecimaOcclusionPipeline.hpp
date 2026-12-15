#pragma once

#include "Core/Types.hpp"
#include "RHI/Device.hpp"
#include "RHI/Resources.hpp"
#include "RHI/ShaderCompiler.hpp"
#include "Renderer/Occlusion/DecimaDataTypes.hpp"
#include "Renderer/Occlusion/DecimaShaders.hpp"

#include <d3d12.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace StrataEngine::Renderer {

class DecimaOcclusionPipeline {
public:
    static constexpr u32 kMaxInstances = 4096u;

    ~DecimaOcclusionPipeline() { Shutdown(); }

    bool IsInitialized() const noexcept { return initialized_; }
    u32  GetHiZWidth() const noexcept   { return hiZWidth_; }
    u32  GetHiZHeight() const noexcept  { return hiZHeight_; }
    u32  GetMipCount() const noexcept   { return mipCount_; }
    RHI::DescriptorHandle GetHiZSrv() const noexcept { return hiZFullSrv_; }
    ID3D12CommandSignature* GetDrawIndirectSignature() const noexcept { return drawIndirectSig_; }
    RHI::Handle GetIndirectArgsBuffer() const noexcept { return indirectArgsUavBuf_; }

    bool Initialize(u32 sceneWidth, u32 sceneHeight) {
        if (initialized_) return true;
        if (!CreateComputePipelines()) return false;
        if (!CreateStaticBuffers()) return false;
        if (!CreateHiZResources(sceneWidth, sceneHeight, true)) return false;
        initialized_ = true;
        return true;
    }

    bool Resize(u32 sceneWidth, u32 sceneHeight) {
        if (!initialized_) return false;
        const u32 targetW = std::max(16u, sceneWidth / 2u);
        const u32 targetH = std::max(16u, sceneHeight / 2u);
        if (targetW == hiZWidth_ && targetH == hiZHeight_) return true;

        RHI::GpuDevice::Get().WaitForGPU();
        DestroyHiZTextureOnly();
        return CreateHiZResources(sceneWidth, sceneHeight, false);
    }

    void Shutdown() noexcept {
        if (!initialized_) return;
        auto& gpu = RHI::GpuDevice::Get();
        gpu.WaitForGPU();

        DestroyHiZTextureOnly();
        if (hiZFullSrv_.Valid()) { gpu.FreeCbvSrvUav(hiZFullSrv_.cpuPtr); hiZFullSrv_ = {}; }
        for (u32 m = 0; m < kDecimaMaxHiZMips; ++m) {
            if (hiZMipSrv_[m].Valid()) { gpu.FreeCbvSrvUav(hiZMipSrv_[m].cpuPtr); hiZMipSrv_[m] = {}; }
            if (hiZMipUav_[m].Valid()) { gpu.FreeCbvSrvUav(hiZMipUav_[m].cpuPtr); hiZMipUav_[m] = {}; }
        }

        if (instanceUploadBuf_.Valid()) {
            if (instanceMapped_) { gpu.UnmapBuffer(instanceUploadBuf_); instanceMapped_ = nullptr; }
            gpu.DestroyBuffer(instanceUploadBuf_);
            instanceUploadBuf_ = {};
        }
        if (hiZCbBuf_.Valid()) {
            if (hiZCbMapped_) { gpu.UnmapBuffer(hiZCbBuf_); hiZCbMapped_ = nullptr; }
            gpu.DestroyBuffer(hiZCbBuf_);
            hiZCbBuf_ = {};
        }
        if (cullCbBuf_.Valid()) {
            if (cullCbMapped_) { gpu.UnmapBuffer(cullCbBuf_); cullCbMapped_ = nullptr; }
            gpu.DestroyBuffer(cullCbBuf_);
            cullCbBuf_ = {};
        }
        if (visibilityUavBuf_.Valid())   { gpu.DestroyBuffer(visibilityUavBuf_);   visibilityUavBuf_ = {}; }
        if (statsUavBuf_.Valid())        { gpu.DestroyBuffer(statsUavBuf_);        statsUavBuf_ = {}; }
        if (indirectArgsUavBuf_.Valid()) { gpu.DestroyBuffer(indirectArgsUavBuf_); indirectArgsUavBuf_ = {}; }

        if (drawIndirectSig_) { drawIndirectSig_->Release(); drawIndirectSig_ = nullptr; }
        if (hiZPso_)          { hiZPso_->Release();          hiZPso_ = nullptr; }
        if (hiZRoot_)   { hiZRoot_->Release();   hiZRoot_ = nullptr; }
        if (cullPso_)   { cullPso_->Release();   cullPso_ = nullptr; }
        if (cullRoot_)  { cullRoot_->Release();  cullRoot_ = nullptr; }

        initialized_ = false;
    }

    void BuildHiZPyramid(
        ID3D12GraphicsCommandList* cmd,
        RHI::DescriptorHandle sceneDepthSrv,
        u32 sceneWidth,
        u32 sceneHeight,
        bool reversedZ = true) noexcept
    {
        if (!initialized_ || !cmd || !hiZTex_.Valid() || !sceneDepthSrv.Valid()) return;
        const auto* hiZTex = RHI::GpuDevice::Get().GetTexture(hiZTex_);
        const auto* cbBuf  = RHI::GpuDevice::Get().GetBuffer(hiZCbBuf_);
        if (!hiZTex || !cbBuf || !hiZCbMapped_) return;

        if (isHiZInSrvState_) {
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource   = hiZTex->resource;
            b.Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            b.Transition.StateAfter  = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            cmd->ResourceBarrier(1, &b);
            isHiZInSrvState_ = false;
        }

        cmd->SetComputeRootSignature(hiZRoot_);
        cmd->SetPipelineState(hiZPso_);

        const u32 frameSlot = RHI::GpuDevice::Get().GetCurrentFrameIndex() % RHI::GpuDevice::FRAME_COUNT;
        const u64 hiZFrameOffset = static_cast<u64>(frameSlot) * static_cast<u64>(kDecimaMaxHiZMips) * 256ull;

        u32 srcW = sceneWidth;
        u32 srcH = sceneHeight;
        for (u32 m = 0; m < mipCount_; ++m) {
            const u32 dstW = std::max(hiZWidth_  >> m, 1u);
            const u32 dstH = std::max(hiZHeight_ >> m, 1u);

            DecimaHiZCB cb{};
            cb.srcWidth  = srcW;
            cb.srcHeight = srcH;
            cb.dstWidth  = dstW;
            cb.dstHeight = dstH;
            cb.reversedZ = reversedZ ? 1u : 0u;

            const u64 cbOffset = hiZFrameOffset + static_cast<u64>(m) * 256ull;
            std::memcpy(hiZCbMapped_ + cbOffset, &cb, sizeof(DecimaHiZCB));

            if (m > 0) {
                D3D12_RESOURCE_BARRIER toSrv{};
                toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toSrv.Transition.pResource   = hiZTex->resource;
                toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                toSrv.Transition.StateAfter  = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                toSrv.Transition.Subresource = m - 1u;
                cmd->ResourceBarrier(1, &toSrv);
            }

            const RHI::DescriptorHandle srcSrv = (m == 0) ? sceneDepthSrv : hiZMipSrv_[m - 1u];
            cmd->SetComputeRootConstantBufferView(0, cbBuf->resource->GetGPUVirtualAddress() + cbOffset);
            cmd->SetComputeRootDescriptorTable(1, D3D12_GPU_DESCRIPTOR_HANDLE{ srcSrv.gpuPtr });
            cmd->SetComputeRootDescriptorTable(2, D3D12_GPU_DESCRIPTOR_HANDLE{ hiZMipUav_[m].gpuPtr });
            cmd->Dispatch((dstW + 7u) / 8u, (dstH + 7u) / 8u, 1u);

            srcW = dstW;
            srcH = dstH;
        }

        D3D12_RESOURCE_BARRIER finalB{};
        finalB.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        finalB.Transition.pResource   = hiZTex->resource;
        finalB.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        finalB.Transition.StateAfter  = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        finalB.Transition.Subresource = mipCount_ - 1u;
        cmd->ResourceBarrier(1, &finalB);

        if (mipCount_ > 1u) {
            D3D12_RESOURCE_BARRIER prevToAll[kDecimaMaxHiZMips]{};
            const u32 countPrev = mipCount_ - 1u;
            for (u32 m = 0; m < countPrev; ++m) {
                prevToAll[m].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                prevToAll[m].Transition.pResource   = hiZTex->resource;
                prevToAll[m].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                prevToAll[m].Transition.StateAfter  = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                prevToAll[m].Transition.Subresource = m;
            }
            cmd->ResourceBarrier(countPrev, prevToAll);
        }
        isHiZInSrvState_ = true;
    }

    void DispatchCullPass(
        ID3D12GraphicsCommandList* cmd,
        const Mat4& viewProj,
        const std::vector<DecimaQueryInstance>& instances,
        u32 passIndex,
        bool reversedZ = true) noexcept
    {
        if (!initialized_ || !cmd || instances.empty() || !isHiZInSrvState_) return;
        const u32 count = std::min(static_cast<u32>(instances.size()), kMaxInstances);

        const auto* instBuf = RHI::GpuDevice::Get().GetBuffer(instanceUploadBuf_);
        const auto* visBuf  = RHI::GpuDevice::Get().GetBuffer(visibilityUavBuf_);
        const auto* statBuf = RHI::GpuDevice::Get().GetBuffer(statsUavBuf_);
        const auto* cbBuf   = RHI::GpuDevice::Get().GetBuffer(cullCbBuf_);
        if (!instBuf || !visBuf || !statBuf || !cbBuf || !instanceMapped_ || !cullCbMapped_) return;

        const u32 frameSlot = RHI::GpuDevice::Get().GetCurrentFrameIndex() % RHI::GpuDevice::FRAME_COUNT;
        const u64 instFrameByteOffset = static_cast<u64>(frameSlot) * sizeof(DecimaQueryInstance) * kMaxInstances;

        if (passIndex == 0u) {
            std::memcpy(instanceMapped_ + instFrameByteOffset, instances.data(), sizeof(DecimaQueryInstance) * count);
        }

        DecimaCullCB cb{};
        std::memcpy(cb.viewProj, viewProj.m, sizeof(cb.viewProj));
        cb.hiZWidth      = hiZWidth_;
        cb.hiZHeight     = hiZHeight_;
        cb.hiZMipCount   = mipCount_;
        cb.instanceCount = count;
        cb.passIndex     = passIndex;
        cb.reversedZ     = reversedZ ? 1u : 0u;

        const u64 cbOffset = (static_cast<u64>(frameSlot) * 2ull + static_cast<u64>(passIndex & 1u)) * 256ull;
        std::memcpy(cullCbMapped_ + cbOffset, &cb, sizeof(DecimaCullCB));

        cmd->SetComputeRootSignature(cullRoot_);
        cmd->SetPipelineState(cullPso_);
        cmd->SetComputeRootConstantBufferView(0, cbBuf->resource->GetGPUVirtualAddress() + cbOffset);
        cmd->SetComputeRootShaderResourceView(1, instBuf->resource->GetGPUVirtualAddress() + instFrameByteOffset);
        cmd->SetComputeRootDescriptorTable(2, D3D12_GPU_DESCRIPTOR_HANDLE{ hiZFullSrv_.gpuPtr });
        cmd->SetComputeRootUnorderedAccessView(3, visBuf->resource->GetGPUVirtualAddress());
        cmd->SetComputeRootUnorderedAccessView(4, statBuf->resource->GetGPUVirtualAddress());
        cmd->Dispatch((count + 63u) / 64u, 1u, 1u);

        D3D12_RESOURCE_BARRIER uavB[2]{};
        uavB[0].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        uavB[0].UAV.pResource = visBuf->resource;
        uavB[1].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        uavB[1].UAV.pResource = statBuf->resource;
        cmd->ResourceBarrier(2, uavB);
    }

private:
    bool CreateComputePipelines() {
        auto* d3d = RHI::GpuDevice::Get().GetDevice();
        if (!d3d) return false;

        auto& compiler = RHI::ShaderCompiler::Get();
        RHI::ShaderCompileDesc hiZDesc{};
        hiZDesc.sourceCode = DecimaShaders::kDecimaHiZDownsampleCS;
        hiZDesc.sourceName = "DecimaHiZDownsample.hlsl";
        hiZDesc.entryPoint = "CSMain";
        hiZDesc.stage      = RHI::ShaderStage::Compute;
        const auto hiZRes = compiler.CompileFromSource(hiZDesc);
        if (!hiZRes.Valid()) return false;

        RHI::ShaderCompileDesc cullDesc{};
        cullDesc.sourceCode = DecimaShaders::kDecimaTwoPassCullCS;
        cullDesc.sourceName = "DecimaTwoPassCull.hlsl";
        cullDesc.entryPoint = "CSMain";
        cullDesc.stage      = RHI::ShaderStage::Compute;
        const auto cullRes = compiler.CompileFromSource(cullDesc);
        if (!cullRes.Valid()) return false;

        ID3DBlob* rsBlob  = nullptr;
        ID3DBlob* errBlob = nullptr;

        D3D12_DESCRIPTOR_RANGE srvRange{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 };
        D3D12_DESCRIPTOR_RANGE uavRange{ D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0 };
        D3D12_ROOT_PARAMETER hiZParams[3]{};
        hiZParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        hiZParams[0].Descriptor    = { 0, 0 };
        hiZParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        hiZParams[1].DescriptorTable = { 1, &srvRange };
        hiZParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        hiZParams[2].DescriptorTable = { 1, &uavRange };

        D3D12_ROOT_SIGNATURE_DESC hiZRsDesc{ 3, hiZParams, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
        if (FAILED(D3D12SerializeRootSignature(&hiZRsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &errBlob)) ||
            FAILED(d3d->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(), IID_PPV_ARGS(&hiZRoot_)))) {
            if (rsBlob) rsBlob->Release();
            if (errBlob) errBlob->Release();
            return false;
        }
        rsBlob->Release();

        D3D12_COMPUTE_PIPELINE_STATE_DESC hiZPsoDesc{};
        hiZPsoDesc.pRootSignature = hiZRoot_;
        hiZPsoDesc.CS = { hiZRes.Data(), hiZRes.Size() };
        const bool okHiZ = SUCCEEDED(d3d->CreateComputePipelineState(&hiZPsoDesc, IID_PPV_ARGS(&hiZPso_)));

        D3D12_DESCRIPTOR_RANGE hiZRange{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, 0 };
        D3D12_ROOT_PARAMETER cullParams[5]{};
        cullParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        cullParams[0].Descriptor    = { 0, 0 };
        cullParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        cullParams[1].Descriptor    = { 0, 0 };
        cullParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        cullParams[2].DescriptorTable = { 1, &hiZRange };
        cullParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        cullParams[3].Descriptor    = { 0, 0 };
        cullParams[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        cullParams[4].Descriptor    = { 1, 0 };

        D3D12_ROOT_SIGNATURE_DESC cullRsDesc{ 5, cullParams, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
        if (FAILED(D3D12SerializeRootSignature(&cullRsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &errBlob)) ||
            FAILED(d3d->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(), IID_PPV_ARGS(&cullRoot_)))) {
            if (rsBlob) rsBlob->Release();
            if (errBlob) errBlob->Release();
            return false;
        }
        rsBlob->Release();

        D3D12_COMPUTE_PIPELINE_STATE_DESC cullPsoDesc{};
        cullPsoDesc.pRootSignature = cullRoot_;
        cullPsoDesc.CS = { cullRes.Data(), cullRes.Size() };
        const bool okCull = SUCCEEDED(d3d->CreateComputePipelineState(&cullPsoDesc, IID_PPV_ARGS(&cullPso_)));

        D3D12_INDIRECT_ARGUMENT_DESC argDesc{};
        argDesc.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
        D3D12_COMMAND_SIGNATURE_DESC sigDesc{};
        sigDesc.ByteStride       = sizeof(D3D12_DRAW_INDEXED_ARGUMENTS);
        sigDesc.NumArgumentDescs = 1;
        sigDesc.pArgumentDescs   = &argDesc;
        d3d->CreateCommandSignature(&sigDesc, nullptr, IID_PPV_ARGS(&drawIndirectSig_));

        return okHiZ && okCull;
    }

    bool CreateStaticBuffers() {
        auto& gpu = RHI::GpuDevice::Get();
        const u64 fc = static_cast<u64>(RHI::GpuDevice::FRAME_COUNT);
        instanceUploadBuf_ = gpu.CreateBuffer({ sizeof(DecimaQueryInstance) * kMaxInstances * fc, sizeof(DecimaQueryInstance), RHI::BufferUsage::Storage, RHI::CpuAccess::Write });
        visibilityUavBuf_   = gpu.CreateBuffer({ sizeof(u32) * kMaxInstances, sizeof(u32), RHI::BufferUsage::Storage, RHI::CpuAccess::None });
        statsUavBuf_        = gpu.CreateBuffer({ 64, 4, RHI::BufferUsage::Storage, RHI::CpuAccess::None });
        indirectArgsUavBuf_ = gpu.CreateBuffer({ sizeof(D3D12_DRAW_INDEXED_ARGUMENTS) * kMaxInstances, sizeof(D3D12_DRAW_INDEXED_ARGUMENTS), RHI::BufferUsage::Storage, RHI::CpuAccess::None });
        hiZCbBuf_          = gpu.CreateBuffer({ 256ull * kDecimaMaxHiZMips * fc, 256, RHI::BufferUsage::Constant, RHI::CpuAccess::Write });
        cullCbBuf_         = gpu.CreateBuffer({ 256ull * 2ull * fc, 256, RHI::BufferUsage::Constant, RHI::CpuAccess::Write });

        if (!instanceUploadBuf_.Valid() || !visibilityUavBuf_.Valid() || !statsUavBuf_.Valid() ||
            !hiZCbBuf_.Valid() || !cullCbBuf_.Valid()) {
            return false;
        }
        instanceMapped_ = static_cast<u8*>(gpu.MapBuffer(instanceUploadBuf_));
        hiZCbMapped_    = static_cast<u8*>(gpu.MapBuffer(hiZCbBuf_));
        cullCbMapped_   = static_cast<u8*>(gpu.MapBuffer(cullCbBuf_));
        return instanceMapped_ && hiZCbMapped_ && cullCbMapped_;
    }

    void DestroyHiZTextureOnly() noexcept {
        if (hiZTex_.Valid()) {
            RHI::GpuDevice::Get().DestroyTexture(hiZTex_);
            hiZTex_ = {};
        }
        isHiZInSrvState_ = false;
    }

    bool CreateHiZResources(u32 sceneWidth, u32 sceneHeight, bool allocDescriptors) {
        auto& gpu = RHI::GpuDevice::Get();
        auto* d3d = gpu.GetDevice();
        if (!d3d) return false;

        hiZWidth_  = std::max(16u, sceneWidth / 2u);
        hiZHeight_ = std::max(16u, sceneHeight / 2u);
        mipCount_  = std::clamp(static_cast<u32>(std::floor(std::log2(static_cast<f32>(std::max(hiZWidth_, hiZHeight_))))) + 1u, 1u, kDecimaMaxHiZMips);

        RHI::TextureDesc desc{};
        desc.width     = hiZWidth_;
        desc.height    = hiZHeight_;
        desc.mipLevels = static_cast<u16>(mipCount_);
        desc.format    = static_cast<RHI::TextureFormat>(DXGI_FORMAT_R32_FLOAT);
        desc.usage     = RHI::TextureUsage::UnorderedAccess;
        hiZTex_ = gpu.CreateTexture(desc);
        if (!hiZTex_.Valid()) return false;

        if (allocDescriptors) {
            hiZFullSrv_ = gpu.AllocateCbvSrvUav();
            for (u32 m = 0; m < kDecimaMaxHiZMips; ++m) {
                hiZMipSrv_[m] = gpu.AllocateCbvSrvUav();
                hiZMipUav_[m] = gpu.AllocateCbvSrvUav();
            }
        }

        const auto* tex = gpu.GetTexture(hiZTex_);
        D3D12_SHADER_RESOURCE_VIEW_DESC fullSrv{};
        fullSrv.Format = DXGI_FORMAT_R32_FLOAT;
        fullSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        fullSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        fullSrv.Texture2D.MipLevels = mipCount_;
        d3d->CreateShaderResourceView(tex->resource, &fullSrv, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(hiZFullSrv_.cpuPtr) });

        for (u32 m = 0; m < mipCount_; ++m) {
            D3D12_SHADER_RESOURCE_VIEW_DESC mSrv = fullSrv;
            mSrv.Texture2D.MostDetailedMip = m;
            mSrv.Texture2D.MipLevels = 1;
            d3d->CreateShaderResourceView(tex->resource, &mSrv, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(hiZMipSrv_[m].cpuPtr) });

            D3D12_UNORDERED_ACCESS_VIEW_DESC mUav{};
            mUav.Format = DXGI_FORMAT_R32_FLOAT;
            mUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            mUav.Texture2D.MipSlice = m;
            d3d->CreateUnorderedAccessView(tex->resource, nullptr, &mUav, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(hiZMipUav_[m].cpuPtr) });
        }

        isHiZInSrvState_ = false;
        return true;
    }

    bool initialized_ = false;
    bool isHiZInSrvState_ = false;
    u32  hiZWidth_ = 0;
    u32  hiZHeight_ = 0;
    u32  mipCount_ = 1;

    ID3D12RootSignature* hiZRoot_  = nullptr;
    ID3D12PipelineState* hiZPso_   = nullptr;
    ID3D12RootSignature*    cullRoot_        = nullptr;
    ID3D12PipelineState*    cullPso_         = nullptr;
    ID3D12CommandSignature* drawIndirectSig_ = nullptr;

    RHI::Handle hiZTex_;
    RHI::DescriptorHandle hiZFullSrv_;
    RHI::DescriptorHandle hiZMipSrv_[kDecimaMaxHiZMips]{};
    RHI::DescriptorHandle hiZMipUav_[kDecimaMaxHiZMips]{};

    RHI::Handle instanceUploadBuf_;
    u8*         instanceMapped_ = nullptr;
    RHI::Handle visibilityUavBuf_;
    RHI::Handle statsUavBuf_;
    RHI::Handle indirectArgsUavBuf_;
    RHI::Handle hiZCbBuf_;
    u8*         hiZCbMapped_ = nullptr;
    RHI::Handle cullCbBuf_;
    u8*         cullCbMapped_ = nullptr;
};

} // namespace StrataEngine::Renderer
