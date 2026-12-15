#pragma once

#include "EditorUI/panels/viewport/ViewportSceneShaders.hpp"
#include "RHI/Device.hpp"
#include "RHI/Resources.hpp"
#include "RHI/ShaderCompiler.hpp"

#include <string>

namespace StrataEngine::MaterialGraph {

class MaterialPsoCache {
public:
    static MaterialPsoCache& Get() noexcept {
        static MaterialPsoCache instance;
        return instance;
    }

    bool CompileAndHotReload(const std::string& pixelShaderHlsl, std::string& outLog) noexcept {
        auto& compiler = RHI::ShaderCompiler::Get();

        RHI::ShaderCompileDesc vsDesc{};
        vsDesc.sourceCode = ViewportShaders::kLitShaderHLSL;
        vsDesc.sourceName = "ViewportLit_GraphVS.hlsl";
        vsDesc.entryPoint = "VSMain";
        vsDesc.stage      = RHI::ShaderStage::Vertex;
        const auto vsRes = compiler.CompileFromSource(vsDesc);
        if (!vsRes.Valid()) {
            outLog = "Error VS: " + vsRes.errorMessage;
            return false;
        }

        RHI::ShaderCompileDesc psDesc{};
        psDesc.sourceCode = pixelShaderHlsl;
        psDesc.sourceName = "MaterialGraph_ViewportPS.hlsl";
        psDesc.entryPoint = "PSMain";
        psDesc.stage      = RHI::ShaderStage::Pixel;
        const auto psRes = compiler.CompileFromSource(psDesc);
        if (!psRes.Valid()) {
            outLog = "Error PS: " + psRes.errorMessage;
            return false;
        }

        auto& gpu = RHI::GpuDevice::Get();
        RHI::PipelineDesc psoDesc{};
        psoDesc.vertexShaderBytecode = vsRes.Data();
        psoDesc.vertexShaderSize     = vsRes.Size();
        psoDesc.pixelShaderBytecode  = psRes.Data();
        psoDesc.pixelShaderSize      = psRes.Size();
        psoDesc.renderTargetFormat   = RHI::TextureFormat::R11G11B10F;
        psoDesc.depthFormat          = RHI::TextureFormat::D32F;
        psoDesc.depthEnable          = true;
        psoDesc.reversedZ            = true;

        RHI::Handle newPso = gpu.CreatePipeline(psoDesc);
        if (!newPso.Valid()) {
            outLog = "Error creando Graphics Pipeline State en DX12.";
            return false;
        }

        gpu.WaitForGPU();
        if (livePso_.Valid()) {
            gpu.DestroyPipeline(livePso_);
        }
        livePso_ = newPso;
        enabled_ = true;

        outLog = std::string("Hot-Reload PSO OK (") +
                 (psRes.usedDxc ? "DXC SM 6.0" : "FXC SM 5.0") + ", " +
                 std::to_string(psRes.Size()) + " bytes).";
        return true;
    }

    void Shutdown() noexcept {
        if (livePso_.Valid()) {
            auto& gpu = RHI::GpuDevice::Get();
            if (gpu.GetDevice()) {
                gpu.WaitForGPU();
                gpu.DestroyPipeline(livePso_);
            }
            livePso_ = {};
        }
        enabled_ = false;
    }

    bool        IsActive() const noexcept { return enabled_ && livePso_.Valid(); }
    void        SetEnabled(bool e) noexcept { enabled_ = e; }
    bool        GetEnabled() const noexcept { return enabled_; }
    RHI::Handle GetLivePso() const noexcept { return livePso_; }

private:
    MaterialPsoCache() = default;
    RHI::Handle livePso_;
    bool        enabled_ = false;
};

} // namespace StrataEngine::MaterialGraph
