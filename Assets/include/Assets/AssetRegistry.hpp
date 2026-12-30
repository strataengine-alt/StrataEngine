#pragma once

#include "Core/Types.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Assets {

enum class AssetKind : u8 {
    Unknown = 0,
    Scene,          // .strata.json
    AnimConstruct,  // .sanimconstruct.json
    AnimClip,       // .sanim.json
    RiggedChar,     // .schar.json
    Skeleton,       // .sskel.json
    Material,       // .smat.json / .smatinst.json
    Construct,      // .sconstruct.json / .sgraph.json
    GeoGraph,       // .sgeograph.json
    Model3D,        // .glb / .gltf / .fbx / .obj
    MocapBvh,       // .bvh
    Texture,        // .png / .jpg / .jpeg / .tga / .bmp
    Audio           // .wav / .ogg / .mp3
};

inline const char* AssetKindName(AssetKind k) noexcept {
    switch (k) {
        case AssetKind::Scene:         return "Scene";
        case AssetKind::AnimConstruct: return "AnimConstruct";
        case AssetKind::AnimClip:      return "AnimClip";
        case AssetKind::RiggedChar:    return "RiggedChar";
        case AssetKind::Skeleton:      return "Skeleton";
        case AssetKind::Material:      return "Material";
        case AssetKind::Construct:     return "Construct";
        case AssetKind::GeoGraph:      return "GeoGraph";
        case AssetKind::Model3D:       return "Model3D";
        case AssetKind::MocapBvh:      return "MocapBvh";
        case AssetKind::Texture:       return "Texture";
        case AssetKind::Audio:         return "Audio";
        default:                       return "Unknown";
    }
}

struct AssetRecord {
    std::string guid;
    std::string name;         // Filename (e.g. "caminar.glb")
    std::string absolutePath; // Normalized generic path
    std::string relativePath; // Relative to Content root
    AssetKind   kind = AssetKind::Unknown;
};

// -----------------------------------------------------------------------------
// StrataEngine Asset Registry (Phase 2 — Clean-Room GUID Indexer)
//   - Scans Content/ and maintains persistent UUID v4 sidecars (.smeta.json)
//   - Resolves moved/renamed assets automatically by GUID
//   - Powers instant 1-click Inspector dropdowns & AI/MCP asset queries
// -----------------------------------------------------------------------------
class AssetRegistry {
public:
    static AssetRegistry& Get() noexcept {
        static AssetRegistry s_inst;
        return s_inst;
    }

    static std::string GenerateUuidV4() {
        static thread_local std::mt19937_64 rng{ std::random_device{}() };
        std::uniform_int_distribution<u64> dist(0, 0xFFFFFFFFFFFFFFFFull);
        const u64 a = dist(rng);
        const u64 b = dist(rng);
        char buf[40];
        std::snprintf(buf, sizeof(buf),
            "%08x-%04x-4%03x-%04x-%012llx",
            static_cast<u32>(a >> 32),
            static_cast<u32>((a >> 16) & 0xFFFFu),
            static_cast<u32>(a & 0x0FFFu),
            static_cast<u32>(((b >> 48) & 0x3FFFu) | 0x8000u),
            static_cast<unsigned long long>(b & 0xFFFFFFFFFFFFull));
        return std::string(buf);
    }

    static AssetKind ClassifyPath(const std::string& path) noexcept {
        std::string low = path;
        for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        auto endsWith = [&](const char* suf) {
            const size_t n = std::char_traits<char>::length(suf);
            return low.size() >= n && low.compare(low.size() - n, n, suf) == 0;
        };
        if (endsWith(".smeta.json"))          return AssetKind::Unknown;
        if (endsWith(".sanimconstruct.json")) return AssetKind::AnimConstruct;
        if (endsWith(".sanim.json"))          return AssetKind::AnimClip;
        if (endsWith(".schar.json"))          return AssetKind::RiggedChar;
        if (endsWith(".sskel.json"))          return AssetKind::Skeleton;
        if (endsWith(".smat.json") || endsWith(".smatinst.json")) return AssetKind::Material;
        if (endsWith(".sconstruct.json") || endsWith(".sgraph.json")) return AssetKind::Construct;
        if (endsWith(".sgeograph.json"))      return AssetKind::GeoGraph;
        if (endsWith(".strata.json"))         return AssetKind::Scene;
        if (endsWith(".glb") || endsWith(".gltf") || endsWith(".fbx") || endsWith(".obj")) return AssetKind::Model3D;
        if (endsWith(".bvh"))                 return AssetKind::MocapBvh;
        if (endsWith(".png") || endsWith(".jpg") || endsWith(".jpeg") || endsWith(".tga") || endsWith(".bmp")) return AssetKind::Texture;
        if (endsWith(".wav") || endsWith(".ogg") || endsWith(".mp3")) return AssetKind::Audio;
        return AssetKind::Unknown;
    }

