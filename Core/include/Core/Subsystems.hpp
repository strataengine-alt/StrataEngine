#pragma once

#include "Core/Types.hpp"

#include <memory>
#include <string>
#include <typeindex>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Core {

enum class SubsystemLifetime : u8 {
    Engine      = 0, // Lives for the entire process (Editor or Standalone Runtime)
    World       = 1, // Created on scene load, destroyed cleanly on scene unload
    PlaySession = 2, // Created on Play-In-Editor / Run start, torn down cleanly on Stop
    Editor      = 3  // Editor-only services (never instantiated in Standalone Runtime)
};

class ISubsystem {
public:
    virtual ~ISubsystem() = default;
    virtual const char* GetName() const noexcept = 0;
    virtual void OnInitialize() {}
    virtual void OnTick(f32 /*dt*/) {}
    virtual void OnShutdown() {}
};

// -----------------------------------------------------------------------------
// Phase 4: StrataEngine Programming Subsystems (Clean-Room C++20)
//   Provides automatic lifetime management without God-Object coupling.
// -----------------------------------------------------------------------------
class SubsystemManager {
public:
    static SubsystemManager& Get() noexcept {
        static SubsystemManager s_inst;
        return s_inst;
    }

    template <typename T, typename... Args>
    T* Register(SubsystemLifetime lifetime, Args&&... args) {
        const std::type_index tid(typeid(T));
        if (auto it = lookup_.find(tid); it != lookup_.end()) {
            return static_cast<T*>(it->second);
        }
        auto ptr = std::make_unique<T>(std::forward<Args>(args)...);
        T* raw = ptr.get();
        raw->OnInitialize();
        lookup_[tid] = raw;
        entries_.push_back({ tid, lifetime, std::move(ptr) });
        return raw;
    }

    template <typename T>
    T* GetSubsystem() const noexcept {
        auto it = lookup_.find(std::type_index(typeid(T)));
        return (it != lookup_.end()) ? static_cast<T*>(it->second) : nullptr;
    }

    void TickLifetime(SubsystemLifetime lifetime, f32 dt) {
        for (auto& e : entries_) {
            if (e.lifetime == lifetime && e.instance) {
                e.instance->OnTick(dt);
            }
        }
    }

    void ShutdownLifetime(SubsystemLifetime lifetime) {
        // Shut down in reverse registration order (LIFO)
        for (int i = static_cast<int>(entries_.size()) - 1; i >= 0; --i) {
            auto& e = entries_[static_cast<size_t>(i)];
            if (e.lifetime != lifetime) continue;
            if (e.instance) e.instance->OnShutdown();
            lookup_.erase(e.typeId);
            entries_.erase(entries_.begin() + i);
        }
    }

    void ShutdownAll() {
        ShutdownLifetime(SubsystemLifetime::PlaySession);
        ShutdownLifetime(SubsystemLifetime::World);
        ShutdownLifetime(SubsystemLifetime::Editor);
        ShutdownLifetime(SubsystemLifetime::Engine);
    }

    size_t Count() const noexcept { return entries_.size(); }

private:
    struct Entry {
        std::type_index             typeId;
        SubsystemLifetime           lifetime = SubsystemLifetime::Engine;
        std::unique_ptr<ISubsystem> instance;
    };

    std::vector<Entry>                            entries_;
    std::unordered_map<std::type_index, ISubsystem*> lookup_;
};

} // namespace StrataEngine::Core
