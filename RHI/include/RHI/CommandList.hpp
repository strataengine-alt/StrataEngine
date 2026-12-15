#pragma once

#include "RHI/Resources.hpp"

struct ID3D12GraphicsCommandList;

namespace StrataEngine::RHI {

class CommandList {
public:
    explicit CommandList(ID3D12GraphicsCommandList* native = nullptr) noexcept : native_(native) {}
    ID3D12GraphicsCommandList* GetNative() const noexcept { return native_; }
    bool Valid() const noexcept { return native_ != nullptr; }

private:
    ID3D12GraphicsCommandList* native_ = nullptr;
};

} // namespace StrataEngine::RHI
