#pragma once

#include "Core/ConstructAsset.hpp"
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

namespace StrataEngine::Construct {

class ConstructPreviewRenderer {
public:
    static constexpr u32 kPreviewWidth  = 1024u;
    static constexpr u32 kPreviewHeight = 1024u;
    static constexpr u32 kMaxDraws      = 64u;
    static constexpr u32 kFrameSlots    = 3u;

    static ConstructPreviewRenderer& Get() noexcept {
        static ConstructPreviewRenderer instance;
        return instance;
    }

    ~ConstructPreviewRenderer() { Shutdown(); }

    void UpdateConstruct(const ConstructAsset& asset) noexcept {
        currentAsset_       = asset;
        requestedThisFrame_ = true;
    }

    void SetViewportSize(f32 width, f32 height) noexcept {
        if (width > 1.0f && height > 1.0f) {
            viewportAspect_ = std::clamp(width / height, 0.1f, 10.0f);
        }
    }

    bool IsReady() const noexcept { return initialized_ && isInSrvState_ && previewSrv_.Valid(); }
    RHI::DescriptorHandle GetSrv() const noexcept { return previewSrv_; }

    // Orbital camera controls
    f32  camYaw          = 0.65f;
    f32  camPitch        = 0.38f;
    f32  camDistance     = 4.2f;
    Vec3 camTarget       = Vec3::Zero();
    bool showGrid        = true;
    bool showColliders   = true;
    bool autoRotate      = false;

    void ResetCamera() noexcept {
        camYaw      = 0.65f;
        camPitch    = 0.38f;
        camDistance = 4.2f;
        camTarget   = Vec3::Zero();
    }

    bool Initialize() {
        if (initialized_) return true;
        auto& gpu = RHI::GpuDevice::Get();
        auto* d3d = gpu.GetDevice();
        if (!d3d) return false;

        RHI::TextureDesc colorDesc{};
        colorDesc.width  = kPreviewWidth;
        colorDesc.height = kPreviewHeight;
        colorDesc.format = RHI::TextureFormat::RGBA8;
        colorDesc.usage  = RHI::TextureUsage::RenderTarget;
        colorTarget_ = gpu.CreateTexture(colorDesc);

        RHI::TextureDesc depthDesc{};
        depthDesc.width           = kPreviewWidth;
        depthDesc.height          = kPreviewHeight;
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

        static constexpr const char* kConstructPreviewHLSL = R"(
cbuffer PreviewCB : register(b0) {
    float4x4 gMVP;
    float4x4 gWorld;
    float4   gColorAndMetallic;
    float4   gModeAndRoughness; // x: 0=Lit, 1=Unlit/Wireframe, y: roughness
    float4   gCamPos;
};

struct VSIn {
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float2 uv     : TEXCOORD0;
};

struct PSIn {
    float4 pos      : SV_POSITION;
    float3 normal   : NORMAL;
    float3 worldPos : TEXCOORD0;
};

PSIn VSMain(VSIn input) {
    PSIn o;
    float4 wp  = mul(gWorld, float4(input.pos, 1.0f));
    o.pos      = mul(gMVP, float4(input.pos, 1.0f));
    o.normal   = normalize(mul((float3x3)gWorld, input.normal));
    o.worldPos = wp.xyz;
    return o;
}

float4 PSMain(PSIn input) : SV_TARGET {
    if (gModeAndRoughness.x > 0.5f) {
        return float4(gColorAndMetallic.rgb, 1.0f);
    }

    float3 N = normalize(input.normal);
    float3 V = normalize(gCamPos.xyz - input.worldPos);
    float3 L1 = normalize(float3(0.60f, 0.80f, 0.50f));
    float3 L2 = normalize(float3(-0.65f, 0.30f, -0.55f));
    float3 H1 = normalize(V + L1);

    float ndotl1 = saturate(dot(N, L1));
    float ndotl2 = saturate(dot(N, L2));
    float ndoth1 = saturate(dot(N, H1));
    float fres   = pow(1.0f - saturate(dot(N, V)), 4.0f);

    float3 albedo    = saturate(gColorAndMetallic.rgb);
    float  metallic  = saturate(gColorAndMetallic.w);
    float  roughness = clamp(gModeAndRoughness.y, 0.05f, 1.0f);

    float3 f0      = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);
    float  specPow = lerp(140.0f, 6.0f, roughness);

    float3 diff = albedo * (1.0f - metallic) * (0.18f + ndotl1 * 0.90f + ndotl2 * 0.25f + (0.5f + 0.5f * N.y) * 0.14f);
    float3 spec = f0 * pow(ndoth1, specPow) * ndotl1 * 1.4f + f0 * fres * (1.0f - roughness) * 0.45f;

    float3 col = diff + spec;
    col = col / (col + 1.0f);
    col = pow(max(col, 0.0f), 1.0f / 2.2f);
    return float4(saturate(col), 1.0f);
}
)";

