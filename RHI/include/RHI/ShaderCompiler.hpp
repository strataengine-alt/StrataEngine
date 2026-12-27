#pragma once

#include "Core/PathResolver.hpp"
#include "Core/StrataCompat.hpp"
#include "Core/Types.hpp"

#include <Windows.h>
#include <d3dcompiler.h>

#if defined(__has_include)
#if __has_include(<dxcapi.h>)
#include <dxcapi.h>
#define STRATA_HAS_DXC_HEADER 1
#else
#define STRATA_HAS_DXC_HEADER 0
#endif
#else
#define STRATA_HAS_DXC_HEADER 0
#endif

#if defined(STRATA_HAS_SLANG) && STRATA_HAS_SLANG
#include <slang.h>
#include <slang-com-ptr.h>
#endif

#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace StrataEngine::RHI {

enum class ShaderStage : u8 {
    Vertex  = 0,
    Pixel   = 1,
    Compute = 2,
    Mesh    = 3,
    Amplification = 4
};

enum class ShaderTarget : u8 {
    DXIL  = 0, // DirectX 12
    SPIRV = 1, // Vulkan 1.3
    WGSL  = 2, // WebGPU
    MSL   = 3  // Apple Metal
};

struct ShaderCompileDesc {
    std::string sourceCode;
    std::string sourceName  = "inline.hlsl";
    std::string entryPoint  = "main";
    std::string targetProfile; // Si está vacío, se deduce según stage + SM (6_0 con DXC, 5_0 con FXC)
    ShaderStage  stage       = ShaderStage::Pixel;
    ShaderTarget target      = ShaderTarget::DXIL;
    bool         preferDxc   = true;
    bool         useDiskCache = true;
    bool         enableDebug =
#if STRATA_DEBUG
        true;
#else
        false;
#endif
    std::vector<std::string> includeDirs;
    std::vector<std::pair<std::string, std::string>> defines;
};

struct ShaderCompileResult {
    std::vector<u8> bytecode;
    std::string     errorMessage;
    bool            usedDxc       = false;
    bool            fromDiskCache = false;
    ShaderTarget    target        = ShaderTarget::DXIL;

    bool Valid() const noexcept { return !bytecode.empty(); }
    const void* Data() const noexcept { return bytecode.empty() ? nullptr : bytecode.data(); }
    size_t Size() const noexcept { return bytecode.size(); }
};

class ShaderCompiler {
public:
    static ShaderCompiler& Get() noexcept {
        static ShaderCompiler instance;
        return instance;
    }

    ~ShaderCompiler() { Shutdown(); }

    bool Initialize() noexcept {
        if (initialized_) return true;
        initialized_ = true;

#if STRATA_HAS_DXC_HEADER
        dxcModule_ = LoadLibraryW(L"dxcompiler.dll");
        if (!dxcModule_) {
            // Intentar cargar desde rutas comunes del Windows SDK si no está junto al .exe
            const wchar_t* fallbackPaths[] = {
                L"dxcompiler.dll",
                L"C:\\Program Files (x86)\\Windows Kits\\10\\bin\\10.0.26100.0\\x64\\dxcompiler.dll",
                L"C:\\Program Files (x86)\\Windows Kits\\10\\bin\\10.0.22621.0\\x64\\dxcompiler.dll",
                L"C:\\Program Files (x86)\\Windows Kits\\10\\bin\\10.0.19041.0\\x64\\dxcompiler.dll"
            };
            for (const wchar_t* path : fallbackPaths) {
                dxcModule_ = LoadLibraryW(path);
                if (dxcModule_) break;
            }
        }

        if (dxcModule_) {
            auto createInstance = reinterpret_cast<DxcCreateInstanceProc>(
                GetProcAddress(dxcModule_, "DxcCreateInstance"));
            if (createInstance) {
                HRESULT hr1 = createInstance(CLSID_DxcUtils, IID_PPV_ARGS(&dxcUtils_));
                HRESULT hr2 = createInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&dxcCompiler_));
                if (SUCCEEDED(hr1) && SUCCEEDED(hr2) && dxcUtils_ && dxcCompiler_) {
                    dxcUtils_->CreateDefaultIncludeHandler(&dxcIncludeHandler_);
                    dxcAvailable_ = true;
                } else {
                    ReleaseDxcInterfaces();
                }
            }
        }
