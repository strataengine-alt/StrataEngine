#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "RHI/Device.hpp"
#include "RHI/Resources.hpp"
#include "RHI/ShaderCompiler.hpp"
#include "RHI/TextureLoader.hpp"

#include <d3d12.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace StrataEngine::MaterialGraph {

class MaterialPreviewRenderer {
public:
    static constexpr u32 kPreviewSize = 256u;

    static MaterialPreviewRenderer& Get() noexcept {
        static MaterialPreviewRenderer instance;
        return instance;
    }

    ~MaterialPreviewRenderer() { Shutdown(); }

    void UpdateMaterial(const MaterialComponent& mat) noexcept {
        currentMat_ = mat;
        requestedThisFrame_ = true;
    }

    bool IsReady() const noexcept { return initialized_ && isInSrvState_ && previewSrv_.Valid(); }
    RHI::DescriptorHandle GetSrv() const noexcept { return previewSrv_; }

    int  shapeMode  = 0;    // 0 = Sphere, 1 = Cube
    bool autoRotate = true;
    f32  yawAngle   = 0.4f;

    bool Initialize() {
        if (initialized_) return true;
        auto& gpu = RHI::GpuDevice::Get();
        auto* d3d = gpu.GetDevice();
        if (!d3d) return false;

        RHI::TextureDesc colorDesc{};
        colorDesc.width  = kPreviewSize;
        colorDesc.height = kPreviewSize;
        colorDesc.format = RHI::TextureFormat::RGBA8;
        colorDesc.usage  = RHI::TextureUsage::RenderTarget;
        colorTarget_ = gpu.CreateTexture(colorDesc);

        RHI::TextureDesc depthDesc{};
        depthDesc.width           = kPreviewSize;
        depthDesc.height          = kPreviewSize;
        depthDesc.format          = RHI::TextureFormat::D32F;
        depthDesc.usage           = RHI::TextureUsage::DepthStencil;
        depthDesc.depthClearValue = 0.0f;
        depthTarget_ = gpu.CreateTexture(depthDesc);

        if (!colorTarget_.Valid() || !depthTarget_.Valid()) return false;

        previewRtv_ = gpu.AllocateRtv();
        previewSrv_ = gpu.AllocateCbvSrvUav();
        previewDsv_ = gpu.AllocateDsv();
        if (!previewRtv_.Valid() || !previewSrv_.Valid() || !previewDsv_.Valid()) return false;

        const auto* cTex = gpu.GetTexture(colorTarget_);
        const auto* dTex = gpu.GetTexture(depthTarget_);

        d3d->CreateRenderTargetView(cTex->resource, nullptr, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(previewRtv_.cpuPtr) });

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
        srvDesc.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2D.MipLevels     = 1;
        d3d->CreateShaderResourceView(cTex->resource, &srvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(previewSrv_.cpuPtr) });

        D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format        = DXGI_FORMAT_D32_FLOAT;
        dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        d3d->CreateDepthStencilView(dTex->resource, &dsvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(previewDsv_.cpuPtr) });

        static constexpr const char* kPreviewHLSL = R"(
cbuffer PreviewCB : register(b0) {
    float4x4 gMVP;
    float4x4 gWorld;
    float4   gAlbedoMetallic;
    float4   gEmissiveIntensity;
    float4   gRoughnessAndCam;
};

Texture2D<float4> gAlbedoMap         : register(t6);
Texture2D<float4> gNormalMap         : register(t7);
Texture2D<float4> gRoughnessMetalMap : register(t8);
SamplerState      gLinearWrap        : register(s2);

struct VSIn {
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float2 uv     : TEXCOORD0;
};

struct PSIn {
    float4 pos      : SV_POSITION;
    float3 normal   : NORMAL;
    float3 worldPos : TEXCOORD0;
    float2 uv       : TEXCOORD1;
};

PSIn VSMain(VSIn input) {
    PSIn o;
    float4 wp  = mul(gWorld, float4(input.pos, 1.0f));
    o.pos      = mul(gMVP, float4(input.pos, 1.0f));
    o.normal   = normalize(mul((float3x3)gWorld, input.normal));
    o.worldPos = wp.xyz;
    o.uv       = input.uv;
    return o;
}

