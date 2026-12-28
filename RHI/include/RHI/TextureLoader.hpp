#pragma once

#include "Core/PathResolver.hpp"
#include "Core/Types.hpp"
#include "RHI/Device.hpp"
#include "RHI/Resources.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <wincodec.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(STRATA_HAS_BASISU) && STRATA_HAS_BASISU
#include <basisu/transcoder/basisu_transcoder.h>
#endif

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace StrataEngine::RHI {

struct LoadedTexture2D {
    Handle           textureHandle;
    DescriptorHandle srv;
    u32              width         = 0;
    u32              height        = 0;
    f32              bottomPadNorm = 0.0f; // Whole-sheet transparent margin below lowest opaque pixel
    std::vector<u8>  alphaMask;            // 1 byte/pixel for exact UV-rect foot grounding (sprite sheets)

    bool Valid() const noexcept { return textureHandle.Valid() && srv.Valid(); }
};

class TextureLoader {
public:
    static TextureLoader& Get() noexcept {
        static TextureLoader instance;
        return instance;
    }

    ~TextureLoader() = default; // Shutdown() must be called explicitly before GpuDevice::Shutdown()

    void Shutdown() noexcept {
        auto& gpu = GpuDevice::Get();
        if (gpu.GetDevice()) {
            gpu.WaitForGPU();
        }
        for (auto& [path, tex] : cache_) {
            DestroyLoadedTexture(tex);
        }
        cache_.clear();
        for (auto& [path, tex] : hdrCache_) {
            DestroyLoadedTexture(tex);
        }
        hdrCache_.clear();
        DestroyLoadedTexture(defaultWhite_);
        DestroyLoadedTexture(defaultNormal_);
        DestroyLoadedTexture(defaultBlackHdr_);

        if (uploadCmdList_)   { uploadCmdList_->Release();   uploadCmdList_   = nullptr; }
        if (uploadAllocator_) { uploadAllocator_->Release(); uploadAllocator_ = nullptr; }
        if (wicFactory_)      { wicFactory_->Release();      wicFactory_      = nullptr; }
    }

    DescriptorHandle GetDefaultWhiteSrv() noexcept {
        if (!defaultWhite_.Valid()) {
            const u8 whitePx[4] = { 255, 255, 255, 255 };
            defaultWhite_ = CreateTextureFromRGBA8(whitePx, 1, 1);
        }
        return defaultWhite_.srv;
    }

    DescriptorHandle GetDefaultNormalSrv() noexcept {
        if (!defaultNormal_.Valid()) {
            const u8 flatNormalPx[4] = { 128, 128, 255, 255 };
            defaultNormal_ = CreateTextureFromRGBA8(flatNormalPx, 1, 1);
        }
        return defaultNormal_.srv;
    }

    DescriptorHandle GetDefaultBlackHdrSrv() noexcept {
        if (!defaultBlackHdr_.Valid()) {
            const std::vector<f32> blackPx = { 0.0f, 0.0f, 0.0f, 1.0f };
            defaultBlackHdr_ = CreateHdrTextureWithMips(blackPx, 1, 1);
        }
        return defaultBlackHdr_.srv;
    }

    bool IsCached(const std::string& path) const noexcept {
        return path.empty() || cache_.find(path) != cache_.end();
    }

    // Remove previously failed sentinel entries so Undo/Redo/Scene reloads can retry resolution.
    void EvictFailed() noexcept {
        for (auto it = cache_.begin(); it != cache_.end(); ) {
            if (!it->second.Valid()) it = cache_.erase(it);
            else ++it;
        }
    }

    void PrewarmDefaults() noexcept {
        (void)GetDefaultWhiteSrv();
        (void)GetDefaultNormalSrv();
        (void)GetDefaultBlackHdrSrv();
    }

    DescriptorHandle GetOrLoadSrv(const std::string& path, bool isNormalMap = false) noexcept {
        if (path.empty()) {
            return isNormalMap ? GetDefaultNormalSrv() : GetDefaultWhiteSrv();
        }

        auto it = cache_.find(path);
        if (it != cache_.end()) {
            return it->second.Valid() ? it->second.srv : (isNormalMap ? GetDefaultNormalSrv() : GetDefaultWhiteSrv());
        }

        std::string resolvedPath = path;
        {
            std::error_code ec;
            std::filesystem::path p(path);
            if (!std::filesystem::exists(p, ec)) {
                auto pExe = Core::PathResolver::GetExecutableDir() / p;
                auto pRoot = Core::PathResolver::GetProjectRoot() / p;
                auto pEngine = Core::PathResolver::GetEngineRoot() / p;
                if (std::filesystem::exists(pExe, ec)) resolvedPath = pExe.string();
                else if (std::filesystem::exists(pRoot, ec)) resolvedPath = pRoot.string();
                else if (std::filesystem::exists(pEngine, ec)) resolvedPath = pEngine.string();
                else if (const auto fname = p.filename(); !fname.empty()) {
                    const std::filesystem::path fallbacks[] = {
                        Core::PathResolver::GetProjectRoot() / "Textures" / fname,
                        Core::PathResolver::GetProjectRoot() / "textures" / fname,
                        Core::PathResolver::GetProjectRoot() / "maps" / fname,
                        Core::PathResolver::GetEngineRoot()  / "Content" / "Textures" / fname,
                        Core::PathResolver::GetEngineRoot()  / "Content" / "textures" / fname
                    };
                    for (const auto& fb : fallbacks) {
                        if (std::filesystem::exists(fb, ec)) {
                            resolvedPath = fb.string();
                            break;
                        }
                    }
                }
            }
        }
        LoadedTexture2D loaded = LoadFromFile(resolvedPath);
        // Always cache (including invalid sentinel) so missing paths never stall every frame on disk/WIC!
        cache_[path] = loaded;
        return loaded.Valid() ? loaded.srv : (isNormalMap ? GetDefaultNormalSrv() : GetDefaultWhiteSrv());
    }

    bool GetTextureSize(const std::string& path, u32& outW, u32& outH) const noexcept {
        if (path.empty()) return false;
        auto it = cache_.find(path);
        if (it == cache_.end() || !it->second.Valid()) return false;
        outW = it->second.width;
        outH = it->second.height;
        return outW > 0u && outH > 0u;
    }

    f32 GetBottomPadNorm(const std::string& path) const noexcept {
        if (path.empty()) return 0.0f;
        auto it = cache_.find(path);
        return (it != cache_.end() && it->second.Valid()) ? it->second.bottomPadNorm : 0.0f;
    }

    // Exact transparent bottom margin inside a specific sprite-sheet UV rect [uvMin..uvMax]
    f32 GetBottomPadForUV(const std::string& path, const Vec2& uvMin, const Vec2& uvMax) const noexcept {
        if (path.empty()) return 0.0f;
        auto it = cache_.find(path);
        if (it == cache_.end() || !it->second.Valid()) return 0.0f;
        const auto& tex = it->second;
        if (tex.alphaMask.empty() || tex.width == 0 || tex.height == 0) return tex.bottomPadNorm;

        const u32 x0 = static_cast<u32>(std::clamp(uvMin.x, 0.0f, 1.0f) * static_cast<f32>(tex.width));
        const u32 x1 = std::max(x0 + 1u, std::min(tex.width, static_cast<u32>(std::ceil(std::clamp(uvMax.x, 0.0f, 1.0f) * static_cast<f32>(tex.width)))));
        const u32 y0 = static_cast<u32>(std::clamp(uvMin.y, 0.0f, 1.0f) * static_cast<f32>(tex.height));
        const u32 y1 = std::max(y0 + 1u, std::min(tex.height, static_cast<u32>(std::ceil(std::clamp(uvMax.y, 0.0f, 1.0f) * static_cast<f32>(tex.height)))));
        const u32 cellH = y1 - y0;
        if (cellH <= 1u) return 0.0f;

        u32 maxOpaqueY = y0;
        bool anyOpaque = false;
        for (u32 y = y0; y < y1; ++y) {
            const u8* row = tex.alphaMask.data() + static_cast<size_t>(y) * tex.width;
            for (u32 x = x0; x < x1; ++x) {
                if (row[x] > 64u) {
                    maxOpaqueY = y;
                    anyOpaque = true;
                    break;
                }
            }
        }
        if (!anyOpaque || maxOpaqueY + 1u >= y1) return 0.0f;
        return std::clamp(static_cast<f32>(y1 - 1u - maxOpaqueY) / static_cast<f32>(cellH), 0.0f, 0.48f);
    }

    DescriptorHandle GetOrLoadHdrSrv(const std::string& path) noexcept {
        if (path.empty()) {
            return GetDefaultBlackHdrSrv();
        }

        auto it = hdrCache_.find(path);
        if (it != hdrCache_.end()) {
            return it->second.Valid() ? it->second.srv : GetDefaultBlackHdrSrv();
        }

        u32 w = 0, h = 0;
        std::vector<f32> rgba;
        LoadedTexture2D loaded{};
        if (DecodeRadianceHdr(path, w, h, rgba)) {
            loaded = CreateHdrTextureWithMips(rgba, w, h);
        }
        if (loaded.Valid()) {
            hdrCache_[path] = loaded;
        }
        return loaded.Valid() ? loaded.srv : GetDefaultBlackHdrSrv();
    }

private:
    TextureLoader() = default;
    TextureLoader(const TextureLoader&) = delete;
    TextureLoader& operator=(const TextureLoader&) = delete;

    static void DestroyLoadedTexture(LoadedTexture2D& tex) noexcept {
        auto& gpu = GpuDevice::Get();
        if (tex.srv.Valid()) {
            gpu.FreeCbvSrvUav(tex.srv.cpuPtr);
            tex.srv = {};
        }
        if (tex.textureHandle.Valid()) {
            gpu.DestroyTexture(tex.textureHandle);
            tex.textureHandle = {};
        }
        tex.width = 0;
        tex.height = 0;
    }

    static u16 FloatToHalf(f32 f) noexcept {
        if (!std::isfinite(f) || f <= 0.0f) return 0u;
        if (f > 65504.0f) f = 65504.0f;
        u32 bits = 0;
        std::memcpy(&bits, &f, sizeof(u32));
        u32 sign = (bits >> 16) & 0x8000u;
        i32 exp  = static_cast<i32>((bits >> 23) & 0xFFu) - 127 + 15;
        u32 mant = (bits >> 13) & 0x03FFu;
        if (exp <= 0) return 0u;
        if (exp >= 31) return static_cast<u16>(sign | 0x7BFFu);
        return static_cast<u16>(sign | (static_cast<u32>(exp) << 10) | mant);
    }

    static bool DecodeRadianceHdr(const std::string& path, u32& outW, u32& outH, std::vector<f32>& outRgba) noexcept {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) return false;

        std::string line;
        bool hasHeader = false;
        while (std::getline(file, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!hasHeader) {
                if (line.rfind("#?", 0) != 0) return false;
                hasHeader = true;
            }
            if (line.empty()) break;
        }
        if (!hasHeader) return false;

        if (!std::getline(file, line)) return false;
        if (!line.empty() && line.back() == '\r') line.pop_back();

        int h = 0, w = 0;
        if (std::sscanf(line.c_str(), "-Y %d +X %d", &h, &w) != 2 &&
            std::sscanf(line.c_str(), "+Y %d +X %d", &h, &w) != 2) {
            return false;
        }
        if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return false;

        outW = static_cast<u32>(w);
        outH = static_cast<u32>(h);
        outRgba.assign(static_cast<size_t>(outW) * outH * 4u, 0.0f);

        std::vector<u8> scanline(static_cast<size_t>(outW) * 4u);
        for (u32 y = 0; y < outH; ++y) {
            u8 hdr[4] = {};
            if (!file.read(reinterpret_cast<char*>(hdr), 4)) return false;

            const bool isNewRle = (hdr[0] == 2 && hdr[1] == 2 && (hdr[2] & 0x80) == 0 &&
                                   ((static_cast<u32>(hdr[2]) << 8) | hdr[3]) == outW);

            if (isNewRle) {
                for (u32 c = 0; c < 4; ++c) {
                    u32 x = 0;
                    while (x < outW) {
                        u8 code = 0;
                        if (!file.read(reinterpret_cast<char*>(&code), 1)) return false;
                        if (code > 128) {
                            u32 count = static_cast<u32>(code - 128);
                            u8 val = 0;
                            if (!file.read(reinterpret_cast<char*>(&val), 1)) return false;
                            for (u32 k = 0; k < count && x < outW; ++k, ++x) {
                                scanline[static_cast<size_t>(x) * 4u + c] = val;
                            }
                        } else {
                            u32 count = static_cast<u32>(code);
                            for (u32 k = 0; k < count && x < outW; ++k, ++x) {
                                u8 val = 0;
                                if (!file.read(reinterpret_cast<char*>(&val), 1)) return false;
                                scanline[static_cast<size_t>(x) * 4u + c] = val;
                            }
                        }
                    }
                }
            } else {
                scanline[0] = hdr[0];
                scanline[1] = hdr[1];
                scanline[2] = hdr[2];
                scanline[3] = hdr[3];
                if (outW > 1) {
                    if (!file.read(reinterpret_cast<char*>(scanline.data() + 4), static_cast<std::streamsize>(outW - 1) * 4)) {
                        return false;
                    }
                }
            }

            f32* dstRow = outRgba.data() + static_cast<size_t>(y) * outW * 4u;
            for (u32 x = 0; x < outW; ++x) {
                const u8 r = scanline[static_cast<size_t>(x) * 4u + 0];
                const u8 g = scanline[static_cast<size_t>(x) * 4u + 1];
                const u8 b = scanline[static_cast<size_t>(x) * 4u + 2];
                const u8 e = scanline[static_cast<size_t>(x) * 4u + 3];
                if (e > 0) {
                    const f32 sc = std::ldexp(1.0f, static_cast<int>(e) - 136);
                    dstRow[x * 4u + 0] = std::clamp((static_cast<f32>(r) + 0.5f) * sc, 0.0f, 65504.0f);
                    dstRow[x * 4u + 1] = std::clamp((static_cast<f32>(g) + 0.5f) * sc, 0.0f, 65504.0f);
                    dstRow[x * 4u + 2] = std::clamp((static_cast<f32>(b) + 0.5f) * sc, 0.0f, 65504.0f);
                } else {
                    dstRow[x * 4u + 0] = 0.0f;
                    dstRow[x * 4u + 1] = 0.0f;
                    dstRow[x * 4u + 2] = 0.0f;
                }
                dstRow[x * 4u + 3] = 1.0f;
            }
        }
        return true;
    }

    bool EnsureUploadObjects() noexcept {
        auto* d3d = GpuDevice::Get().GetDevice();
        if (!d3d) return false;

        if (!uploadAllocator_) {
            if (FAILED(d3d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&uploadAllocator_)))) {
                return false;
            }
        }
        if (!uploadCmdList_) {
            if (FAILED(d3d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, uploadAllocator_, nullptr, IID_PPV_ARGS(&uploadCmdList_)))) {
                return false;
            }
            uploadCmdList_->Close();
        }
        return true;
    }

    bool EnsureWicFactory() noexcept {
        if (wicFactory_) return true;
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        HRESULT hr = CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&wicFactory_)
        );
        return SUCCEEDED(hr) && wicFactory_ != nullptr;
    }

    static std::wstring ToWide(const std::string& s) {
        if (s.empty()) return {};
        int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        if (len <= 0) return {};
        std::wstring out(static_cast<size_t>(len), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
        return out;
    }

    LoadedTexture2D LoadBasisOrKtx2(const std::string& path) noexcept {
#if defined(STRATA_HAS_BASISU) && STRATA_HAS_BASISU
        static bool s_basisuInited = false;
        if (!s_basisuInited) {
            basist::basisu_transcoder_init();
            s_basisuInited = true;
        }

        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file.is_open()) return {};
        const std::streamsize sz = file.tellg();
        if (sz <= 0) return {};
        std::vector<u8> bytes(static_cast<size_t>(sz));
        file.seekg(0, std::ios::beg);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), sz)) return {};

        std::string lower = path;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        u32 w = 0, h = 0;
        std::vector<u8> rgba;

        if (lower.size() >= 5 && lower.compare(lower.size() - 5, 5, ".ktx2") == 0) {
            basist::ktx2_transcoder ktx;
            if (!ktx.init(bytes.data(), static_cast<uint32_t>(bytes.size()))) return {};
            if (!ktx.start_transcoding()) return {};
            w = ktx.get_width();
            h = ktx.get_height();
            if (w == 0 || h == 0) return {};
            rgba.resize(static_cast<size_t>(w) * h * 4u);
            if (!ktx.transcode_image_level(0, 0, 0, rgba.data(), w * h, basist::transcoder_texture_format::cTFRGBA32)) {
                return {};
            }
        } else {
            basist::basisu_transcoder dec;
            if (!dec.validate_header(bytes.data(), static_cast<uint32_t>(bytes.size()))) return {};
            basist::basisu_image_info info{};
            if (!dec.get_image_info(bytes.data(), static_cast<uint32_t>(bytes.size()), info, 0)) return {};
            if (!dec.start_transcoding(bytes.data(), static_cast<uint32_t>(bytes.size()))) return {};
            w = info.m_width;
            h = info.m_height;
            if (w == 0 || h == 0) return {};
            rgba.resize(static_cast<size_t>(w) * h * 4u);
            if (!dec.transcode_image_level(bytes.data(), static_cast<uint32_t>(bytes.size()), 0, 0,
                                           rgba.data(), w * h, basist::transcoder_texture_format::cTFRGBA32)) {
                return {};
            }
        }

        return CreateTextureFromRGBA8(rgba.data(), w, h);
