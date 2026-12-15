#pragma once

#include "Core/Types.hpp"

#include <d3d12.h>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::RHI {

class ResourceStateTracker {
public:
    void RegisterResource(ID3D12Resource* resource, D3D12_RESOURCE_STATES initialState) {
        if (!resource) return;
        states_[resource] = initialState;
    }

    void UnregisterResource(ID3D12Resource* resource) {
        if (!resource) return;
        states_.erase(resource);
    }

    void Clear() {
        states_.clear();
        pendingBarriers_.clear();
    }

    void SetState(ID3D12Resource* resource, D3D12_RESOURCE_STATES state) {
        if (!resource) return;
        states_[resource] = state;
    }

    D3D12_RESOURCE_STATES GetState(ID3D12Resource* resource) const noexcept {
        if (!resource) return D3D12_RESOURCE_STATE_COMMON;
        auto it = states_.find(resource);
        return (it != states_.end()) ? it->second : D3D12_RESOURCE_STATE_COMMON;
    }

    void Transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES targetState) {
        if (!resource) return;
        auto it = states_.find(resource);
        D3D12_RESOURCE_STATES currentState = (it != states_.end()) ? it->second : D3D12_RESOURCE_STATE_COMMON;
        if (currentState == targetState) return;

        D3D12_RESOURCE_BARRIER b{};
        b.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Flags                  = D3D12_RESOURCE_BARRIER_FLAG_NONE;
        b.Transition.pResource   = resource;
        b.Transition.StateBefore = currentState;
        b.Transition.StateAfter  = targetState;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

        pendingBarriers_.push_back(b);
        states_[resource] = targetState;
    }

    void UavBarrier(ID3D12Resource* resource) {
        if (!resource) return;
        D3D12_RESOURCE_BARRIER b{};
        b.Type          = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        b.Flags         = D3D12_RESOURCE_BARRIER_FLAG_NONE;
        b.UAV.pResource = resource;
        pendingBarriers_.push_back(b);
    }

    u32 FlushBarriers(ID3D12GraphicsCommandList* cmd) noexcept {
        if (!cmd || pendingBarriers_.empty()) {
            pendingBarriers_.clear();
            return 0u;
        }
        const u32 count = static_cast<u32>(pendingBarriers_.size());
        cmd->ResourceBarrier(count, pendingBarriers_.data());
        pendingBarriers_.clear();
        return count;
    }

private:
    std::unordered_map<ID3D12Resource*, D3D12_RESOURCE_STATES> states_;
    std::vector<D3D12_RESOURCE_BARRIER> pendingBarriers_;
};

class FrameGraphPassBuilder {
public:
    struct ResourceReq {
        ID3D12Resource*       resource = nullptr;
        D3D12_RESOURCE_STATES state    = D3D12_RESOURCE_STATE_COMMON;
        bool                  uavOnly  = false;
    };

    void WriteRTV(ID3D12Resource* res)  { Add(res, D3D12_RESOURCE_STATE_RENDER_TARGET); }
    void WriteDSV(ID3D12Resource* res)  { Add(res, D3D12_RESOURCE_STATE_DEPTH_WRITE); }
    void ReadSRV(ID3D12Resource* res)   { Add(res, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); }
    void ReadAllSRV(ID3D12Resource* res){ Add(res, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); }
    void WriteUAV(ID3D12Resource* res)  { Add(res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); }
    void CopyDest(ID3D12Resource* res)  { Add(res, D3D12_RESOURCE_STATE_COPY_DEST); }
    void UavBarrier(ID3D12Resource* res){ if (res) reqs_.push_back({ res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true }); }

    const std::vector<ResourceReq>& GetRequirements() const noexcept { return reqs_; }

private:
    void Add(ID3D12Resource* res, D3D12_RESOURCE_STATES state) {
        if (res) reqs_.push_back({ res, state, false });
    }

    std::vector<ResourceReq> reqs_;
};

class FrameGraph {
public:
    using SetupFn   = std::function<void(FrameGraphPassBuilder&)>;
    using ExecuteFn = std::function<void(ID3D12GraphicsCommandList*, ResourceStateTracker&)>;

    void RegisterResource(ID3D12Resource* resource, D3D12_RESOURCE_STATES initialState) {
        tracker_.RegisterResource(resource, initialState);
    }

    void UnregisterResource(ID3D12Resource* resource) {
        tracker_.UnregisterResource(resource);
    }

    void ClearResources() {
        tracker_.Clear();
        passes_.clear();
    }

    void BeginFrame() {
        passes_.clear();
        lastExecutedPasses_   = 0;
        lastFlushedBarriers_  = 0;
    }

    void AddPass(std::string name, SetupFn setup, ExecuteFn execute) {
        PassNode node{};
        node.name = std::move(name);
        if (setup) {
            setup(node.builder);
        }
        node.execute = std::move(execute);
        passes_.push_back(std::move(node));
    }

    inline static const char* s_lastExecutedPass = "None";

    void Execute(ID3D12GraphicsCommandList* cmd) {
        if (!cmd) return;
        for (auto& pass : passes_) {
            s_lastExecutedPass = pass.name.c_str();
            for (const auto& req : pass.builder.GetRequirements()) {
                if (req.uavOnly) {
                    tracker_.UavBarrier(req.resource);
                } else {
                    tracker_.Transition(req.resource, req.state);
                }
            }
            lastFlushedBarriers_ += tracker_.FlushBarriers(cmd);
            if (pass.execute) {
                pass.execute(cmd, tracker_);
                lastFlushedBarriers_ += tracker_.FlushBarriers(cmd);
            }
            lastExecutedPasses_++;
        }
    }

    ResourceStateTracker& GetTracker() noexcept { return tracker_; }
    const ResourceStateTracker& GetTracker() const noexcept { return tracker_; }
    u32 GetLastPassCount() const noexcept { return lastExecutedPasses_; }
    u32 GetLastBarrierCount() const noexcept { return lastFlushedBarriers_; }

private:
    struct PassNode {
        std::string           name;
        FrameGraphPassBuilder builder;
        ExecuteFn             execute;
    };

    ResourceStateTracker  tracker_;
    std::vector<PassNode> passes_;
    u32                   lastExecutedPasses_  = 0;
    u32                   lastFlushedBarriers_ = 0;
};

} // namespace StrataEngine::RHI