        auto& compiler = RHI::ShaderCompiler::Get();
        RHI::ShaderCompileDesc vsDesc{};
        vsDesc.sourceCode = kConstructPreviewHLSL;
        vsDesc.sourceName = "ConstructPreviewVS.hlsl";
        vsDesc.entryPoint = "VSMain";
        vsDesc.stage      = RHI::ShaderStage::Vertex;

        RHI::ShaderCompileDesc psDesc{};
        psDesc.sourceCode = kConstructPreviewHLSL;
        psDesc.sourceName = "ConstructPreviewPS.hlsl";
        psDesc.entryPoint = "PSMain";
        psDesc.stage      = RHI::ShaderStage::Pixel;

        const auto vsRes = compiler.CompileFromSource(vsDesc);
        const auto psRes = compiler.CompileFromSource(psDesc);
        if (!vsRes.Valid() || !psRes.Valid()) return false;

        RHI::PipelineDesc solidDesc{};
        solidDesc.vertexShaderBytecode = vsRes.Data();
        solidDesc.vertexShaderSize     = vsRes.Size();
        solidDesc.pixelShaderBytecode  = psRes.Data();
        solidDesc.pixelShaderSize      = psRes.Size();
        solidDesc.renderTargetFormat   = RHI::TextureFormat::RGBA8;
        solidDesc.depthFormat          = RHI::TextureFormat::D32F;
        solidDesc.depthEnable          = true;
        solidDesc.reversedZ            = true;
        solidPso_ = gpu.CreatePipeline(solidDesc);

        RHI::PipelineDesc wireDesc = solidDesc;
        wireDesc.wireframe = true;
        wireframePso_ = gpu.CreatePipeline(wireDesc);

        RHI::PipelineDesc lineDesc = solidDesc;
        lineDesc.lineList = true;
        linePso_ = gpu.CreatePipeline(lineDesc);

        if (!solidPso_.Valid() || !wireframePso_.Valid() || !linePso_.Valid()) return false;

        RHI::BufferDesc cbDesc{ 256ull * kMaxDraws * kFrameSlots, 256, RHI::BufferUsage::Constant, RHI::CpuAccess::Write };
        cbBuf_ = gpu.CreateBuffer(cbDesc);
        if (!cbBuf_.Valid()) return false;
        cbMapped_ = static_cast<u8*>(gpu.MapBuffer(cbBuf_));
        if (!cbMapped_) return false;

        if (!CreateCubeMesh() || !CreateSphereMesh() || !CreateGridMesh()) return false;

