#pragma once

#include "RHI/DX12Backend.hpp"
#include "RHI/RHIBackend.hpp"
#include "RHI/VulkanBackend.hpp"
#include <algorithm>
#include <memory>
#include <string>

namespace StrataEngine::RHI {

class RHIContext {
public:
    static RHIContext& Get() noexcept {
        static RHIContext instance;
        return instance;
    }

    static GraphicsBackend ParseBackendFlag(const std::string& args, GraphicsBackend defaultBackend = GraphicsBackend::DirectX12) noexcept {
        std::string lower = args;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (lower.find("--backend=vulkan") != std::string::npos || lower.find("-vulkan") != std::string::npos) {
            return GraphicsBackend::Vulkan;
        }
        if (lower.find("--backend=dx12") != std::string::npos || lower.find("-dx12") != std::string::npos) {
            return GraphicsBackend::DirectX12;
        }
        return defaultBackend;
    }

    bool Initialize(GraphicsBackend requested = GraphicsBackend::DirectX12) {
        requestedBackend_ = requested;
        if (requested == GraphicsBackend::Vulkan && VulkanRHIDevice::IsCompiledWithVulkanSDK()) {
            auto vk = std::make_unique<VulkanRHIDevice>();
            if (vk->Initialize()) {
                device_ = std::move(vk);
                activeBackend_ = GraphicsBackend::Vulkan;
                return true;
            }
        }
        auto dx = std::make_unique<DX12RHIDevice>();
        if (!dx->Initialize()) return false;
        device_ = std::move(dx);
        activeBackend_ = GraphicsBackend::DirectX12;
        return true;
    }

    void Shutdown() noexcept {
        if (device_) {
            device_->Shutdown();
            device_.reset();
        }
    }

    IRHIDevice* GetDevice() noexcept { return device_.get(); }
    GraphicsBackend GetActiveBackend() const noexcept { return activeBackend_; }
    GraphicsBackend GetRequestedBackend() const noexcept { return requestedBackend_; }

    const RHICapabilities& GetCapabilities() const noexcept {
        static const RHICapabilities empty{};
        return device_ ? device_->GetCapabilities() : empty;
    }

private:
    RHIContext() = default;

    std::unique_ptr<IRHIDevice> device_;
    GraphicsBackend requestedBackend_ = GraphicsBackend::DirectX12;
    GraphicsBackend activeBackend_    = GraphicsBackend::DirectX12;
};

} // namespace StrataEngine::RHI