    void ScanDirectory(const std::filesystem::path& rootDir) {
        lastRootDir_ = rootDir;
        records_.clear();
        guidToIndex_.clear();
        pathToGuid_.clear();

        std::error_code ec;
        if (!std::filesystem::exists(rootDir, ec)) return;

        for (auto it = std::filesystem::recursive_directory_iterator(rootDir, std::filesystem::directory_options::skip_permission_denied, ec);
             it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
        {
            if (ec) { ec.clear(); continue; }
            if (it->is_directory(ec)) {
                const std::string dn = it->path().filename().string();
                if (dn == "Cache" || dn == ".git" || dn == "models") {
                    it.disable_recursion_pending();
                }
                continue;
            }
            if (!it->is_regular_file(ec)) continue;

            const std::string absPath = it->path().generic_string();
            const AssetKind kind = ClassifyPath(absPath);
            if (kind == AssetKind::Unknown) continue;

            AssetRecord rec{};
            rec.absolutePath = absPath;
            rec.name         = it->path().filename().string();
            rec.kind         = kind;
            std::error_code relEc;
            const auto rel = std::filesystem::relative(it->path(), rootDir, relEc);
            rec.relativePath = relEc ? rec.name : rel.generic_string();
            rec.guid         = LoadOrCreateSidecarGuid(it->path(), kind);

            const size_t idx = records_.size();
            guidToIndex_[rec.guid] = idx;
            pathToGuid_[NormalizeKey(absPath)] = rec.guid;
            records_.push_back(std::move(rec));
        }

        std::sort(records_.begin(), records_.end(), [](const AssetRecord& a, const AssetRecord& b) {
            return a.name < b.name;
        });
        guidToIndex_.clear();
        for (size_t i = 0; i < records_.size(); ++i) {
            guidToIndex_[records_[i].guid] = i;
        }
    }

    void Refresh() {
        if (!lastRootDir_.empty()) ScanDirectory(lastRootDir_);
    }

    const AssetRecord* FindByGuid(const std::string& guid) const noexcept {
        if (guid.empty()) return nullptr;
        auto it = guidToIndex_.find(guid);
        return (it != guidToIndex_.end()) ? &records_[it->second] : nullptr;
    }

    std::string GetOrRegisterGuid(const std::string& path) {
        if (path.empty()) return {};
        const std::string key = NormalizeKey(path);
        auto it = pathToGuid_.find(key);
        if (it != pathToGuid_.end()) return it->second;

        std::filesystem::path p(path);
        std::error_code ec;
        if (!std::filesystem::exists(p, ec)) return {};
        const AssetKind kind = ClassifyPath(path);
        const std::string guid = LoadOrCreateSidecarGuid(p, kind);
        pathToGuid_[key] = guid;
        return guid;
    }

    // Resolve an asset by GUID first (survives file moves/renames!), falling back to lastKnownPath
    std::string ResolvePath(const std::string& guid, const std::string& fallbackPath) const noexcept {
        if (const auto* rec = FindByGuid(guid)) {
            return rec->absolutePath;
        }
        return fallbackPath;
    }

    std::vector<AssetRecord> GetByKind(AssetKind kind) const {
        std::vector<AssetRecord> out;
        for (const auto& r : records_) {
            if (r.kind == kind) out.push_back(r);
        }
        return out;
    }

    // All playable/importable 3D animation sources (.sanim.json, .glb, .gltf, .fbx, .bvh)
    std::vector<AssetRecord> GetAnimationSources() const {
        std::vector<AssetRecord> out;
        for (const auto& r : records_) {
            if (r.kind == AssetKind::AnimClip || r.kind == AssetKind::MocapBvh) {
                out.push_back(r);
            } else if (r.kind == AssetKind::Model3D) {
                std::string low = r.name;
                for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (low.size() >= 4 && (low.compare(low.size() - 4, 4, ".glb") == 0 ||
                                        low.compare(low.size() - 4, 4, ".fbx") == 0)) {
                    out.push_back(r);
                }
            }
        }
        return out;
    }

    size_t Count() const noexcept { return records_.size(); }

private:
    static std::string NormalizeKey(const std::string& p) {
        std::string s = std::filesystem::path(p).generic_string();
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    static std::string LoadOrCreateSidecarGuid(const std::filesystem::path& assetPath, AssetKind kind) {
        const std::filesystem::path metaPath = assetPath.string() + ".smeta.json";
        std::error_code ec;
        if (std::filesystem::exists(metaPath, ec)) {
            std::ifstream f(metaPath);
            if (f.is_open()) {
                try {
                    nlohmann::json j;
                    f >> j;
                    const std::string g = j.value("guid", "");
                    if (!g.empty()) return g;
                } catch (...) {}
            }
        }
        const std::string newGuid = GenerateUuidV4();
        nlohmann::json j;
        j["guid"] = newGuid;
        j["kind"] = AssetKindName(kind);
        j["name"] = assetPath.filename().string();
        std::ofstream out(metaPath);
        if (out.is_open()) out << j.dump(2);
        return newGuid;
    }

    std::filesystem::path                    lastRootDir_;
    std::vector<AssetRecord>                 records_;
    std::unordered_map<std::string, size_t>  guidToIndex_;
    std::unordered_map<std::string, std::string> pathToGuid_;
};

} // namespace StrataEngine::Assets