#endif
        return true;
    }

    void Shutdown() noexcept {
#if STRATA_HAS_DXC_HEADER
        ReleaseDxcInterfaces();
        if (dxcModule_) {
            FreeLibrary(dxcModule_);
            dxcModule_ = nullptr;
        }
#endif
        dxcAvailable_ = false;
        initialized_  = false;
    }

    bool IsDxcAvailable() noexcept {
        if (!initialized_) Initialize();
        return dxcAvailable_;
    }

    static constexpr bool IsSlangAvailable() noexcept {
#if defined(STRATA_HAS_SLANG) && STRATA_HAS_SLANG
        return true;
#else
        return false;
#endif
    }

    const char* GetBackendName() noexcept {
        if constexpr (IsSlangAvailable()) {
            return IsDxcAvailable()
                ? "Slang + DXC (DXIL / SPIR-V / WGSL / MSL)"
                : "Slang + FXC (DXIL / SPIR-V / WGSL / MSL)";
        } else {
            return IsDxcAvailable() ? "DXC (HLSL 2021 -> DXIL + SPIR-V)" : "FXC / D3DCompile (SM 5.0 Fallback)";
        }
    }

    u32 GetCacheHits() const noexcept   { return cacheHits_; }
    u32 GetCacheMisses() const noexcept { return cacheMisses_; }

    ShaderCompileResult CompileFromFile(const std::string& filePath, ShaderCompileDesc desc) noexcept {
        ShaderCompileResult res{};
        std::ifstream file(filePath, std::ios::in | std::ios::binary);
        if (!file.is_open()) {
            res.errorMessage = "No se pudo abrir el archivo shader: " + filePath;
            return res;
        }
        std::ostringstream ss;
        ss << file.rdbuf();
        desc.sourceCode = ss.str();
        desc.sourceName = filePath;

        std::filesystem::path p(filePath);
        if (p.has_parent_path()) {
            desc.includeDirs.push_back(p.parent_path().string());
        }
        return CompileFromSource(desc);
    }

    ShaderCompileResult CompileFromFileOrFallback(const std::string& relativeShaderFilename, const char* fallbackHlsl, ShaderCompileDesc desc) noexcept {
        namespace fs = std::filesystem;
        const fs::path externalPath = Core::PathResolver::GetShadersDir() / relativeShaderFilename;
        std::error_code ec;
        if (fs::exists(externalPath, ec) && fs::is_regular_file(externalPath, ec)) {
            ShaderCompileResult extRes = CompileFromFile(externalPath.string(), desc);
            if (extRes.Valid()) return extRes;
            // Graceful fallback: if external file has a syntax error during editing, fall back only if caller wants or preserve error
            if (fallbackHlsl && fallbackHlsl[0] != '\0') {
                std::string err = extRes.errorMessage;
                desc.sourceCode = fallbackHlsl;
                desc.sourceName = relativeShaderFilename;
                ShaderCompileResult fb = CompileFromSource(desc);
                if (fb.Valid()) {
                    fb.errorMessage = err;
                    return fb;
                }
            }
            return extRes;
        }
        desc.sourceCode = fallbackHlsl ? fallbackHlsl : "";
        desc.sourceName = relativeShaderFilename;
        return CompileFromSource(desc);
    }

    ShaderCompileResult CompileFromSource(const ShaderCompileDesc& desc) noexcept {
        if (!initialized_) Initialize();

        // Check content-addressed disk cache (.dxil / .spv)
        std::filesystem::path cachePath;
        if (desc.useDiskCache && !desc.sourceCode.empty()) {
            cachePath = BuildCacheFilePath(desc);
            ShaderCompileResult cached{};
            if (TryReadCacheFile(cachePath, desc.target, cached)) {
                cacheHits_++;
                return cached;
            }
        }

        ShaderCompileResult res{};
        const bool isSlangSource = desc.sourceName.size() >= 6 &&
            desc.sourceName.compare(desc.sourceName.size() - 6, 6, ".slang") == 0;
        const bool needSlangTarget = (desc.target == ShaderTarget::WGSL || desc.target == ShaderTarget::MSL);
        if (isSlangSource || needSlangTarget) {
            res = CompileWithSlang(desc);
            if (res.Valid()) {
                cacheMisses_++;
                if (desc.useDiskCache && !cachePath.empty()) {
                    WriteCacheFile(cachePath, res.bytecode);
                }
            }
            return res;
        }

        const bool needSpirv = (desc.target == ShaderTarget::SPIRV);
        const bool forceFxc = !needSpirv && (!desc.preferDxc ||
            (!desc.targetProfile.empty() && desc.targetProfile.find("_5_") != std::string::npos));

#if STRATA_HAS_DXC_HEADER
        if (dxcAvailable_ && !forceFxc) {
            res = CompileWithDxc(desc);
            if (!res.Valid() && !needSpirv && (desc.targetProfile.empty() || desc.targetProfile.find("_6_") == std::string::npos)) {
                ShaderCompileResult fxcRes = CompileWithFxc(desc);
                if (fxcRes.Valid()) res = std::move(fxcRes);
            }
        } else if (needSpirv) {
            res.errorMessage = "SPIR-V compilation requires dxcompiler.dll (DXC).";
            return res;
        } else {
            res = CompileWithFxc(desc);
        }
#else
        if (needSpirv) {
            res.errorMessage = "SPIR-V compilation requires dxcapi.h + dxcompiler.dll.";
            return res;
        }
        res = CompileWithFxc(desc);
#endif

        if (res.Valid()) {
            cacheMisses_++;
            if (desc.useDiskCache && !cachePath.empty()) {
                WriteCacheFile(cachePath, res.bytecode);
            }
        }
        return res;
    }