#else
        (void)path;
        return {};
#endif
    }

    LoadedTexture2D LoadTga(const std::string& path) noexcept {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file.is_open()) return {};
        const std::streamsize fileSz = file.tellg();
        if (fileSz < 18) return {};
        std::vector<u8> data(static_cast<size_t>(fileSz));
        file.seekg(0, std::ios::beg);
        if (!file.read(reinterpret_cast<char*>(data.data()), fileSz)) return {};

        const u8 idLen     = data[0];
        const u8 colorMap  = data[1];
        const u8 imgType   = data[2];
        const u16 w        = static_cast<u16>(data[12] | (data[13] << 8));
        const u16 h        = static_cast<u16>(data[14] | (data[15] << 8));
        const u8 bpp       = data[16];
        const u8 desc      = data[17];
        if (colorMap != 0 || w == 0 || h == 0 || (bpp != 24 && bpp != 32) || (imgType != 2 && imgType != 10)) {
            return {};
        }

        const size_t bytesPerPx = bpp / 8u;
        size_t offset = 18u + idLen;
        if (offset >= data.size()) return {};

        const size_t pxCount = static_cast<size_t>(w) * h;
        std::vector<u8> rgba(pxCount * 4u, 255u);
        auto writePx = [&](size_t idx, const u8* src) noexcept {
            rgba[idx * 4u + 0u] = src[2]; // R
            rgba[idx * 4u + 1u] = src[1]; // G
            rgba[idx * 4u + 2u] = src[0]; // B
            rgba[idx * 4u + 3u] = (bytesPerPx == 4u) ? src[3] : 255u;
        };

        if (imgType == 2) { // Uncompressed true-color
            if (offset + pxCount * bytesPerPx > data.size()) return {};
            for (size_t i = 0; i < pxCount; ++i) {
                writePx(i, data.data() + offset + i * bytesPerPx);
            }
        } else { // RLE true-color (imgType == 10)
            size_t i = 0;
            while (i < pxCount && offset < data.size()) {
                const u8 hdr = data[offset++];
                const size_t count = static_cast<size_t>(hdr & 0x7Fu) + 1u;
                if (hdr & 0x80u) {
                    if (offset + bytesPerPx > data.size()) break;
                    const u8* px = data.data() + offset;
                    offset += bytesPerPx;
                    for (size_t k = 0; k < count && i < pxCount; ++k, ++i) writePx(i, px);
                } else {
                    for (size_t k = 0; k < count && i < pxCount && offset + bytesPerPx <= data.size(); ++k, ++i) {
                        writePx(i, data.data() + offset);
                        offset += bytesPerPx;
                    }
                }
            }
        }

        const bool topDown = (desc & 0x20u) != 0u;
        if (!topDown) {
            const size_t rowBytes = static_cast<size_t>(w) * 4u;
            std::vector<u8> tmpRow(rowBytes);
            for (u32 y = 0; y < h / 2u; ++y) {
                u8* r0 = rgba.data() + static_cast<size_t>(y) * rowBytes;
                u8* r1 = rgba.data() + static_cast<size_t>(h - 1u - y) * rowBytes;
                std::memcpy(tmpRow.data(), r0, rowBytes);
                std::memcpy(r0, r1, rowBytes);
                std::memcpy(r1, tmpRow.data(), rowBytes);
            }
        }

        return CreateTextureFromRGBA8(rgba.data(), w, h);
    }

    LoadedTexture2D LoadFromFile(const std::string& path) noexcept {
        {
            std::string lower = path;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const bool isKtx2  = lower.size() >= 5 && lower.compare(lower.size() - 5, 5, ".ktx2") == 0;
            const bool isBasis = lower.size() >= 6 && lower.compare(lower.size() - 6, 6, ".basis") == 0;
            const bool isTga   = lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".tga") == 0;
            if (isKtx2 || isBasis) {
                return LoadBasisOrKtx2(path);
            }
            if (isTga) {
                return LoadTga(path);
            }
        }
        if (!EnsureWicFactory()) return {};

        const std::wstring wpath = ToWide(path);
        if (wpath.empty()) return {};

        IWICBitmapDecoder* decoder = nullptr;
        if (FAILED(wicFactory_->CreateDecoderFromFilename(wpath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder)) || !decoder) {
            return {};
        }

        IWICBitmapFrameDecode* frame = nullptr;
        if (FAILED(decoder->GetFrame(0, &frame)) || !frame) {
            decoder->Release();
            return {};
        }

        IWICFormatConverter* converter = nullptr;
        if (FAILED(wicFactory_->CreateFormatConverter(&converter)) || !converter) {
            frame->Release();
            decoder->Release();
            return {};
        }

        HRESULT hr = converter->Initialize(
            frame,
            GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0f,
            WICBitmapPaletteTypeCustom
        );

        LoadedTexture2D result{};
        if (SUCCEEDED(hr)) {
            UINT w = 0, h = 0;
            converter->GetSize(&w, &h);
            if (w > 0 && h > 0) {
                std::vector<u8> pixels(static_cast<size_t>(w) * h * 4u);
                if (SUCCEEDED(converter->CopyPixels(nullptr, w * 4u, static_cast<UINT>(pixels.size()), pixels.data()))) {
                    result = CreateTextureFromRGBA8(pixels.data(), w, h);
                    if (result.Valid() && h > 1u) {
                        // Store compact alpha mask for sprite sheets (<= 2048x2048) to ground multi-row sheets per UV rect
                        if (static_cast<u64>(w) * h <= 4194304ull) {
                            result.alphaMask.resize(static_cast<size_t>(w) * h);
                            for (size_t i = 0; i < result.alphaMask.size(); ++i) {
                                result.alphaMask[i] = pixels[i * 4u + 3u];
                            }
                        }
                        u32 maxOpaqueY = 0u;
                        bool anyOpaque = false;
                        for (u32 y = 0; y < h; ++y) {
                            const u8* row = pixels.data() + static_cast<size_t>(y) * w * 4u;
                            for (u32 x = 0; x < w; ++x) {
                                if (row[x * 4u + 3u] > 64u) {
                                    maxOpaqueY = y;
                                    anyOpaque = true;
                                    break;
                                }
                            }
                        }
                        if (anyOpaque && maxOpaqueY + 1u < h) {
                            const f32 pad = static_cast<f32>(h - 1u - maxOpaqueY) / static_cast<f32>(h);
                            result.bottomPadNorm = std::clamp(pad, 0.0f, 0.48f);
                        }
                    }
                }
            }
        }

        converter->Release();
        frame->Release();
        decoder->Release();
        return result;
    }

    LoadedTexture2D CreateHdrTextureWithMips(const std::vector<f32>& baseRgba, u32 width, u32 height) noexcept {
        LoadedTexture2D out{};
        if (baseRgba.empty() || width == 0 || height == 0 || !EnsureUploadObjects()) return out;

        auto& gpu   = GpuDevice::Get();
        auto* d3d   = gpu.GetDevice();
        auto* queue = gpu.GetCommandQueue();
        if (!d3d || !queue) return out;

        struct MipLevel {
            u32 width = 1;
            u32 height = 1;
            u32 rowPitch = 256;
            u64 offset = 0;
            std::vector<f32> pixels;
        };

        std::vector<MipLevel> mips;
        mips.push_back({ width, height, 0, 0, baseRgba });

        while (mips.back().width > 1u || mips.back().height > 1u) {
            const auto& prev = mips.back();
            MipLevel next{};
            next.width  = std::max(1u, prev.width / 2u);
            next.height = std::max(1u, prev.height / 2u);
            next.pixels.resize(static_cast<size_t>(next.width) * next.height * 4u);

            for (u32 y = 0; y < next.height; ++y) {
                const u32 sy0 = std::min(y * 2u,      prev.height - 1u);
                const u32 sy1 = std::min(y * 2u + 1u, prev.height - 1u);
                for (u32 x = 0; x < next.width; ++x) {
                    const u32 sx0 = std::min(x * 2u,      prev.width - 1u);
                    const u32 sx1 = std::min(x * 2u + 1u, prev.width - 1u);

                    const f32* p00 = &prev.pixels[(static_cast<size_t>(sy0) * prev.width + sx0) * 4u];
                    const f32* p10 = &prev.pixels[(static_cast<size_t>(sy0) * prev.width + sx1) * 4u];
                    const f32* p01 = &prev.pixels[(static_cast<size_t>(sy1) * prev.width + sx0) * 4u];
                    const f32* p11 = &prev.pixels[(static_cast<size_t>(sy1) * prev.width + sx1) * 4u];

                    f32* dst = &next.pixels[(static_cast<size_t>(y) * next.width + x) * 4u];
                    for (int c = 0; c < 3; ++c) {
                        dst[c] = 0.25f * (p00[c] + p10[c] + p01[c] + p11[c]);
                    }
                    dst[3] = 1.0f;
                }
            }
            mips.push_back(std::move(next));
        }

        const u16 mipCount = static_cast<u16>(mips.size());

        TextureDesc desc{};
        desc.width     = width;
        desc.height    = height;
        desc.mipLevels = mipCount;
        desc.format    = TextureFormat::RGBA16F;
        desc.usage     = TextureUsage::ShaderResource;
        Handle texHandle = gpu.CreateTexture(desc);
        if (!texHandle.Valid()) return out;

        const Texture* tex = gpu.GetTexture(texHandle);
        if (!tex || !tex->resource) {
            gpu.DestroyTexture(texHandle);
            return out;
        }

        u64 totalUploadBytes = 0;
        for (auto& m : mips) {
            totalUploadBytes = (totalUploadBytes + 511ull) & ~511ull;
            m.offset   = totalUploadBytes;
            m.rowPitch = (m.width * 8u + 255u) & ~255u;
            totalUploadBytes += static_cast<u64>(m.rowPitch) * m.height;
        }

        BufferDesc upDesc{};
        upDesc.size      = totalUploadBytes;
        upDesc.stride    = 1;
        upDesc.usage     = BufferUsage::Storage;
        upDesc.cpuAccess = CpuAccess::Write;
        Handle uploadBuf = gpu.CreateBuffer(upDesc);
        if (!uploadBuf.Valid()) {
            gpu.DestroyTexture(texHandle);
            return out;
        }

        if (u8* mapped = static_cast<u8*>(gpu.MapBuffer(uploadBuf))) {
            for (const auto& m : mips) {
                for (u32 y = 0; y < m.height; ++y) {
                    u16* dstRow = reinterpret_cast<u16*>(mapped + m.offset + static_cast<size_t>(y) * m.rowPitch);
                    const f32* srcRow = m.pixels.data() + static_cast<size_t>(y) * m.width * 4u;
                    for (u32 x = 0; x < m.width * 4u; ++x) {
                        dstRow[x] = FloatToHalf(srcRow[x]);
                    }
                }
            }
            gpu.UnmapBuffer(uploadBuf);
        }

        const Buffer* upRes = gpu.GetBuffer(uploadBuf);
        uploadAllocator_->Reset();
        uploadCmdList_->Reset(uploadAllocator_, nullptr);

        D3D12_RESOURCE_BARRIER toCopy{};
        toCopy.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toCopy.Transition.pResource   = tex->resource;
        toCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
        toCopy.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_DEST;
        toCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        uploadCmdList_->ResourceBarrier(1, &toCopy);

        for (u32 i = 0; i < mipCount; ++i) {
            D3D12_TEXTURE_COPY_LOCATION dstLoc{};
            dstLoc.pResource        = tex->resource;
            dstLoc.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dstLoc.SubresourceIndex = i;

            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource                          = upRes->resource;
            srcLoc.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            srcLoc.PlacedFootprint.Offset             = mips[i].offset;
            srcLoc.PlacedFootprint.Footprint.Format   = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srcLoc.PlacedFootprint.Footprint.Width    = mips[i].width;
            srcLoc.PlacedFootprint.Footprint.Height   = mips[i].height;
            srcLoc.PlacedFootprint.Footprint.Depth    = 1;
            srcLoc.PlacedFootprint.Footprint.RowPitch = mips[i].rowPitch;

            uploadCmdList_->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
        }

        D3D12_RESOURCE_BARRIER toSrv{};
        toSrv.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toSrv.Transition.pResource   = tex->resource;
        toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        toSrv.Transition.StateAfter  = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        uploadCmdList_->ResourceBarrier(1, &toSrv);

        uploadCmdList_->Close();
        ID3D12CommandList* lists[] = { uploadCmdList_ };
        queue->ExecuteCommandLists(1, lists);
        gpu.WaitForGPU();
        gpu.DestroyBuffer(uploadBuf);

        DescriptorHandle srv = gpu.AllocateCbvSrvUav();
        if (!srv.Valid()) {
            gpu.DestroyTexture(texHandle);
            return out;
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format                  = DXGI_FORMAT_R16G16B16A16_FLOAT;
        srvDesc.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2D.MipLevels     = mipCount;
        d3d->CreateShaderResourceView(tex->resource, &srvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(srv.cpuPtr) });

        out.textureHandle = texHandle;
        out.srv           = srv;
        out.width         = width;
        out.height        = height;
        return out;
    }

    LoadedTexture2D CreateTextureFromRGBA8(const u8* rgbaPixels, u32 width, u32 height) noexcept {
        LoadedTexture2D out{};
        if (!rgbaPixels || width == 0 || height == 0 || !EnsureUploadObjects()) return out;

        auto& gpu   = GpuDevice::Get();
        auto* d3d   = gpu.GetDevice();
        auto* queue = gpu.GetCommandQueue();
        if (!d3d || !queue) return out;

        TextureDesc desc{};
        desc.width     = width;
        desc.height    = height;
        desc.mipLevels = 1;
        desc.format    = TextureFormat::RGBA8;
        desc.usage     = TextureUsage::ShaderResource;
        Handle texHandle = gpu.CreateTexture(desc);
        if (!texHandle.Valid()) return out;

        const Texture* tex = gpu.GetTexture(texHandle);
        if (!tex || !tex->resource) {
            gpu.DestroyTexture(texHandle);
            return out;
        }

        const u32 srcRowPitch = width * 4u;
        const u32 dstRowPitch = (srcRowPitch + 255u) & ~255u;
        const u64 uploadSize  = static_cast<u64>(dstRowPitch) * height;

        BufferDesc upDesc{};
        upDesc.size      = uploadSize;
        upDesc.stride    = 1;
        upDesc.usage     = BufferUsage::Storage;
        upDesc.cpuAccess = CpuAccess::Write;
        Handle uploadBuf = gpu.CreateBuffer(upDesc);
        if (!uploadBuf.Valid()) {
            gpu.DestroyTexture(texHandle);
            return out;
        }

        if (u8* mapped = static_cast<u8*>(gpu.MapBuffer(uploadBuf))) {
            for (u32 y = 0; y < height; ++y) {
                std::memcpy(mapped + static_cast<size_t>(y) * dstRowPitch,
                            rgbaPixels + static_cast<size_t>(y) * srcRowPitch,
                            srcRowPitch);
            }
            gpu.UnmapBuffer(uploadBuf);
        }

        const Buffer* upRes = gpu.GetBuffer(uploadBuf);
        uploadAllocator_->Reset();
        uploadCmdList_->Reset(uploadAllocator_, nullptr);

        D3D12_RESOURCE_BARRIER toCopy{};
        toCopy.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toCopy.Transition.pResource   = tex->resource;
        toCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
        toCopy.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_DEST;
        toCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        uploadCmdList_->ResourceBarrier(1, &toCopy);

        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource        = tex->resource;
        dstLoc.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dstLoc.SubresourceIndex = 0;

        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource                          = upRes->resource;
        srcLoc.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        srcLoc.PlacedFootprint.Offset             = 0;
        srcLoc.PlacedFootprint.Footprint.Format   = DXGI_FORMAT_R8G8B8A8_UNORM;
        srcLoc.PlacedFootprint.Footprint.Width    = width;
        srcLoc.PlacedFootprint.Footprint.Height   = height;
        srcLoc.PlacedFootprint.Footprint.Depth    = 1;
        srcLoc.PlacedFootprint.Footprint.RowPitch = dstRowPitch;

        uploadCmdList_->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

        D3D12_RESOURCE_BARRIER toSrv{};
        toSrv.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toSrv.Transition.pResource   = tex->resource;
        toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        toSrv.Transition.StateAfter  = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        uploadCmdList_->ResourceBarrier(1, &toSrv);

        uploadCmdList_->Close();
        ID3D12CommandList* lists[] = { uploadCmdList_ };
        queue->ExecuteCommandLists(1, lists);
        gpu.WaitForGPU();
        gpu.DestroyBuffer(uploadBuf);

        DescriptorHandle srv = gpu.AllocateCbvSrvUav();
        if (!srv.Valid()) {
            gpu.DestroyTexture(texHandle);
            return out;
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
        srvDesc.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2D.MipLevels     = 1;
        d3d->CreateShaderResourceView(tex->resource, &srvDesc, D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(srv.cpuPtr) });

        out.textureHandle = texHandle;
        out.srv           = srv;
        out.width         = width;
        out.height        = height;
        return out;
    }

    IWICImagingFactory*        wicFactory_      = nullptr;
    ID3D12CommandAllocator*    uploadAllocator_ = nullptr;
    ID3D12GraphicsCommandList* uploadCmdList_   = nullptr;

    LoadedTexture2D defaultWhite_;
    LoadedTexture2D defaultNormal_;
    LoadedTexture2D defaultBlackHdr_;
    std::unordered_map<std::string, LoadedTexture2D> cache_;
    std::unordered_map<std::string, LoadedTexture2D> hdrCache_;
};

} // namespace StrataEngine::RHI