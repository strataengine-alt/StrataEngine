#pragma once

#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/construct/ConstructPreviewRenderer.hpp"
#include "EditorUI/panels/material/MaterialPreviewRenderer.hpp"
#include "EditorUI/panels/viewport/ViewportTypes.hpp"
#include "Occlusion/OcclusionSettings.hpp"
#include "RHI/FrameGraph.hpp"
#include "RHI/Resources.hpp"
#include "Renderer/CinematicCameraSettings.hpp"
#include "Renderer/PostProcessSettings.hpp"

#include <d3d12.h>
#include <imgui.h>
#include <algorithm>
#include <cstring>

namespace StrataEngine::ViewportDetail {

struct PostPassContext {
    ID3D12GraphicsCommandList* cmd = nullptr;
    RHI::ResourceStateTracker* tracker = nullptr;
    u32 width  = 1280;
    u32 height = 720;
    u32 currentFrameSlot = 0;

    bool strataGiEnabled   = true;
    bool strataGi15HzBayer = false;
    bool strataGiDebugOnly = false;
    f32  strataGiIntensity = 0.85f;
    f32  strataGiRadius    = 3.5f;

    u32* giFrameCounter = nullptr;
    bool* giHistoryDirty = nullptr;

    const RHI::Texture*  giTex[2]       = { nullptr, nullptr };
    const RHI::Texture*  finalTex       = nullptr;
    const RHI::Texture*  aaTex          = nullptr;
    const RHI::Pipeline* giCascadePipe  = nullptr;
    const RHI::Pipeline* giCompPipe     = nullptr;
    const RHI::Pipeline* aaPipe         = nullptr;
    const RHI::Buffer*   giCbBuf        = nullptr;
    u8*                  giCbMappedPtr  = nullptr;

    RHI::DescriptorHandle colorSrv{};
    RHI::DescriptorHandle depthSrv{};
    RHI::DescriptorHandle giRtvs[2]{};
    RHI::DescriptorHandle giSrvs[2]{};
    RHI::DescriptorHandle finalRtv{};
    RHI::DescriptorHandle finalSrv{};
    RHI::DescriptorHandle aaRtv{};

    f32 zNear  = 0.1f;
    f32 zFar   = 500.0f;
    f32 mbVelX = 0.0f;
    f32 mbVelY = 0.0f;