private:
    ShaderCompiler() = default;
    ShaderCompiler(const ShaderCompiler&) = delete;
    ShaderCompiler& operator=(const ShaderCompiler&) = delete;

    static u64 HashCompileKey(const ShaderCompileDesc& desc, bool dxcActive) noexcept {
        u64 h = 14695981039346656037ull;
        auto mix = [&](const void* data, size_t len) noexcept {
            const u8* p = static_cast<const u8*>(data);
            for (size_t i = 0; i < len; ++i) {
                h ^= static_cast<u64>(p[i]);
                h *= 1099511628211ull;
            }
        };
        mix(desc.sourceCode.data(), desc.sourceCode.size());
        mix(desc.entryPoint.data(), desc.entryPoint.size());
        mix(desc.targetProfile.data(), desc.targetProfile.size());
        const u8 flags[4] = {
            static_cast<u8>(desc.stage),
            static_cast<u8>(desc.target),
            desc.enableDebug ? 1u : 0u,
            (dxcActive && desc.preferDxc) ? 1u : 0u
        };
        mix(flags, sizeof(flags));
        for (const auto& kv : desc.defines) {
            mix(kv.first.data(), kv.first.size());
            mix(kv.second.data(), kv.second.size());
        }
        return h;
    }

    std::filesystem::path BuildCacheFilePath(const ShaderCompileDesc& desc) const {
        namespace fs = std::filesystem;
        std::string stem = fs::path(desc.sourceName).stem().string();
        if (stem.empty()) stem = "shader";
        for (char& c : stem) {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) c = '_';
        }
        const u64 hash = HashCompileKey(desc, dxcAvailable_);
        char hexBuf[32]{};
        std::snprintf(hexBuf, sizeof(hexBuf), "%016llx", static_cast<unsigned long long>(hash));
        const char* ext = (desc.target == ShaderTarget::SPIRV) ? ".spv" : ".dxil";
        return Core::PathResolver::GetProjectRoot() / "Cache" / "Shaders" / (stem + "_" + desc.entryPoint + "_" + hexBuf + ext);
    }

    static bool TryReadCacheFile(const std::filesystem::path& path, ShaderTarget target, ShaderCompileResult& outRes) noexcept {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in.is_open()) return false;
        const auto sz = in.tellg();
        if (sz <= 0) return false;
        outRes.bytecode.resize(static_cast<size_t>(sz));
        in.seekg(0, std::ios::beg);
        if (!in.read(reinterpret_cast<char*>(outRes.bytecode.data()), sz)) {
            outRes.bytecode.clear();
            return false;
        }
        outRes.fromDiskCache = true;
        outRes.usedDxc = true;
        outRes.target = target;
        return true;
    }

    static void WriteCacheFile(const std::filesystem::path& path, const std::vector<u8>& bytecode) noexcept {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
        std::ofstream out(path, std::ios::binary);
        if (out.is_open() && !bytecode.empty()) {
            out.write(reinterpret_cast<const char*>(bytecode.data()), static_cast<std::streamsize>(bytecode.size()));
        }
    }

    static std::string DefaultProfile(ShaderStage stage, bool sm6) {
        const char* ver = sm6 ? "_6_0" : "_5_0";
        switch (stage) {
            case ShaderStage::Vertex:        return std::string("vs") + ver;
            case ShaderStage::Pixel:         return std::string("ps") + ver;
            case ShaderStage::Compute:       return std::string("cs") + ver;
            case ShaderStage::Mesh:          return "ms_6_5";
            case ShaderStage::Amplification: return "as_6_5";
            default:                         return std::string("ps") + ver;
        }
    }

    static std::wstring ToWide(const std::string& s) {
        if (s.empty()) return {};
        int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        if (len <= 0) return {};
        std::wstring out(static_cast<size_t>(len), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
        return out;
    }

    ShaderCompileResult CompileWithFxc(const ShaderCompileDesc& desc) noexcept {
        ShaderCompileResult res{};
        res.usedDxc = false;

        std::string profile = desc.targetProfile.empty() ? DefaultProfile(desc.stage, false) : desc.targetProfile;
        if (profile.find("_6_") != std::string::npos) {
            profile = DefaultProfile(desc.stage, false);
        }

        std::vector<D3D_SHADER_MACRO> macros;
        macros.reserve(desc.defines.size() + 1);
        for (const auto& kv : desc.defines) {
            macros.push_back(D3D_SHADER_MACRO{ kv.first.c_str(), kv.second.c_str() });
        }
        macros.push_back(D3D_SHADER_MACRO{ nullptr, nullptr });

        UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
        if (desc.enableDebug) {
            flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
        } else {
            flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
        }

        ID3DBlob* shaderBlob = nullptr;
        ID3DBlob* errorBlob  = nullptr;
        HRESULT hr = D3DCompile(
            desc.sourceCode.data(),
            desc.sourceCode.size(),
            desc.sourceName.c_str(),
            macros.size() > 1 ? macros.data() : nullptr,
            D3D_COMPILE_STANDARD_FILE_INCLUDE,
            desc.entryPoint.c_str(),
            profile.c_str(),
            flags,
            0,
            &shaderBlob,
            &errorBlob
        );

        if (errorBlob) {
            res.errorMessage.assign(
                static_cast<const char*>(errorBlob->GetBufferPointer()),
                errorBlob->GetBufferSize()
            );
            errorBlob->Release();
        }

        if (SUCCEEDED(hr) && shaderBlob) {
            res.bytecode.resize(shaderBlob->GetBufferSize());
            std::memcpy(res.bytecode.data(), shaderBlob->GetBufferPointer(), shaderBlob->GetBufferSize());
            shaderBlob->Release();
        } else if (shaderBlob) {
            shaderBlob->Release();
        }

        return res;
    }

#if STRATA_HAS_DXC_HEADER
    void ReleaseDxcInterfaces() noexcept {
        if (dxcIncludeHandler_) { dxcIncludeHandler_->Release(); dxcIncludeHandler_ = nullptr; }
        if (dxcCompiler_)       { dxcCompiler_->Release();       dxcCompiler_       = nullptr; }
        if (dxcUtils_)          { dxcUtils_->Release();          dxcUtils_          = nullptr; }
    }

    ShaderCompileResult CompileWithDxc(const ShaderCompileDesc& desc) noexcept {
        ShaderCompileResult res{};
        res.usedDxc = true;
        res.target  = desc.target;

        const std::string profile = desc.targetProfile.empty() ? DefaultProfile(desc.stage, true) : desc.targetProfile;

        std::vector<std::wstring> argStorage;
        argStorage.reserve(24 + desc.includeDirs.size() * 2 + desc.defines.size() * 2);

        argStorage.push_back(ToWide(desc.sourceName));
        argStorage.push_back(L"-E");
        argStorage.push_back(ToWide(desc.entryPoint));
        argStorage.push_back(L"-T");
        argStorage.push_back(ToWide(profile));
        argStorage.push_back(L"-HV");
        argStorage.push_back(L"2021");

        if (desc.target == ShaderTarget::SPIRV) {
            argStorage.push_back(L"-spirv");
            argStorage.push_back(L"-fspv-target-env=vulkan1.3");
            argStorage.push_back(L"-fvk-use-dx-layout");
            if (desc.stage == ShaderStage::Vertex) {
                argStorage.push_back(L"-fvk-invert-y");
            }
        }

        if (desc.enableDebug) {
            argStorage.push_back(L"-Zi");
            if (desc.target == ShaderTarget::DXIL) {
                argStorage.push_back(L"-Qembed_debug");
            }
            argStorage.push_back(L"-Od");
        } else {
            argStorage.push_back(L"-O3");
        }

        for (const auto& dir : desc.includeDirs) {
            argStorage.push_back(L"-I");
            argStorage.push_back(ToWide(dir));
        }
        for (const auto& kv : desc.defines) {
            std::string def = kv.second.empty() ? kv.first : (kv.first + "=" + kv.second);
            argStorage.push_back(L"-D");
            argStorage.push_back(ToWide(def));
        }

        std::vector<LPCWSTR> argPtrs;
        argPtrs.reserve(argStorage.size());
        for (const auto& s : argStorage) {
            argPtrs.push_back(s.c_str());
        }

        DxcBuffer sourceBuffer{};
        sourceBuffer.Ptr      = desc.sourceCode.data();
        sourceBuffer.Size     = desc.sourceCode.size();
        sourceBuffer.Encoding = DXC_CP_UTF8;

        IDxcResult* compileResult = nullptr;
        HRESULT hr = dxcCompiler_->Compile(
            &sourceBuffer,
            argPtrs.data(),
            static_cast<UINT32>(argPtrs.size()),
            dxcIncludeHandler_,
            IID_PPV_ARGS(&compileResult)
        );

        if (FAILED(hr) || !compileResult) {
            res.errorMessage = "DXC Compile() fallo al invocarse.";
            return res;
        }

        IDxcBlobUtf8* errors = nullptr;
        if (SUCCEEDED(compileResult->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr)) && errors) {
            if (errors->GetStringLength() > 0) {
                res.errorMessage.assign(errors->GetStringPointer(), errors->GetStringLength());
            }
            errors->Release();
        }

        HRESULT hrStatus = S_OK;
        compileResult->GetStatus(&hrStatus);
        if (SUCCEEDED(hrStatus)) {
            IDxcBlob* objectBlob = nullptr;
            if (SUCCEEDED(compileResult->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&objectBlob), nullptr)) && objectBlob) {
                res.bytecode.resize(objectBlob->GetBufferSize());
                std::memcpy(res.bytecode.data(), objectBlob->GetBufferPointer(), objectBlob->GetBufferSize());
                objectBlob->Release();
            }
        }

        compileResult->Release();
        return res;
    }

    HMODULE            dxcModule_         = nullptr;
    IDxcUtils*         dxcUtils_          = nullptr;
    IDxcCompiler3*     dxcCompiler_       = nullptr;
    IDxcIncludeHandler* dxcIncludeHandler_ = nullptr;
