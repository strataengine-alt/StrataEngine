#pragma once

#include "Core/PluginSystem.hpp"
#include "Core/Types.hpp"
#include <d3d12.h>
#include <cstring>
#include <string>
#include <vector>

#if defined(STRATA_PLUGIN_OPENXR) && STRATA_PLUGIN_OPENXR
#ifndef XR_USE_GRAPHICS_API_D3D12
#define XR_USE_GRAPHICS_API_D3D12
#endif
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#endif

namespace StrataEngine::RHI {

class OpenXRSession {
public:
    static OpenXRSession& Get() noexcept {
        static OpenXRSession instance;
        return instance;
    }

    static constexpr bool IsCompiledIn() noexcept {
#if defined(STRATA_PLUGIN_OPENXR) && STRATA_PLUGIN_OPENXR
        return true;
#else
        return false;
#endif
    }

    static bool IsPluginActive() noexcept {
        return IsCompiledIn() && Core::PluginManager::Get().IsEnabled("openxr_sdk");
    }

    bool IsInitialized() const noexcept { return initialized_; }
    const std::string& GetLastStatus() const noexcept { return statusMessage_; }

    bool Initialize(const char* appName, ID3D12Device* device, ID3D12CommandQueue* queue) noexcept {
        if (initialized_) return true;
        if (!IsPluginActive()) {
            statusMessage_ = "OpenXR plugin disabled in Plugins Manager.";
            return false;
        }
#if defined(STRATA_PLUGIN_OPENXR) && STRATA_PLUGIN_OPENXR
        if (!device || !queue) {
            statusMessage_ = "OpenXR requires a valid DX12 device and command queue.";
            return false;
        }

        const char* extensions[] = { XR_KHR_D3D12_ENABLE_EXTENSION_NAME };
        XrInstanceCreateInfo createInfo{ XR_TYPE_INSTANCE_CREATE_INFO };
        std::strncpy(createInfo.applicationInfo.applicationName, appName ? appName : "StrataEngine", XR_MAX_APPLICATION_NAME_SIZE - 1);
        createInfo.applicationInfo.applicationVersion = 1;
        std::strncpy(createInfo.applicationInfo.engineName, "StrataEngine", XR_MAX_ENGINE_NAME_SIZE - 1);
        createInfo.applicationInfo.engineVersion = 1;
        createInfo.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
        createInfo.enabledExtensionCount = 1;
        createInfo.enabledExtensionNames = extensions;

        if (XR_FAILED(xrCreateInstance(&createInfo, &instance_)) || instance_ == XR_NULL_HANDLE) {
            statusMessage_ = "No active OpenXR runtime detected (connect Meta Quest Link / SteamVR).";
            return false;
        }

        XrSystemGetInfo sysInfo{ XR_TYPE_SYSTEM_GET_INFO };
        sysInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        if (XR_FAILED(xrGetSystem(instance_, &sysInfo, &systemId_))) {
            statusMessage_ = "OpenXR HMD not found.";
            Shutdown();
            return false;
        }

        PFN_xrGetD3D12GraphicsRequirementsKHR pfnReq = nullptr;
        xrGetInstanceProcAddr(instance_, "xrGetD3D12GraphicsRequirementsKHR", reinterpret_cast<PFN_xrVoidFunction*>(&pfnReq));
        if (pfnReq) {
            XrGraphicsRequirementsD3D12KHR req{ XR_TYPE_GRAPHICS_REQUIREMENTS_D3D12_KHR };
            pfnReq(instance_, systemId_, &req);
        }

        XrGraphicsBindingD3D12KHR binding{ XR_TYPE_GRAPHICS_BINDING_D3D12_KHR };
        binding.device = device;
        binding.queue  = queue;

        XrSessionCreateInfo sessInfo{ XR_TYPE_SESSION_CREATE_INFO };
        sessInfo.next     = &binding;
        sessInfo.systemId = systemId_;
        if (XR_FAILED(xrCreateSession(instance_, &sessInfo, &session_)) || session_ == XR_NULL_HANDLE) {
            statusMessage_ = "Failed to create OpenXR DX12 session.";
            Shutdown();
            return false;
        }

        XrReferenceSpaceCreateInfo spaceInfo{ XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
        spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
        spaceInfo.poseInReferenceSpace.orientation.w = 1.0f;
        xrCreateReferenceSpace(session_, &spaceInfo, &appSpace_);

        uint32_t viewCount = 0;
        xrEnumerateViewConfigurationViews(instance_, systemId_, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &viewCount, nullptr);
        if (viewCount > 0) {
            configViews_.assign(viewCount, XrViewConfigurationView{ XR_TYPE_VIEW_CONFIGURATION_VIEW });
            xrEnumerateViewConfigurationViews(instance_, systemId_, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, viewCount, &viewCount, configViews_.data());
        }

        initialized_   = true;
        statusMessage_ = "OpenXR Stereo DX12 Session Active.";
        return true;
#else
        (void)appName; (void)device; (void)queue;
        statusMessage_ = "OpenXR SDK not compiled in.";
        return false;
#endif
    }

    void PollEvents() noexcept {
#if defined(STRATA_PLUGIN_OPENXR) && STRATA_PLUGIN_OPENXR
        if (!initialized_ || instance_ == XR_NULL_HANDLE) return;
        XrEventDataBuffer ev{ XR_TYPE_EVENT_DATA_BUFFER };
        while (xrPollEvent(instance_, &ev) == XR_SUCCESS) {
            if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                auto* sc = reinterpret_cast<XrEventDataSessionStateChanged*>(&ev);
                if (sc->state == XR_SESSION_STATE_READY && session_ != XR_NULL_HANDLE) {
                    XrSessionBeginInfo bi{ XR_TYPE_SESSION_BEGIN_INFO };
                    bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    xrBeginSession(session_, &bi);
                    sessionRunning_ = true;
                } else if (sc->state == XR_SESSION_STATE_STOPPING && session_ != XR_NULL_HANDLE) {
                    xrEndSession(session_);
                    sessionRunning_ = false;
                }
            }
            ev.type = XR_TYPE_EVENT_DATA_BUFFER;
        }
#endif
    }