float3 SampleStudioEnvPreview(float3 dir, float rough) {
    float3 d = normalize(dir);
    float up = saturate(d.y * 0.5f + 0.5f);
    float3 sky    = lerp(float3(0.45f, 0.52f, 0.62f), float3(0.55f, 0.72f, 0.96f), up);
    float3 ground = lerp(float3(0.22f, 0.23f, 0.25f), float3(0.42f, 0.44f, 0.48f), up);
    float3 base   = lerp(ground, sky, smoothstep(-0.18f, 0.25f, d.y));
    float3 keyDir = normalize(float3(0.60f, 0.78f, 0.48f));
    float  keyDot = saturate(dot(d, keyDir));
    float  keyPow = lerp(96.0f, 5.0f, rough * rough);
    base += float3(1.0f, 0.96f, 0.88f) * pow(keyDot, keyPow) * lerp(2.2f, 0.55f, rough);
    float3 rimDir = normalize(float3(-0.72f, 0.32f, -0.55f));
    float  rimDot = saturate(dot(d, rimDir));
    base += float3(0.58f, 0.74f, 1.0f) * pow(rimDot, lerp(40.0f, 4.0f, rough)) * 0.75f;
    return base;
}

float4 PSMain(PSIn input) : SV_TARGET {
    float3 N = normalize(input.normal);
    float3 V = normalize(gRoughnessAndCam.yzw - input.worldPos);
    float3 R = reflect(-V, N);
    float  NdotV = max(dot(N, V), 0.001f);

    float3 texCol = pow(max(gAlbedoMap.Sample(gLinearWrap, input.uv).rgb, 0.0f), 2.2f);
    float4 mr     = gRoughnessMetalMap.Sample(gLinearWrap, input.uv);

    float3 albedo    = saturate(gAlbedoMetallic.rgb * texCol);
    float  metallic  = saturate(gAlbedoMetallic.w * mr.b);
    float  roughness = clamp(gRoughnessAndCam.x * mr.g, 0.04f, 1.0f);

    float3 L1 = normalize(float3(0.60f, 0.78f, 0.48f));
    float3 L2 = normalize(float3(-0.70f, 0.30f, -0.45f));
    float3 H1 = normalize(V + L1);

    float ndotl1 = saturate(dot(N, L1));
    float ndotl2 = saturate(dot(N, L2));
    float ndoth1 = saturate(dot(N, H1));

    float3 f0      = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);
    float3 F       = f0 + (max(float3(1.0f - roughness, 1.0f - roughness, 1.0f - roughness), f0) - f0) * pow(1.0f - NdotV, 5.0f);
    float  specPow = lerp(180.0f, 6.0f, roughness * roughness);

    // Direct sun + fill
    float3 kD   = (1.0f - F) * (1.0f - metallic);
    float3 diff = kD * albedo * (ndotl1 * float3(1.0f, 0.96f, 0.88f) * 2.1f + ndotl2 * float3(0.55f, 0.68f, 0.90f) * 0.55f);
    float3 spec = f0 * pow(ndoth1, specPow) * ndotl1 * lerp(2.2f, 0.35f, roughness);

    // Analytic Studio IBL (matches Scene Viewport so metallic & dielectric materials read accurately!)
    float3 iblDiff = kD * albedo * SampleStudioEnvPreview(N, 1.0f) * 0.75f;
    float3 iblSpec = F * SampleStudioEnvPreview(R, roughness) * lerp(1.15f, 0.45f, roughness);
    float3 emi     = gEmissiveIntensity.rgb * gEmissiveIntensity.w;

    float3 col = (diff + spec + iblDiff + iblSpec + emi) * 1.15f;
    // Filmic ACES-like tone mapping + sRGB gamma
    col = (col * (2.51f * col + 0.03f)) / (col * (2.43f * col + 0.59f) + 0.14f);
    col = pow(saturate(col), 1.0f / 2.2f);
    return float4(col, 1.0f);
}
)";

        auto& compiler = RHI::ShaderCompiler::Get();
        RHI::ShaderCompileDesc vsDesc{};
        vsDesc.sourceCode = kPreviewHLSL;
        vsDesc.sourceName = "MaterialPreviewVS.hlsl";
        vsDesc.entryPoint = "VSMain";
        vsDesc.stage      = RHI::ShaderStage::Vertex;

        RHI::ShaderCompileDesc psDesc{};
        psDesc.sourceCode = kPreviewHLSL;
        psDesc.sourceName = "MaterialPreviewPS.hlsl";
        psDesc.entryPoint = "PSMain";
        psDesc.stage      = RHI::ShaderStage::Pixel;

        const auto vsRes = compiler.CompileFromSource(vsDesc);
        const auto psRes = compiler.CompileFromSource(psDesc);
        if (!vsRes.Valid() || !psRes.Valid()) return false;

        RHI::PipelineDesc psoDesc{};
        psoDesc.vertexShaderBytecode = vsRes.Data();
        psoDesc.vertexShaderSize     = vsRes.Size();
        psoDesc.pixelShaderBytecode  = psRes.Data();
        psoDesc.pixelShaderSize      = psRes.Size();
        psoDesc.renderTargetFormat   = RHI::TextureFormat::RGBA8;
        psoDesc.depthFormat          = RHI::TextureFormat::D32F;
        psoDesc.depthEnable          = true;
        psoDesc.reversedZ            = true;
        previewPso_ = gpu.CreatePipeline(psoDesc);
        if (!previewPso_.Valid()) return false;

        RHI::BufferDesc cbDesc{ 256ull * 3ull, 256, RHI::BufferUsage::Constant, RHI::CpuAccess::Write };
        cbBuf_ = gpu.CreateBuffer(cbDesc);
        if (!cbBuf_.Valid()) return false;
        cbMapped_ = static_cast<u8*>(gpu.MapBuffer(cbBuf_));
        if (!cbMapped_) return false;

        if (!CreateSphereMesh() || !CreateCubeMesh()) return false;

        initialized_  = true;
        isInSrvState_ = false;
        return true;
    }

    void RenderPreview(ID3D12GraphicsCommandList* cmd) noexcept {
        if (!cmd || !requestedThisFrame_) return;
        requestedThisFrame_ = false;
        if (!initialized_ && !Initialize()) return;

        auto& gpu = RHI::GpuDevice::Get();
        const auto* cTex = gpu.GetTexture(colorTarget_);
        const auto* pipe = gpu.GetPipeline(previewPso_);
        const auto* cb   = gpu.GetBuffer(cbBuf_);
        const auto* vb   = gpu.GetBuffer(shapeMode == 0 ? sphereVB_ : cubeVB_);
        const auto* ib   = gpu.GetBuffer(shapeMode == 0 ? sphereIB_ : cubeIB_);
        const u32 idxCnt = (shapeMode == 0) ? sphereIndexCount_ : cubeIndexCount_;
        if (!cTex || !pipe || !cb || !vb || !ib || !cbMapped_) return;

        if (autoRotate) yawAngle += 0.012f;

        if (isInSrvState_) {
            D3D12_RESOURCE_BARRIER toRt{};
            toRt.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toRt.Transition.pResource   = cTex->resource;
            toRt.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            toRt.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
            toRt.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            cmd->ResourceBarrier(1, &toRt);
            isInSrvState_ = false;
        }

        D3D12_CPU_DESCRIPTOR_HANDLE rtv{ static_cast<SIZE_T>(previewRtv_.cpuPtr) };
        D3D12_CPU_DESCRIPTOR_HANDLE dsv{ static_cast<SIZE_T>(previewDsv_.cpuPtr) };
        const f32 clearCol[4] = { 0.11f, 0.12f, 0.15f, 1.0f };
        cmd->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        cmd->ClearRenderTargetView(rtv, clearCol, 0, nullptr);
        cmd->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr);

        D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<f32>(kPreviewSize), static_cast<f32>(kPreviewSize), 0.0f, 1.0f };
        D3D12_RECT scissor{ 0, 0, static_cast<LONG>(kPreviewSize), static_cast<LONG>(kPreviewSize) };
        cmd->RSSetViewports(1, &vp);
        cmd->RSSetScissorRects(1, &scissor);

        ID3D12DescriptorHeap* heaps[] = { gpu.GetCbvSrvUavHeap() };
        cmd->SetDescriptorHeaps(1, heaps);

        const Vec3 camPos(0.0f, 0.35f, 2.35f);
        const Mat4 view  = Mat4::LookAt(camPos, Vec3::Zero(), Vec3::Up());
        const Mat4 proj  = Mat4::PerspectiveReversedZ(DegToRad(45.0f), 1.0f, 0.1f, 50.0f);
        const Mat4 world = Mat4::RotationY(yawAngle) * Mat4::RotationX(0.20f);
        const Mat4 mvp   = proj * view * world;

        struct PreviewCB {
            f32 mvp[16];
            f32 world[16];
            f32 albedoMetallic[4];
            f32 emissiveIntensity[4];
            f32 roughnessAndCam[4];
        } cbData{};

        std::memcpy(cbData.mvp, mvp.m, sizeof(cbData.mvp));
        std::memcpy(cbData.world, world.m, sizeof(cbData.world));
        cbData.albedoMetallic[0]    = currentMat_.albedo.x;
        cbData.albedoMetallic[1]    = currentMat_.albedo.y;
        cbData.albedoMetallic[2]    = currentMat_.albedo.z;
        cbData.albedoMetallic[3]    = currentMat_.metallic;
        cbData.emissiveIntensity[0] = currentMat_.emissive.x;
        cbData.emissiveIntensity[1] = currentMat_.emissive.y;
        cbData.emissiveIntensity[2] = currentMat_.emissive.z;
        cbData.emissiveIntensity[3] = currentMat_.emissiveIntensity;
        cbData.roughnessAndCam[0]   = currentMat_.roughness;
        cbData.roughnessAndCam[1]   = camPos.x;
        cbData.roughnessAndCam[2]   = camPos.y;
        cbData.roughnessAndCam[3]   = camPos.z;

        const u64 slotOffset = static_cast<u64>(cbSlot_ % 3u) * 256ull;
        cbSlot_++;
        std::memcpy(cbMapped_ + slotOffset, &cbData, sizeof(cbData));

        auto& texLoader = RHI::TextureLoader::Get();
        const auto albSrv = texLoader.GetOrLoadSrv(currentMat_.albedoMapPath, false);
        const auto nrmSrv = texLoader.GetOrLoadSrv(currentMat_.normalMapPath, true);
        const auto mrSrv  = texLoader.GetOrLoadSrv(currentMat_.metallicRoughnessMapPath, false);

        cmd->SetGraphicsRootSignature(pipe->rootSignature);
        cmd->SetPipelineState(pipe->pso);
        cmd->SetGraphicsRootConstantBufferView(0, cb->resource->GetGPUVirtualAddress() + slotOffset);
        cmd->SetGraphicsRootDescriptorTable(7, D3D12_GPU_DESCRIPTOR_HANDLE{ albSrv.gpuPtr });
        cmd->SetGraphicsRootDescriptorTable(8, D3D12_GPU_DESCRIPTOR_HANDLE{ nrmSrv.gpuPtr });
        cmd->SetGraphicsRootDescriptorTable(9, D3D12_GPU_DESCRIPTOR_HANDLE{ mrSrv.gpuPtr });

        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D12_VERTEX_BUFFER_VIEW vbv{ vb->resource->GetGPUVirtualAddress(), static_cast<UINT>(vb->size), vb->stride };
        D3D12_INDEX_BUFFER_VIEW  ibv{ ib->resource->GetGPUVirtualAddress(), static_cast<UINT>(ib->size), DXGI_FORMAT_R32_UINT };
        cmd->IASetVertexBuffers(0, 1, &vbv);
        cmd->IASetIndexBuffer(&ibv);
        cmd->DrawIndexedInstanced(idxCnt, 1, 0, 0, 0);

        D3D12_RESOURCE_BARRIER toSrv{};
        toSrv.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toSrv.Transition.pResource   = cTex->resource;
        toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        toSrv.Transition.StateAfter  = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmd->ResourceBarrier(1, &toSrv);
        isInSrvState_ = true;
    }

    void Shutdown() noexcept {
        if (!initialized_) return;
        auto& gpu = RHI::GpuDevice::Get();
        if (gpu.GetDevice()) gpu.WaitForGPU();

        if (cbBuf_.Valid()) {
            if (cbMapped_) { gpu.UnmapBuffer(cbBuf_); cbMapped_ = nullptr; }
            gpu.DestroyBuffer(cbBuf_); cbBuf_ = {};
        }
        if (sphereVB_.Valid())    { gpu.DestroyBuffer(sphereVB_);          sphereVB_ = {}; }
        if (sphereIB_.Valid())    { gpu.DestroyBuffer(sphereIB_);          sphereIB_ = {}; }
        if (cubeVB_.Valid())      { gpu.DestroyBuffer(cubeVB_);            cubeVB_ = {}; }
        if (cubeIB_.Valid())      { gpu.DestroyBuffer(cubeIB_);            cubeIB_ = {}; }
        if (previewPso_.Valid())  { gpu.DestroyPipeline(previewPso_);      previewPso_ = {}; }
        if (colorTarget_.Valid()) { gpu.DestroyTexture(colorTarget_);      colorTarget_ = {}; }
        if (depthTarget_.Valid()) { gpu.DestroyTexture(depthTarget_);      depthTarget_ = {}; }
        if (previewSrv_.Valid())  { gpu.FreeCbvSrvUav(previewSrv_.cpuPtr); previewSrv_ = {}; }

        initialized_  = false;
        isInSrvState_ = false;
    }

