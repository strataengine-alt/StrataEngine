#pragma once

#include "Core/Types.hpp"
#include <cstddef>
#include <cstdint>
#include <new>
#include <utility>
#include <vector>

namespace StrataEngine::Memory {

class FrameAllocator {
public:
    static constexpr size_t kDefaultCapacityBytes = 4 * 1024 * 1024; // 4 MB por fotograma

    explicit FrameAllocator(size_t capacityBytes = kDefaultCapacityBytes)
        : buffer_(capacityBytes, 0u) {}

    void Reset() noexcept {
        offset_ = 0;
    }

    void* AllocateBytes(size_t sizeBytes, size_t alignment = 16) noexcept {
        if (sizeBytes == 0) return nullptr;
        const size_t mask = (alignment > 0) ? (alignment - 1) : 0;
        const size_t alignedOffset = (offset_ + mask) & ~mask;
        if (alignedOffset + sizeBytes > buffer_.size()) {
            return nullptr;
        }
        void* ptr = buffer_.data() + alignedOffset;
        offset_ = alignedOffset + sizeBytes;
        return ptr;
    }

    template <typename T, typename... Args>
    T* Construct(Args&&... args) {
        void* mem = AllocateBytes(sizeof(T), alignof(T));
        if (!mem) return nullptr;
        return ::new (mem) T(std::forward<Args>(args)...);
    }

    template <typename T>
    T* AllocateArray(size_t count) noexcept {
        if (count == 0) return nullptr;
        return static_cast<T*>(AllocateBytes(sizeof(T) * count, alignof(T)));
    }

    size_t GetUsedBytes() const noexcept { return offset_; }
    size_t GetCapacityBytes() const noexcept { return buffer_.size(); }

private:
    std::vector<u8> buffer_;
    size_t offset_ = 0;
};

inline FrameAllocator& GetGlobalFrameAllocator() noexcept {
    static FrameAllocator s_frameAllocator;
    return s_frameAllocator;
}

} // namespace StrataEngine::Memory