#endif

    ShaderCompileResult CompileWithSlang(const ShaderCompileDesc& desc) noexcept {
        ShaderCompileResult res{};
        res.target = desc.target;
#if defined(STRATA_HAS_SLANG) && STRATA_HAS_SLANG
        Slang::ComPtr<slang::IGlobalSession> globalSession;
        if (SLANG_FAILED(slang::createGlobalSession(globalSession.writeRef())) || !globalSession) {
            res.errorMessage = "Slang: failed to create global session.";
            return res;
        }

        slang::TargetDesc targetDesc{};
        switch (desc.target) {
            case ShaderTarget::DXIL:  targetDesc.format = SLANG_DXIL;  break;
            case ShaderTarget::SPIRV: targetDesc.format = SLANG_SPIRV; break;
            case ShaderTarget::WGSL:  targetDesc.format = SLANG_WGSL;  break;
            case ShaderTarget::MSL:   targetDesc.format = SLANG_METAL; break;
        }
        if (desc.target == ShaderTarget::DXIL) {
            targetDesc.profile = globalSession->findProfile("sm_6_0");
        } else if (desc.target == ShaderTarget::SPIRV) {
            targetDesc.profile = globalSession->findProfile("spirv_1_5");
        }

        slang::SessionDesc sessionDesc{};
        sessionDesc.targets = &targetDesc;
        sessionDesc.targetCount = 1;

        std::vector<const char*> searchPaths;
        for (const auto& dir : desc.includeDirs) searchPaths.push_back(dir.c_str());
        sessionDesc.searchPaths = searchPaths.empty() ? nullptr : searchPaths.data();
        sessionDesc.searchPathCount = static_cast<SlangInt>(searchPaths.size());

        Slang::ComPtr<slang::ISession> session;
        if (SLANG_FAILED(globalSession->createSession(sessionDesc, session.writeRef())) || !session) {
            res.errorMessage = "Slang: failed to create compile session.";
            return res;
        }

        Slang::ComPtr<slang::IBlob> diagBlob;
        slang::IModule* module = session->loadModuleFromSourceString(
            "strata_module", desc.sourceName.c_str(), desc.sourceCode.c_str(), diagBlob.writeRef());
        if (!module) {
            res.errorMessage = diagBlob ? std::string(static_cast<const char*>(diagBlob->getBufferPointer()), diagBlob->getBufferSize())
                                        : "Slang: failed to parse module.";
            return res;
        }

        Slang::ComPtr<slang::IEntryPoint> entryPoint;
        if (SLANG_FAILED(module->findEntryPointByName(desc.entryPoint.c_str(), entryPoint.writeRef())) || !entryPoint) {
            res.errorMessage = "Slang: entry point not found: " + desc.entryPoint;
            return res;
        }

        slang::IComponentType* components[] = { module, entryPoint.get() };
        Slang::ComPtr<slang::IComponentType> program;
        if (SLANG_FAILED(session->createCompositeComponentType(components, 2, program.writeRef(), diagBlob.writeRef())) || !program) {
            res.errorMessage = diagBlob ? std::string(static_cast<const char*>(diagBlob->getBufferPointer()), diagBlob->getBufferSize())
                                        : "Slang: composite program creation failed.";
            return res;
        }

        Slang::ComPtr<slang::IBlob> codeBlob;
        if (SLANG_FAILED(program->getEntryPointCode(0, 0, codeBlob.writeRef(), diagBlob.writeRef())) || !codeBlob) {
            res.errorMessage = diagBlob ? std::string(static_cast<const char*>(diagBlob->getBufferPointer()), diagBlob->getBufferSize())
                                        : "Slang: code generation failed.";
            return res;
        }

        res.bytecode.resize(codeBlob->getBufferSize());
        std::memcpy(res.bytecode.data(), codeBlob->getBufferPointer(), codeBlob->getBufferSize());
        res.usedDxc = (desc.target == ShaderTarget::DXIL);
        return res;
#else
        (void)desc;
        res.errorMessage = "Slang Shader Compiler is not compiled in (STRATA_HAS_SLANG=0).";
        return res;
#endif
    }

    bool initialized_  = false;
    bool dxcAvailable_ = false;
    u32  cacheHits_    = 0;
    u32  cacheMisses_  = 0;
};

} // namespace StrataEngine::RHI
