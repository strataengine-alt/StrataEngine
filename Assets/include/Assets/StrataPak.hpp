#pragma once

#include "Core/Types.hpp"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Assets {

// Binary archive format (.spak) for packaged standalone games
// Layout: [Magic "SPAK"][u32 version=1][u32 entryCount][u64 tocOffset] [Payload blobs...] [TOC entries...]
class StrataPakWriter {
public:
    static std::string NormalizeVirtualPath(std::string p) {
        std::replace(p.begin(), p.end(), '\\', '/');
        while (!p.empty() && p.front() == '/') p.erase(p.begin());
        return p;
    }

    void AddBytes(const std::string& virtualPath, const std::vector<u8>& data) {
        const std::string key = NormalizeVirtualPath(virtualPath);
        if (key.empty()) return;
        entries_[key] = data;
    }

    void AddString(const std::string& virtualPath, const std::string& text) {
        std::vector<u8> bytes(text.begin(), text.end());
        AddBytes(virtualPath, bytes);
    }

    bool AddFileFromDisk(const std::string& virtualPath, const std::string& diskPath) {
        std::ifstream in(diskPath, std::ios::binary | std::ios::ate);
        if (!in.is_open()) return false;
        const auto sz = in.tellg();
        if (sz < 0) return false;
        std::vector<u8> bytes(static_cast<size_t>(sz));
        in.seekg(0, std::ios::beg);
        if (sz > 0 && !in.read(reinterpret_cast<char*>(bytes.data()), sz)) return false;
        AddBytes(virtualPath, bytes);
        return true;
    }

    bool WriteToFile(const std::string& outputPakPath) const {
        namespace fs = std::filesystem;
        fs::path outP(outputPakPath);
        if (outP.has_parent_path()) {
            std::error_code ec;
            fs::create_directories(outP.parent_path(), ec);
        }

        std::ofstream out(outputPakPath, std::ios::binary);
        if (!out.is_open()) return false;

        const u8 magic[4] = { 'S', 'P', 'A', 'K' };
        const u32 version = 1u;
        const u32 count = static_cast<u32>(entries_.size());
        u64 tocOffset = 0;

        out.write(reinterpret_cast<const char*>(magic), 4);
        out.write(reinterpret_cast<const char*>(&version), sizeof(u32));
        out.write(reinterpret_cast<const char*>(&count), sizeof(u32));
        out.write(reinterpret_cast<const char*>(&tocOffset), sizeof(u64));

        struct TocRec {
            std::string path;
            u64 offset = 0;
            u64 size = 0;
        };
        std::vector<TocRec> toc;
        toc.reserve(entries_.size());

        for (const auto& [vpath, bytes] : entries_) {
            TocRec rec{};
            rec.path = vpath;
            rec.offset = static_cast<u64>(out.tellp());
            rec.size = static_cast<u64>(bytes.size());
            if (!bytes.empty()) {
                out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            }
            toc.push_back(std::move(rec));
        }

        tocOffset = static_cast<u64>(out.tellp());
        for (const auto& rec : toc) {
            const u32 pathLen = static_cast<u32>(rec.path.size());
            out.write(reinterpret_cast<const char*>(&pathLen), sizeof(u32));
            out.write(rec.path.data(), pathLen);
            out.write(reinterpret_cast<const char*>(&rec.offset), sizeof(u64));
            out.write(reinterpret_cast<const char*>(&rec.size), sizeof(u64));
        }

        // Patch TOC offset in header
        out.seekp(12, std::ios::beg);
        out.write(reinterpret_cast<const char*>(&tocOffset), sizeof(u64));
        return out.good();
    }

    size_t GetEntryCount() const noexcept { return entries_.size(); }

private:
    std::unordered_map<std::string, std::vector<u8>> entries_;
};

class StrataPakReader {
public:
    struct EntryInfo {
        u64 offset = 0;
        u64 size = 0;
    };

    bool Mount(const std::string& pakPath) {
        Close();
        file_.open(pakPath, std::ios::binary);
        if (!file_.is_open()) return false;

        u8 magic[4]{};
        u32 version = 0;
        u32 count = 0;
        u64 tocOffset = 0;
        file_.read(reinterpret_cast<char*>(magic), 4);
        file_.read(reinterpret_cast<char*>(&version), sizeof(u32));
        file_.read(reinterpret_cast<char*>(&count), sizeof(u32));
        file_.read(reinterpret_cast<char*>(&tocOffset), sizeof(u64));

        if (!file_.good() || magic[0] != 'S' || magic[1] != 'P' || magic[2] != 'A' || magic[3] != 'K' || version != 1u) {
            Close();
            return false;
        }

        file_.seekg(static_cast<std::streamoff>(tocOffset), std::ios::beg);
        for (u32 i = 0; i < count; ++i) {
            u32 pathLen = 0;
            file_.read(reinterpret_cast<char*>(&pathLen), sizeof(u32));
            if (!file_.good() || pathLen > 4096u) { Close(); return false; }

            std::string path(pathLen, '\0');
            file_.read(path.data(), pathLen);
            EntryInfo info{};
            file_.read(reinterpret_cast<char*>(&info.offset), sizeof(u64));
            file_.read(reinterpret_cast<char*>(&info.size), sizeof(u64));
            if (!file_.good()) { Close(); return false; }

            entries_[StrataPakWriter::NormalizeVirtualPath(path)] = info;
        }

        pakPath_ = pakPath;
        mounted_ = true;
        return true;
    }

    void Close() noexcept {
        if (file_.is_open()) file_.close();
        entries_.clear();
        pakPath_.clear();
        mounted_ = false;
    }

    bool IsMounted() const noexcept { return mounted_; }

    bool Contains(const std::string& virtualPath) const {
        return entries_.find(StrataPakWriter::NormalizeVirtualPath(virtualPath)) != entries_.end();
    }

    bool ReadBytes(const std::string& virtualPath, std::vector<u8>& outBytes) {
        if (!mounted_) return false;
        auto it = entries_.find(StrataPakWriter::NormalizeVirtualPath(virtualPath));
        if (it == entries_.end()) return false;

        outBytes.resize(static_cast<size_t>(it->second.size));
        if (it->second.size > 0) {
            file_.clear();
            file_.seekg(static_cast<std::streamoff>(it->second.offset), std::ios::beg);
            file_.read(reinterpret_cast<char*>(outBytes.data()), static_cast<std::streamsize>(it->second.size));
            if (!file_.good()) {
                outBytes.clear();
                return false;
            }
        }
        return true;
    }

    bool ReadString(const std::string& virtualPath, std::string& outText) {
        std::vector<u8> bytes;
        if (!ReadBytes(virtualPath, bytes)) return false;
        outText.assign(bytes.begin(), bytes.end());
        return true;
    }

    // Extracts non-script assets (models, textures, .smesh.json) to a cache directory for native loaders
    bool ExtractAllToDirectory(const std::string& destRoot) {
        if (!mounted_) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::create_directories(destRoot, ec);
        for (const auto& [vpath, info] : entries_) {
            (void)info;
            std::vector<u8> bytes;
            if (!ReadBytes(vpath, bytes)) continue;
            fs::path outPath = fs::path(destRoot) / vpath;
            if (outPath.has_parent_path()) fs::create_directories(outPath.parent_path(), ec);
            std::ofstream out(outPath, std::ios::binary);
            if (out.is_open() && !bytes.empty()) {
                out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            }
        }
        return true;
    }

private:
    std::ifstream file_;
    std::string pakPath_;
    std::unordered_map<std::string, EntryInfo> entries_;
    bool mounted_ = false;
};

} // namespace StrataEngine::Assets