    const Renderer::PostProcessSettings*     pp              = nullptr;
    const Renderer::CinematicCameraSettings* cineCam         = nullptr;
    RenderStats*                             stats           = nullptr;
    bool*                                    outUsedAaTarget = nullptr;
};

inline void ExecutePostProcessPass(const PostPassContext& ctx) noexcept {
    if (ctx.outUsedAaTarget) *ctx.outUsedAaTarget = false;

    if (!ctx.cmd || !ctx.tracker || !ctx.pp || !ctx.cineCam || !ctx.giFrameCounter ||
        !ctx.giTex[0] || !ctx.giTex[1] || !ctx.finalTex ||
        !ctx.giCascadePipe || !ctx.giCompPipe || !ctx.giCbBuf || !ctx.giCbMappedPtr) {
        return;
    }

    const auto& pp      = *ctx.pp;
    const auto& cineCam = *ctx.cineCam;
    const auto& occCfg  = Renderer::GetGlobalOcclusionSettings();
    const bool aoActive = (occCfg.aoMode != Renderer::AmbientOcclusionMode::Off);

    auto* cmd     = ctx.cmd;
    auto& tracker = *ctx.tracker;

    const u32 currGiIdx = (*ctx.giFrameCounter) & 1u;
    const u32 prevGiIdx = 1u - currGiIdx;
    (*ctx.giFrameCounter)++;

    const auto* currGiTex = ctx.giTex[currGiIdx];
    const auto* prevGiTex = ctx.giTex[prevGiIdx];

    StrataGiCB gcb{};
    gcb.screenParams[0] = 1.0f / static_cast<f32>(ctx.width);
    gcb.screenParams[1] = 1.0f / static_cast<f32>(ctx.height);
    gcb.screenParams[2] = ctx.strataGiRadius;
    gcb.screenParams[3] = ctx.strataGiEnabled ? ctx.strataGiIntensity : 0.0f;
    gcb.frameParams[0]  = *ctx.giFrameCounter;
    gcb.frameParams[1]  = ctx.strataGi15HzBayer ? 1u : 0u;
    gcb.frameParams[2]  = ctx.strataGiDebugOnly ? 1u : 0u;
    gcb.frameParams[3]  = ctx.strataGiEnabled ? 1u : 0u;

    gcb.postParams0[0] = cineCam.ComputePhysicalExposure(pp.exposure);
    gcb.postParams0[1] = pp.bloomIntensity;
    gcb.postParams0[2] = pp.bloomThreshold;
    gcb.postParams0[3] = static_cast<f32>(pp.toneMapper);

    gcb.postParams1[0] = pp.vignette;
    gcb.postParams1[1] = pp.saturation;
    gcb.postParams1[2] = pp.contrast;
    gcb.postParams1[3] = pp.chromaticAberration;

    gcb.postParams2[0] = pp.temperature;
    gcb.postParams2[1] = pp.gamma;
    gcb.postParams2[2] = (pp.enabled || cineCam.enabled) ? 1.0f : 0.0f;
    gcb.postParams2[3] = pp.bloomRadius;

    gcb.qualityParams[0] = pp.bloomSamples;
    gcb.qualityParams[1] = pp.giRaySamples;
    gcb.qualityParams[2] = pp.dofSamples;
    gcb.qualityParams[3] = pp.motionBlurSamples;

    gcb.cineParams0[0] = cineCam.focusDistance;
    gcb.cineParams0[1] = cineCam.ComputeCoCScale();
    gcb.cineParams0[2] = cineCam.maxCoCRadiusPx;
    gcb.cineParams0[3] = cineCam.anamorphicSqueeze;

    gcb.cineParams1[0] = ctx.zNear;
    gcb.cineParams1[1] = ctx.zFar;
    gcb.cineParams1[2] = cineCam.bokehHighlightBoost;
    gcb.cineParams1[3] = cineCam.ComputeEffectiveFilmGrain();

    gcb.cineParams2[0] = ctx.mbVelX;
    gcb.cineParams2[1] = ctx.mbVelY;
    gcb.cineParams2[2] = (cineCam.enabled && cineCam.enableDoF) ? 1.0f : 0.0f;
    gcb.cineParams2[3] = (cineCam.enabled && cineCam.focusPeaking) ? 1.0f : 0.0f;

    gcb.cineParams3[0] = static_cast<f32>(cineCam.dofMethod);
    gcb.cineParams3[1] = static_cast<f32>(std::clamp(cineCam.bokehBlades, 5u, 8u));
    gcb.cineParams3[2] = cineCam.depthAwareDoF ? 1.0f : 0.0f;
    gcb.cineParams3[3] = pp.aaSharpness;

    gcb.aoParams0[0] = static_cast<f32>(occCfg.aoMode);
    gcb.aoParams0[1] = std::clamp(occCfg.aoRadiusPx, 2.0f, 64.0f);
    gcb.aoParams0[2] = std::clamp(occCfg.aoIntensity, 0.0f, 4.0f);
    gcb.aoParams0[3] = std::clamp(occCfg.aoBias, 0.001f, 0.25f);

    gcb.aoParams1[0] = (aoActive && occCfg.debugAoOnly) ? 1.0f : 0.0f;
    gcb.aoParams1[1] = static_cast<f32>(pp.aaMode);
    gcb.aoParams1[2] = pp.aaEdgeThreshold;
    gcb.aoParams1[3] = pp.aaSubpixelQuality;

    const u64 giCbOffset = static_cast<u64>(ctx.currentFrameSlot) * 256ull;
    std::memcpy(ctx.giCbMappedPtr + giCbOffset, &gcb, sizeof(StrataGiCB));
    const u64 giCbGpuAddr = ctx.giCbBuf->resource->GetGPUVirtualAddress() + giCbOffset;

    if (ctx.strataGiEnabled) {
        if (ctx.giHistoryDirty && *ctx.giHistoryDirty) {
            tracker.Transition(ctx.giTex[0]->resource, D3D12_RESOURCE_STATE_RENDER_TARGET);
            tracker.Transition(ctx.giTex[1]->resource, D3D12_RESOURCE_STATE_RENDER_TARGET);
            tracker.FlushBarriers(cmd);
            const f32 zeroClear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            D3D12_CPU_DESCRIPTOR_HANDLE rtv0{ static_cast<SIZE_T>(ctx.giRtvs[0].cpuPtr) };
            D3D12_CPU_DESCRIPTOR_HANDLE rtv1{ static_cast<SIZE_T>(ctx.giRtvs[1].cpuPtr) };
            cmd->ClearRenderTargetView(rtv0, zeroClear, 0, nullptr);
            cmd->ClearRenderTargetView(rtv1, zeroClear, 0, nullptr);
            *ctx.giHistoryDirty = false;
        }
        tracker.Transition(prevGiTex->resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        tracker.Transition(currGiTex->resource, D3D12_RESOURCE_STATE_RENDER_TARGET);
        tracker.FlushBarriers(cmd);

        u32 giW = std::max(1u, ctx.width / 2);
        u32 giH = std::max(1u, ctx.height / 2);
        D3D12_CPU_DESCRIPTOR_HANDLE giRtv{ static_cast<SIZE_T>(ctx.giRtvs[currGiIdx].cpuPtr) };
        cmd->OMSetRenderTargets(1, &giRtv, FALSE, nullptr);
        D3D12_VIEWPORT giVp{ 0.0f, 0.0f, static_cast<f32>(giW), static_cast<f32>(giH), 0.0f, 1.0f };
        D3D12_RECT giScissor{ 0, 0, static_cast<LONG>(giW), static_cast<LONG>(giH) };
        cmd->RSSetViewports(1, &giVp);
        cmd->RSSetScissorRects(1, &giScissor);

        cmd->SetGraphicsRootSignature(ctx.giCascadePipe->rootSignature);
        cmd->SetPipelineState(ctx.giCascadePipe->pso);
        cmd->SetGraphicsRootConstantBufferView(0, giCbGpuAddr);
        cmd->SetGraphicsRootDescriptorTable(1, D3D12_GPU_DESCRIPTOR_HANDLE{ ctx.colorSrv.gpuPtr });
        cmd->SetGraphicsRootDescriptorTable(2, D3D12_GPU_DESCRIPTOR_HANDLE{ ctx.depthSrv.gpuPtr });
        cmd->SetGraphicsRootDescriptorTable(6, D3D12_GPU_DESCRIPTOR_HANDLE{ ctx.giSrvs[prevGiIdx].gpuPtr });
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->DrawInstanced(3, 1, 0, 0);
        if (ctx.stats) ctx.stats->drawCalls++;
    }

    tracker.Transition(currGiTex->resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    tracker.Transition(ctx.finalTex->resource, D3D12_RESOURCE_STATE_RENDER_TARGET);
    tracker.FlushBarriers(cmd);

    D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<f32>(ctx.width), static_cast<f32>(ctx.height), 0.0f, 1.0f };
    D3D12_RECT scissor{ 0, 0, static_cast<LONG>(ctx.width), static_cast<LONG>(ctx.height) };
    D3D12_CPU_DESCRIPTOR_HANDLE finalRtv{ static_cast<SIZE_T>(ctx.finalRtv.cpuPtr) };
    cmd->OMSetRenderTargets(1, &finalRtv, FALSE, nullptr);
    cmd->RSSetViewports(1, &vp);
    cmd->RSSetScissorRects(1, &scissor);

    cmd->SetGraphicsRootSignature(ctx.giCompPipe->rootSignature);
    cmd->SetPipelineState(ctx.giCompPipe->pso);
    cmd->SetGraphicsRootConstantBufferView(0, giCbGpuAddr);
    cmd->SetGraphicsRootDescriptorTable(1, D3D12_GPU_DESCRIPTOR_HANDLE{ ctx.colorSrv.gpuPtr });
    cmd->SetGraphicsRootDescriptorTable(2, D3D12_GPU_DESCRIPTOR_HANDLE{ ctx.giSrvs[currGiIdx].gpuPtr });
    cmd->SetGraphicsRootDescriptorTable(6, D3D12_GPU_DESCRIPTOR_HANDLE{ ctx.depthSrv.gpuPtr });
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->DrawInstanced(3, 1, 0, 0);
    if (ctx.stats) ctx.stats->drawCalls++;

    tracker.Transition(ctx.finalTex->resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    tracker.FlushBarriers(cmd);

    // Post-Process Anti-Aliasing Pass (FXAA / MLAA / SMAA) on tonemapped LDR image
    const bool runPostAA =
        (pp.aaMode == Renderer::AntiAliasingMode::FXAA ||
         pp.aaMode == Renderer::AntiAliasingMode::MLAA ||
         pp.aaMode == Renderer::AntiAliasingMode::SMAA) &&
        ctx.aaTex && ctx.aaPipe && ctx.finalSrv.Valid() && ctx.aaRtv.Valid();

    if (runPostAA) {
        tracker.Transition(ctx.aaTex->resource, D3D12_RESOURCE_STATE_RENDER_TARGET);
        tracker.FlushBarriers(cmd);

        D3D12_CPU_DESCRIPTOR_HANDLE aaRtv{ static_cast<SIZE_T>(ctx.aaRtv.cpuPtr) };
        cmd->OMSetRenderTargets(1, &aaRtv, FALSE, nullptr);
        cmd->RSSetViewports(1, &vp);
        cmd->RSSetScissorRects(1, &scissor);

        cmd->SetGraphicsRootSignature(ctx.aaPipe->rootSignature);
        cmd->SetPipelineState(ctx.aaPipe->pso);
        cmd->SetGraphicsRootConstantBufferView(0, giCbGpuAddr);
        cmd->SetGraphicsRootDescriptorTable(1, D3D12_GPU_DESCRIPTOR_HANDLE{ ctx.finalSrv.gpuPtr });
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->DrawInstanced(3, 1, 0, 0);
        if (ctx.stats) ctx.stats->drawCalls++;

        tracker.Transition(ctx.aaTex->resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        tracker.FlushBarriers(cmd);

        if (ctx.outUsedAaTarget) *ctx.outUsedAaTarget = true;
    }

    // Offscreen 3D Previews (Material Graph & Construct Editor)
    MaterialGraph::MaterialPreviewRenderer::Get().RenderPreview(cmd);
    Construct::ConstructPreviewRenderer::Get().RenderPreview(cmd);
}

} // namespace StrataEngine::ViewportDetail
