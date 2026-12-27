#pragma once

#include "Core/Types.hpp"
#include <d3d12.h>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4100)
#endif
#include <Effekseer.h>
#include <EffekseerRendererDX12.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#endif

namespace StrataEngine::Renderer {

class EffekseerRuntime {
public:
    static EffekseerRuntime& Get() noexcept {
        static EffekseerRuntime instance;
        return instance;
    }

    static constexpr bool IsCompiledIn() noexcept {
#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
        return true;
#else
        return false;
#endif
    }

    bool IsInitialized() const noexcept { return initialized_; }

    bool Initialize(ID3D12Device* device,
                    ID3D12CommandQueue* queue,
                    i32 swapBufferCount = 3,
                    DXGI_FORMAT rtFormat = DXGI_FORMAT_R16G16B16A16_FLOAT,
                    DXGI_FORMAT depthFormat = DXGI_FORMAT_D32_FLOAT,
                    i32 maxSprites = 4096) noexcept {
        if (initialized_) return true;
#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
        if (!device || !queue) return false;
        graphicsDevice_ = EffekseerRendererDX12::CreateGraphicsDevice(device, queue, swapBufferCount);
        if (graphicsDevice_ == nullptr) return false;

        DXGI_FORMAT formats[1] = { rtFormat };
        renderer_ = EffekseerRendererDX12::Create(
            graphicsDevice_, formats, 1, depthFormat, false, maxSprites);
        if (renderer_ == nullptr) return false;

        manager_ = Effekseer::Manager::Create(maxSprites);
        if (manager_ == nullptr) return false;

        manager_->SetSpriteRenderer(renderer_->CreateSpriteRenderer());
        manager_->SetRibbonRenderer(renderer_->CreateRibbonRenderer());
        manager_->SetRingRenderer(renderer_->CreateRingRenderer());
        manager_->SetTrackRenderer(renderer_->CreateTrackRenderer());
        manager_->SetModelRenderer(renderer_->CreateModelRenderer());
        manager_->SetTextureLoader(renderer_->CreateTextureLoader());
        manager_->SetModelLoader(renderer_->CreateModelLoader());
        manager_->SetMaterialLoader(renderer_->CreateMaterialLoader());
        manager_->SetCurveLoader(Effekseer::MakeRefPtr<Effekseer::CurveLoader>());

        sfMemoryPool_ = EffekseerRenderer::CreateSingleFrameMemoryPool(graphicsDevice_);
        commandList_  = EffekseerRenderer::CreateCommandList(graphicsDevice_, sfMemoryPool_);
        initialized_  = (sfMemoryPool_ != nullptr && commandList_ != nullptr);
        return initialized_;
#else
        (void)device; (void)queue; (void)swapBufferCount;
        (void)rtFormat; (void)depthFormat; (void)maxSprites;
        return false;
#endif
    }

    void Shutdown() noexcept {
#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
        if (manager_ != nullptr) {
            manager_->StopAllEffects();
        }
        effects_.clear();
        commandList_.Reset();
        sfMemoryPool_.Reset();
        manager_.Reset();
        renderer_.Reset();
        graphicsDevice_.Reset();
#endif
        initialized_ = false;
    }

    bool LoadEffect(const std::string& utf8Path) noexcept {
#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
        if (!initialized_ || manager_ == nullptr || utf8Path.empty()) return false;
        if (effects_.find(utf8Path) != effects_.end()) return true;

        std::u16string u16;
        u16.reserve(utf8Path.size());
        for (unsigned char c : utf8Path) {
            u16.push_back(static_cast<char16_t>(c));
        }
        auto eff = Effekseer::Effect::Create(manager_, u16.c_str());
        if (eff == nullptr) return false;
        effects_[utf8Path] = eff;
        return true;
#else
        (void)utf8Path;
        return false;
#endif
    }

    i32 PlayEffect(const std::string& utf8Path, const Vec3& position, const Vec3& scale = Vec3(1.0f, 1.0f, 1.0f)) noexcept {
#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
        if (!LoadEffect(utf8Path)) return -1;
        auto it = effects_.find(utf8Path);
        if (it == effects_.end() || it->second == nullptr) return -1;
        Effekseer::Handle h = manager_->Play(it->second, position.x, position.y, position.z);
        manager_->SetScale(h, scale.x, scale.y, scale.z);
        return static_cast<i32>(h);
#else
        (void)utf8Path; (void)position; (void)scale;
        return -1;
#endif
    }

    void StopAll() noexcept {
#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
        if (manager_ != nullptr) manager_->StopAllEffects();
#endif
    }

    void Update(f32 dt) noexcept {
#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
        if (!initialized_ || manager_ == nullptr) return;
        manager_->Update(dt * 60.0f);
#else
        (void)dt;
#endif
    }

    void Render(ID3D12GraphicsCommandList* cmdList, const Mat4& view, const Mat4& proj) noexcept {
#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
        if (!initialized_ || !cmdList || manager_ == nullptr || renderer_ == nullptr) return;
        if (manager_->GetTotalInstanceCount() <= 0) return;

        sfMemoryPool_->NewFrame();
        EffekseerRendererDX12::BeginCommandList(commandList_, cmdList);
        renderer_->SetCommandList(commandList_);

        Effekseer::Matrix44 eView{}, eProj{};
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) {
                eView.Values[c][r] = view.m[c * 4 + r];
                eProj.Values[c][r] = proj.m[c * 4 + r];
            }
        }
        renderer_->SetCameraMatrix(eView);
        renderer_->SetProjectionMatrix(eProj);

        renderer_->BeginRendering();
        manager_->Draw();
        renderer_->EndRendering();

        renderer_->SetCommandList(nullptr);
        EffekseerRendererDX12::EndCommandList(commandList_);
#else
        (void)cmdList; (void)view; (void)proj;
#endif
    }

    i32 GetActiveInstanceCount() const noexcept {
#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
        return (initialized_ && manager_ != nullptr) ? manager_->GetTotalInstanceCount() : 0;
#else
        return 0;
#endif
    }

private:
    EffekseerRuntime() = default;
    ~EffekseerRuntime() { Shutdown(); }

    bool initialized_ = false;
#if defined(STRATA_HAS_EFFEKSEER) && STRATA_HAS_EFFEKSEER
    Effekseer::Backend::GraphicsDeviceRef               graphicsDevice_;
    EffekseerRenderer::RendererRef                      renderer_;
    Effekseer::ManagerRef                               manager_;
    Effekseer::RefPtr<EffekseerRenderer::SingleFrameMemoryPool> sfMemoryPool_;
    Effekseer::RefPtr<EffekseerRenderer::CommandList>   commandList_;
    std::unordered_map<std::string, Effekseer::EffectRef> effects_;
#endif
};

} // namespace StrataEngine::Renderer