        initialized_  = true;
        isInSrvState_ = false;
        return true;
    }

    void RenderPreview(ID3D12GraphicsCommandList* cmd) noexcept {
        if (!cmd || !requestedThisFrame_) return;
        requestedThisFrame_ = false;
        if (!initialized_ && !Initialize()) return;

        auto& gpu = RHI::GpuDevice::Get();
        const auto* cTex      = gpu.GetTexture(colorTarget_);
        const auto* solidPipe = gpu.GetPipeline(solidPso_);
        const auto* wirePipe  = gpu.GetPipeline(wireframePso_);
        const auto* linePipe  = gpu.GetPipeline(linePso_);
        const auto* cb        = gpu.GetBuffer(cbBuf_);
        const auto* cubeVB    = gpu.GetBuffer(cubeVB_);
        const auto* cubeIB    = gpu.GetBuffer(cubeIB_);
        const auto* sphereVB  = gpu.GetBuffer(sphereVB_);
        const auto* sphereIB  = gpu.GetBuffer(sphereIB_);
        const auto* gridVB    = gpu.GetBuffer(gridVB_);
        if (!cTex || !solidPipe || !wirePipe || !linePipe || !cb || !cbMapped_ ||
            !cubeVB || !cubeIB || !sphereVB || !sphereIB || !gridVB) return;

        if (autoRotate) camYaw += 0.008f;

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
        const f32 clearCol[4] = { 0.09f, 0.10f, 0.13f, 1.0f };
        cmd->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        cmd->ClearRenderTargetView(rtv, clearCol, 0, nullptr);
        cmd->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr);

        D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<f32>(kPreviewWidth), static_cast<f32>(kPreviewHeight), 0.0f, 1.0f };
        D3D12_RECT scissor{ 0, 0, static_cast<LONG>(kPreviewWidth), static_cast<LONG>(kPreviewHeight) };
        cmd->RSSetViewports(1, &vp);
        cmd->RSSetScissorRects(1, &scissor);

        ID3D12DescriptorHeap* heaps[] = { gpu.GetCbvSrvUavHeap() };
        cmd->SetDescriptorHeaps(1, heaps);

        const f32 dist  = std::clamp(camDistance, 1.2f, 30.0f);
        const f32 pitch = std::clamp(camPitch, -1.45f, 1.45f);
        const Vec3 camPos(
            camTarget.x + dist * std::cos(pitch) * std::sin(camYaw),
            camTarget.y + dist * std::sin(pitch),
            camTarget.z + dist * std::cos(pitch) * std::cos(camYaw)
        );
        const f32 aspect = (viewportAspect_ > 0.05f)
            ? viewportAspect_
            : (static_cast<f32>(kPreviewWidth) / static_cast<f32>(kPreviewHeight));
        const Mat4 view  = Mat4::LookAt(camPos, camTarget, Vec3::Up());
        const Mat4 proj  = Mat4::PerspectiveReversedZ(DegToRad(45.0f), aspect, 0.1f, 100.0f);
        const Mat4 vpMat = proj * view;

        const u32 frameBase = (frameSlot_ % kFrameSlots) * kMaxDraws;
        frameSlot_++;
        u32 drawCursor = 0;

        struct PreviewCB {
            f32 mvp[16];
            f32 world[16];
            f32 colorAndMetallic[4];
            f32 modeAndRoughness[4];
            f32 camPos[4];
        };

        auto bindCB = [&](const Mat4& world, const Vec3& col, f32 metallic, f32 roughness, bool unlit) -> bool {
            if (drawCursor >= kMaxDraws) return false;
            PreviewCB data{};
            Mat4 mvp = vpMat * world;
            std::memcpy(data.mvp, mvp.m, sizeof(data.mvp));
            std::memcpy(data.world, world.m, sizeof(data.world));
            data.colorAndMetallic[0] = col.x;
            data.colorAndMetallic[1] = col.y;
            data.colorAndMetallic[2] = col.z;
            data.colorAndMetallic[3] = metallic;
            data.modeAndRoughness[0] = unlit ? 1.0f : 0.0f;
            data.modeAndRoughness[1] = roughness;
            data.camPos[0]           = camPos.x;
            data.camPos[1]           = camPos.y;
            data.camPos[2]           = camPos.z;
            data.camPos[3]           = 1.0f;

            const u64 offset = static_cast<u64>(frameBase + drawCursor) * 256ull;
            std::memcpy(cbMapped_ + offset, &data, sizeof(data));
            cmd->SetGraphicsRootConstantBufferView(0, cb->resource->GetGPUVirtualAddress() + offset);
            drawCursor++;
            return true;
        };

        // 1. Reference Grid
        if (showGrid) {
            cmd->SetGraphicsRootSignature(linePipe->rootSignature);
            cmd->SetPipelineState(linePipe->pso);
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
            D3D12_VERTEX_BUFFER_VIEW gVbv{ gridVB->resource->GetGPUVirtualAddress(), static_cast<UINT>(gridVB->size), gridVB->stride };
            cmd->IASetVertexBuffers(0, 1, &gVbv);
            if (bindCB(Mat4::Identity(), Vec3(0.28f, 0.31f, 0.38f), 0.0f, 1.0f, true)) {
                cmd->DrawInstanced(gridVertexCount_, 1, 0, 0);
            }
        }

        // 2. Solid StaticMesh Components
        cmd->SetGraphicsRootSignature(solidPipe->rootSignature);
        cmd->SetPipelineState(solidPipe->pso);
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        D3D12_VERTEX_BUFFER_VIEW cubeVbv{ cubeVB->resource->GetGPUVirtualAddress(), static_cast<UINT>(cubeVB->size), cubeVB->stride };
        D3D12_INDEX_BUFFER_VIEW  cubeIbv{ cubeIB->resource->GetGPUVirtualAddress(), static_cast<UINT>(cubeIB->size), DXGI_FORMAT_R32_UINT };
        D3D12_VERTEX_BUFFER_VIEW sphVbv{ sphereVB->resource->GetGPUVirtualAddress(), static_cast<UINT>(sphereVB->size), sphereVB->stride };
        D3D12_INDEX_BUFFER_VIEW  sphIbv{ sphereIB->resource->GetGPUVirtualAddress(), static_cast<UINT>(sphereIB->size), DXGI_FORMAT_R32_UINT };

        for (const auto& comp : currentAsset_.components) {
            if (comp.type != ConstructComponentType::StaticMesh && comp.type != ConstructComponentType::PointLight) continue;
            Vec3 rotRad(DegToRad(comp.localRotation.x), DegToRad(comp.localRotation.y), DegToRad(comp.localRotation.z));
            if (comp.type == ConstructComponentType::StaticMesh) {
                Mat4 world = Mat4::Translation(comp.localPosition) * Mat4::RotationEuler(rotRad) * Mat4::Scale(comp.localScale);
                cmd->IASetVertexBuffers(0, 1, &cubeVbv);
                cmd->IASetIndexBuffer(&cubeIbv);
                if (bindCB(world, comp.albedo, comp.metallic, comp.roughness, false)) {
                    cmd->DrawIndexedInstanced(cubeIndexCount_, 1, 0, 0, 0);
                }
            } else {
                Mat4 world = Mat4::Translation(comp.localPosition) * Mat4::Scale(Vec3(0.22f, 0.22f, 0.22f));
                cmd->IASetVertexBuffers(0, 1, &sphVbv);
                cmd->IASetIndexBuffer(&sphIbv);
                if (bindCB(world, comp.lightColor, 0.0f, 0.5f, true)) {
                    cmd->DrawIndexedInstanced(sphereIndexCount_, 1, 0, 0, 0);
                }
            }
        }

        // 3. Wireframe Collider Components
        if (showColliders) {
            cmd->SetGraphicsRootSignature(wirePipe->rootSignature);
            cmd->SetPipelineState(wirePipe->pso);
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            for (const auto& comp : currentAsset_.components) {
                if (comp.type != ConstructComponentType::Collider) continue;
                const bool isTrigger = (comp.collision.preset == CollisionPreset::TriggerVolume) ||
                                       (comp.collision.objectChannel == CollisionChannel::Trigger);
                const Vec3 wireCol = isTrigger ? Vec3(1.0f, 0.78f, 0.18f) : Vec3(0.22f, 0.95f, 0.42f);

                Vec3 rotRad(DegToRad(comp.localRotation.x), DegToRad(comp.localRotation.y), DegToRad(comp.localRotation.z));
                Vec3 pos = comp.localPosition + comp.colliderCenter;

                if (comp.colliderShape == ConstructColliderShape::Sphere) {
                    f32 d = std::max(0.1f, comp.sphereRadius * 2.0f);
                    Mat4 world = Mat4::Translation(pos) * Mat4::RotationEuler(rotRad) * Mat4::Scale(Vec3(d, d, d));
                    cmd->IASetVertexBuffers(0, 1, &sphVbv);
                    cmd->IASetIndexBuffer(&sphIbv);
                    if (bindCB(world, wireCol, 0.0f, 1.0f, true)) {
                        cmd->DrawIndexedInstanced(sphereIndexCount_, 1, 0, 0, 0);
                    }
                } else if (comp.colliderShape == ConstructColliderShape::Capsule) {
                    f32 d = std::max(0.1f, comp.capsuleRadius * 2.0f);
                    f32 h = std::max(0.2f, comp.capsuleHeight);
                    Mat4 world = Mat4::Translation(pos) * Mat4::RotationEuler(rotRad) * Mat4::Scale(Vec3(d, h, d));
                    cmd->IASetVertexBuffers(0, 1, &sphVbv);
                    cmd->IASetIndexBuffer(&sphIbv);
                    if (bindCB(world, wireCol, 0.0f, 1.0f, true)) {
                        cmd->DrawIndexedInstanced(sphereIndexCount_, 1, 0, 0, 0);
                    }
                } else {
                    Vec3 sz(
                        std::max(0.05f, comp.boxSize.x * comp.localScale.x) * 1.02f,
                        std::max(0.05f, comp.boxSize.y * comp.localScale.y) * 1.02f,
                        std::max(0.05f, comp.boxSize.z * comp.localScale.z) * 1.02f
                    );
                    Mat4 world = Mat4::Translation(pos) * Mat4::RotationEuler(rotRad) * Mat4::Scale(sz);
                    cmd->IASetVertexBuffers(0, 1, &cubeVbv);
                    cmd->IASetIndexBuffer(&cubeIbv);
                    if (bindCB(world, wireCol, 0.0f, 1.0f, true)) {
                        cmd->DrawIndexedInstanced(cubeIndexCount_, 1, 0, 0, 0);
                    }
                }
            }
        }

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
        if (gridVB_.Valid())       { gpu.DestroyBuffer(gridVB_);            gridVB_ = {}; }
        if (sphereVB_.Valid())     { gpu.DestroyBuffer(sphereVB_);          sphereVB_ = {}; }
        if (sphereIB_.Valid())     { gpu.DestroyBuffer(sphereIB_);          sphereIB_ = {}; }
        if (cubeVB_.Valid())       { gpu.DestroyBuffer(cubeVB_);            cubeVB_ = {}; }
        if (cubeIB_.Valid())       { gpu.DestroyBuffer(cubeIB_);            cubeIB_ = {}; }
        if (solidPso_.Valid())     { gpu.DestroyPipeline(solidPso_);        solidPso_ = {}; }
        if (wireframePso_.Valid()) { gpu.DestroyPipeline(wireframePso_);    wireframePso_ = {}; }
        if (linePso_.Valid())      { gpu.DestroyPipeline(linePso_);         linePso_ = {}; }
        if (colorTarget_.Valid())  { gpu.DestroyTexture(colorTarget_);      colorTarget_ = {}; }
        if (depthTarget_.Valid())  { gpu.DestroyTexture(depthTarget_);      depthTarget_ = {}; }
        if (previewSrv_.Valid())   { gpu.FreeCbvSrvUav(previewSrv_.cpuPtr); previewSrv_ = {}; }

        initialized_  = false;
        isInSrvState_ = false;
    }

