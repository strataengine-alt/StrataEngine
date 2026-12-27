#pragma once

#include "Core/Types.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
#include <future>
#include <mutex>
#include <queue>
#include <string>
#include <thread>

namespace StrataEngine {

// Embedded loopback-only JSON-RPC TCP server (127.0.0.1:47712) allowing StrataMCP.exe
// to inspect and mutate StrataEngine safely on the Main Thread (zero UI clicking, 1 Undo per batch).
class StrataMcpBridge {
public:
    static constexpr u16 kDefaultPort = 47712;

    static StrataMcpBridge& Get() noexcept {
        static StrataMcpBridge instance;
        return instance;
    }

    bool Start(u16 port = kDefaultPort) noexcept;
    void Stop() noexcept;
    bool IsRunning() const noexcept { return running_.load(); }
    u16  GetPort() const noexcept { return port_; }

    // Called once per frame on the Main Thread BEFORE RHI::GpuDevice::BeginFrame()
    void ProcessPendingOnMainThread(void* hwnd) noexcept;

private:
    StrataMcpBridge() = default;
    ~StrataMcpBridge() { Stop(); }

    struct PendingCall {
        std::string               toolName;
        nlohmann::json            args;
        std::promise<nlohmann::json> promise;
    };

    void ServerLoop() noexcept;
    nlohmann::json DispatchToolOnMainThread(const std::string& tool, const nlohmann::json& args, void* hwnd);

    std::atomic<bool>        running_{ false };
    u16                      port_         = kDefaultPort;
    uintptr_t                listenSocket_ = static_cast<uintptr_t>(~0ull);
    std::thread              serverThread_;
    std::mutex               queueMutex_;
    std::queue<PendingCall*> pendingQueue_;
};

} // namespace StrataEngine