private:
    MaterialPreviewRenderer() = default;

    struct PreviewVertex {
        f32 pos[3];
        f32 normal[3];
        f32 uv[2];
    };

    bool CreateSphereMesh() {
        constexpr u32 stacks = 18;
        constexpr u32 slices = 28;
        constexpr f32 pi     = 3.14159265359f;
        constexpr f32 radius = 0.82f;

        std::vector<PreviewVertex> verts;
        std::vector<u32> indices;

        for (u32 y = 0; y <= stacks; ++y) {
            f32 v = static_cast<f32>(y) / static_cast<f32>(stacks);
            f32 phi = v * pi;
            for (u32 x = 0; x <= slices; ++x) {
                f32 u = static_cast<f32>(x) / static_cast<f32>(slices);
                f32 theta = u * 2.0f * pi;
                f32 nx = std::sin(phi) * std::cos(theta);
                f32 ny = std::cos(phi);
                f32 nz = std::sin(phi) * std::sin(theta);
                verts.push_back({ { nx * radius, ny * radius, nz * radius }, { nx, ny, nz }, { u, v } });
            }
        }

        for (u32 y = 0; y < stacks; ++y) {
            for (u32 x = 0; x < slices; ++x) {
                u32 i0 = y * (slices + 1) + x;
                u32 i1 = i0 + 1;
                u32 i2 = (y + 1) * (slices + 1) + x;
                u32 i3 = i2 + 1;
                indices.push_back(i0); indices.push_back(i2); indices.push_back(i1);
                indices.push_back(i1); indices.push_back(i2); indices.push_back(i3);
            }
        }

        sphereIndexCount_ = static_cast<u32>(indices.size());
        auto& gpu = RHI::GpuDevice::Get();
        sphereVB_ = gpu.CreateBuffer({ verts.size() * sizeof(PreviewVertex), sizeof(PreviewVertex), RHI::BufferUsage::Vertex, RHI::CpuAccess::Write });
        sphereIB_ = gpu.CreateBuffer({ indices.size() * sizeof(u32), sizeof(u32), RHI::BufferUsage::Index, RHI::CpuAccess::Write });
        if (!sphereVB_.Valid() || !sphereIB_.Valid()) return false;

        if (void* p = gpu.MapBuffer(sphereVB_)) { std::memcpy(p, verts.data(), verts.size() * sizeof(PreviewVertex)); gpu.UnmapBuffer(sphereVB_); }
        if (void* p = gpu.MapBuffer(sphereIB_)) { std::memcpy(p, indices.data(), indices.size() * sizeof(u32)); gpu.UnmapBuffer(sphereIB_); }
        return true;
    }

    bool CreateCubeMesh() {
        const PreviewVertex verts[] = {
            { {-0.55f,-0.55f, 0.55f}, { 0, 0, 1}, {0,1} }, { { 0.55f,-0.55f, 0.55f}, { 0, 0, 1}, {1,1} },
            { { 0.55f, 0.55f, 0.55f}, { 0, 0, 1}, {1,0} }, { {-0.55f, 0.55f, 0.55f}, { 0, 0, 1}, {0,0} },
            { { 0.55f,-0.55f,-0.55f}, { 0, 0,-1}, {0,1} }, { {-0.55f,-0.55f,-0.55f}, { 0, 0,-1}, {1,1} },
            { {-0.55f, 0.55f,-0.55f}, { 0, 0,-1}, {1,0} }, { { 0.55f, 0.55f,-0.55f}, { 0, 0,-1}, {0,0} },
            { {-0.55f,-0.55f,-0.55f}, {-1, 0, 0}, {0,1} }, { {-0.55f,-0.55f, 0.55f}, {-1, 0, 0}, {1,1} },
            { {-0.55f, 0.55f, 0.55f}, {-1, 0, 0}, {1,0} }, { {-0.55f, 0.55f,-0.55f}, {-1, 0, 0}, {0,0} },
            { { 0.55f,-0.55f, 0.55f}, { 1, 0, 0}, {0,1} }, { { 0.55f,-0.55f,-0.55f}, { 1, 0, 0}, {1,1} },
            { { 0.55f, 0.55f,-0.55f}, { 1, 0, 0}, {1,0} }, { { 0.55f, 0.55f, 0.55f}, { 1, 0, 0}, {0,0} },
            { {-0.55f, 0.55f, 0.55f}, { 0, 1, 0}, {0,1} }, { { 0.55f, 0.55f, 0.55f}, { 0, 1, 0}, {1,1} },
            { { 0.55f, 0.55f,-0.55f}, { 0, 1, 0}, {1,0} }, { {-0.55f, 0.55f,-0.55f}, { 0, 1, 0}, {0,0} },
            { {-0.55f,-0.55f,-0.55f}, { 0,-1, 0}, {0,1} }, { { 0.55f,-0.55f,-0.55f}, { 0,-1, 0}, {1,1} },
            { { 0.55f,-0.55f, 0.55f}, { 0,-1, 0}, {1,0} }, { {-0.55f,-0.55f, 0.55f}, { 0,-1, 0}, {0,0} },
        };
        const u32 indices[] = {
             0, 1, 2,  0, 2, 3,   4, 5, 6,  4, 6, 7,   8, 9,10,  8,10,11,
            12,13,14, 12,14,15,  16,17,18, 16,18,19,  20,21,22, 20,22,23
        };
        cubeIndexCount_ = 36u;
        auto& gpu = RHI::GpuDevice::Get();
        cubeVB_ = gpu.CreateBuffer({ sizeof(verts), sizeof(PreviewVertex), RHI::BufferUsage::Vertex, RHI::CpuAccess::Write });
        cubeIB_ = gpu.CreateBuffer({ sizeof(indices), sizeof(u32), RHI::BufferUsage::Index, RHI::CpuAccess::Write });
        if (!cubeVB_.Valid() || !cubeIB_.Valid()) return false;
        if (void* p = gpu.MapBuffer(cubeVB_)) { std::memcpy(p, verts, sizeof(verts)); gpu.UnmapBuffer(cubeVB_); }
        if (void* p = gpu.MapBuffer(cubeIB_)) { std::memcpy(p, indices, sizeof(indices)); gpu.UnmapBuffer(cubeIB_); }
        return true;
    }

    bool              initialized_        = false;
    bool              isInSrvState_       = false;
    bool              requestedThisFrame_ = false;
    MaterialComponent currentMat_{};

    RHI::Handle           colorTarget_;
    RHI::Handle           depthTarget_;
    RHI::DescriptorHandle previewRtv_;
    RHI::DescriptorHandle previewSrv_;
    RHI::DescriptorHandle previewDsv_;
    RHI::Handle           previewPso_;
    RHI::Handle           cbBuf_;
    u8*                   cbMapped_ = nullptr;
    u32                   cbSlot_   = 0;

    RHI::Handle sphereVB_;
    RHI::Handle sphereIB_;
    u32         sphereIndexCount_ = 0;
    RHI::Handle cubeVB_;
    RHI::Handle cubeIB_;
    u32         cubeIndexCount_ = 0;
};

} // namespace StrataEngine::MaterialGraph