private:
    ConstructPreviewRenderer() = default;

    struct PreviewVertex {
        f32 pos[3];
        f32 normal[3];
        f32 uv[2];
    };

    bool CreateCubeMesh() {
        const PreviewVertex verts[] = {
            { {-0.5f,-0.5f, 0.5f}, { 0, 0, 1}, {0,1} }, { { 0.5f,-0.5f, 0.5f}, { 0, 0, 1}, {1,1} },
            { { 0.5f, 0.5f, 0.5f}, { 0, 0, 1}, {1,0} }, { {-0.5f, 0.5f, 0.5f}, { 0, 0, 1}, {0,0} },
            { { 0.5f,-0.5f,-0.5f}, { 0, 0,-1}, {0,1} }, { {-0.5f,-0.5f,-0.5f}, { 0, 0,-1}, {1,1} },
            { {-0.5f, 0.5f,-0.5f}, { 0, 0,-1}, {1,0} }, { { 0.5f, 0.5f,-0.5f}, { 0, 0,-1}, {0,0} },
            { {-0.5f,-0.5f,-0.5f}, {-1, 0, 0}, {0,1} }, { {-0.5f,-0.5f, 0.5f}, {-1, 0, 0}, {1,1} },
            { {-0.5f, 0.5f, 0.5f}, {-1, 0, 0}, {1,0} }, { {-0.5f, 0.5f,-0.5f}, {-1, 0, 0}, {0,0} },
            { { 0.5f,-0.5f, 0.5f}, { 1, 0, 0}, {0,1} }, { { 0.5f,-0.5f,-0.5f}, { 1, 0, 0}, {1,1} },
            { { 0.5f, 0.5f,-0.5f}, { 1, 0, 0}, {1,0} }, { { 0.5f, 0.5f, 0.5f}, { 1, 0, 0}, {0,0} },
            { {-0.5f, 0.5f, 0.5f}, { 0, 1, 0}, {0,1} }, { { 0.5f, 0.5f, 0.5f}, { 0, 1, 0}, {1,1} },
            { { 0.5f, 0.5f,-0.5f}, { 0, 1, 0}, {1,0} }, { {-0.5f, 0.5f,-0.5f}, { 0, 1, 0}, {0,0} },
            { {-0.5f,-0.5f,-0.5f}, { 0,-1, 0}, {0,1} }, { { 0.5f,-0.5f,-0.5f}, { 0,-1, 0}, {1,1} },
            { { 0.5f,-0.5f, 0.5f}, { 0,-1, 0}, {1,0} }, { {-0.5f,-0.5f, 0.5f}, { 0,-1, 0}, {0,0} },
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

    bool CreateSphereMesh() {
        constexpr u32 stacks = 12;
        constexpr u32 slices = 18;
        constexpr f32 pi     = 3.14159265359f;
        constexpr f32 radius = 0.5f;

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

    bool CreateGridMesh() {
        std::vector<PreviewVertex> verts;
        constexpr int halfExt = 5;
        for (int i = -halfExt; i <= halfExt; ++i) {
            f32 f = static_cast<f32>(i);
            verts.push_back({ { f, -0.5f, static_cast<f32>(-halfExt) }, { 0, 1, 0 }, { 0, 0 } });
            verts.push_back({ { f, -0.5f, static_cast<f32>( halfExt) }, { 0, 1, 0 }, { 0, 0 } });
            verts.push_back({ { static_cast<f32>(-halfExt), -0.5f, f }, { 0, 1, 0 }, { 0, 0 } });
            verts.push_back({ { static_cast<f32>( halfExt), -0.5f, f }, { 0, 1, 0 }, { 0, 0 } });
        }
        gridVertexCount_ = static_cast<u32>(verts.size());
        auto& gpu = RHI::GpuDevice::Get();
        gridVB_ = gpu.CreateBuffer({ verts.size() * sizeof(PreviewVertex), sizeof(PreviewVertex), RHI::BufferUsage::Vertex, RHI::CpuAccess::Write });
        if (!gridVB_.Valid()) return false;
        if (void* p = gpu.MapBuffer(gridVB_)) { std::memcpy(p, verts.data(), verts.size() * sizeof(PreviewVertex)); gpu.UnmapBuffer(gridVB_); }
        return true;
    }

    bool           initialized_        = false;
    bool           isInSrvState_       = false;
    bool           requestedThisFrame_ = false;
    f32            viewportAspect_     = 1.3333f;
    ConstructAsset currentAsset_{};

    RHI::Handle           colorTarget_;
    RHI::Handle           depthTarget_;
    RHI::DescriptorHandle previewRtv_;
    RHI::DescriptorHandle previewSrv_;
    RHI::DescriptorHandle previewDsv_;
    RHI::Handle           solidPso_;
    RHI::Handle           wireframePso_;
    RHI::Handle           linePso_;
    RHI::Handle           cbBuf_;
    u8*                   cbMapped_  = nullptr;
    u32                   frameSlot_ = 0;

    RHI::Handle cubeVB_;
    RHI::Handle cubeIB_;
    u32         cubeIndexCount_ = 0;
    RHI::Handle sphereVB_;
    RHI::Handle sphereIB_;
    u32         sphereIndexCount_ = 0;
    RHI::Handle gridVB_;
    u32         gridVertexCount_ = 0;
};

} // namespace StrataEngine::Construct