    bool GetRecommendedEyeResolution(u32& outW, u32& outH) const noexcept {
#if defined(STRATA_PLUGIN_OPENXR) && STRATA_PLUGIN_OPENXR
        if (!configViews_.empty()) {
            outW = configViews_[0].recommendedImageRectWidth;
            outH = configViews_[0].recommendedImageRectHeight;
            return true;
        }
#endif
        outW = 1832u; // Meta Quest 2/3 default per-eye fallback
        outH = 1920u;
        return false;
    }

    void Shutdown() noexcept {
#if defined(STRATA_PLUGIN_OPENXR) && STRATA_PLUGIN_OPENXR
        if (appSpace_ != XR_NULL_HANDLE) { xrDestroySpace(appSpace_);    appSpace_ = XR_NULL_HANDLE; }
        if (session_  != XR_NULL_HANDLE) { xrDestroySession(session_);   session_  = XR_NULL_HANDLE; }
        if (instance_ != XR_NULL_HANDLE) { xrDestroyInstance(instance_); instance_ = XR_NULL_HANDLE; }
        configViews_.clear();
        systemId_       = XR_NULL_SYSTEM_ID;
        sessionRunning_ = false;
#endif
        initialized_ = false;
    }

private:
    OpenXRSession() = default;
    ~OpenXRSession() { Shutdown(); }

    bool        initialized_    = false;
    bool        sessionRunning_ = false;
    std::string statusMessage_  = "Not initialized";
#if defined(STRATA_PLUGIN_OPENXR) && STRATA_PLUGIN_OPENXR
    XrInstance                           instance_ = XR_NULL_HANDLE;
    XrSystemId                           systemId_ = XR_NULL_SYSTEM_ID;
    XrSession                            session_  = XR_NULL_HANDLE;
    XrSpace                              appSpace_ = XR_NULL_HANDLE;
    std::vector<XrViewConfigurationView> configViews_;
#endif
};

} // namespace StrataEngine::RHI
