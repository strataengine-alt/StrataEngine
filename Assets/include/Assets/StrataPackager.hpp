#pragma once

#include "Assets/SceneCodec.hpp"
#include "Assets/StrataPak.hpp"
#include "Core/PathResolver.hpp"
#include "Core/StaticMeshAsset.hpp"
#include "Core/Types.hpp"

#include <nlohmann/json.hpp>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace StrataEngine::Assets {

struct PackageConfig {
    std::string projectName   = "MyStrataGame";
    std::string outputDir;                 // Defaults to <ProjectRoot>/Dist/<projectName>
    std::string runtimeExePath;            // Defaults to PathResolver::GetRuntimeExecutable()
    std::string hudJson;                   // Optional serialized UI::UIScreenAsset JSON
    std::string navMeshJson;               // Optional serialized NavMesh JSON
    std::string bakedGiPath;               // Optional companion .sbake file
    std::vector<std::string> extraScenes;  // Optional extra .strata.json levels
    u32         windowWidth   = 1280;
    u32         windowHeight  = 720;
    bool        fullscreen    = false;
    bool        vsync         = true;
    std::string rhiBackend    = "dx12";    // "dx12" (future: "vulkan")
};

struct PackageValidationReport {
    bool                     canExport = true;
    u32                      entityCount = 0;
    u32                      referencedAssets = 0;
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
};

struct PackageReport {
    bool        success = false;
    std::string outputExePath;
    std::string outputPakPath;
    std::string outputFolder;
    u32         packedAssets = 0;
    u32         compiledScripts = 0;
    std::vector<std::string> warnings;
    std::string errorMessage;
};

class StrataPackager {
public:
    using ScriptCompileCallback = std::function<bool(const std::string& sourcePath, std::vector<u8>& outSbcBytes, std::string* outErr)>;

    static PackageValidationReport ValidateRegistry(entt::registry* registry, const PackageConfig& cfg) {
        PackageValidationReport v{};
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!registry) {
            v.canExport = false;
            v.errors.push_back("No hay escena activa en memoria.");
            return v;
        }
        const fs::path rt = cfg.runtimeExePath.empty() ? Core::PathResolver::GetRuntimeExecutable() : fs::path(cfg.runtimeExePath);
        if (!fs::exists(rt, ec)) {
            v.canExport = false;
            v.errors.push_back("No se encontro StrataRuntime.exe en: " + rt.string());
        }
        auto checkFile = [&](const std::string& raw, const char* kind) {
            if (raw.empty()) return;
            v.referencedAssets++;
            fs::path p(raw);
            if (!fs::exists(p, ec)) p = Core::PathResolver::GetProjectRoot() / raw;
            if (!fs::exists(p, ec)) v.warnings.push_back(std::string(kind) + " faltante: " + raw);
        };
        bool hasCam = false, hasPlayer = false;
        for (auto [e, tr] : registry->view<TransformComponent>().each()) {
            v.entityCount++;
            if (registry->all_of<CameraComponent>(e)) hasCam = true;
            if (registry->all_of<CharacterControllerComponent>(e)) hasPlayer = true;
            if (const auto* mc = registry->try_get<MeshComponent>(e)) checkFile(mc->sourcePath, "Mesh");
            if (const auto* m = registry->try_get<MaterialComponent>(e)) {
                checkFile(m->albedoMapPath, "AlbedoTex");
                checkFile(m->normalMapPath, "NormalTex");
                checkFile(m->metallicRoughnessMapPath, "MRTex");
            }
            if (const auto* sp = registry->try_get<Sprite2DComponent>(e)) {
                checkFile(sp->texturePath, "SpriteTex");
                checkFile(sp->flipbookPath, "Flipbook");
            }
            if (const auto* aud = registry->try_get<AudioSourceComponent>(e)) checkFile(aud->clipPath, "Audio");
            if (const auto* nc = registry->try_get<NodeCodeComponent>(e)) checkFile(nc->graphPath, "Script");
        }
        if (!hasCam && !hasPlayer) {
            v.warnings.push_back("La escena no tiene CameraComponent ni Player: el juego usara camara libre WASD.");
        }
        return v;
    }

    static PackageReport PackageRegistry(
        entt::registry* registry,
        const PackageConfig& cfg,
        const ScriptCompileCallback& scriptCompiler = {})
    {
        PackageReport rep{};
        if (!registry) {
            rep.errorMessage = "Registro ECS nulo: no hay escena activa para empaquetar.";
            return rep;
        }

        namespace fs = std::filesystem;
        std::error_code ec;

        const std::string safeName = SanitizeProjectName(cfg.projectName.empty() ? "StrataGame" : cfg.projectName);
        const fs::path outFolder = cfg.outputDir.empty()
            ? (Core::PathResolver::GetProjectRoot() / "Dist" / safeName)
            : (fs::path(cfg.outputDir) / safeName);
        fs::create_directories(outFolder, ec);

        const fs::path runtimeTemplate = cfg.runtimeExePath.empty()
            ? Core::PathResolver::GetRuntimeExecutable()
            : fs::path(cfg.runtimeExePath);

        if (!fs::exists(runtimeTemplate, ec)) {
            rep.errorMessage = "No se encontro la plantilla StrataRuntime.exe en: " + runtimeTemplate.string();
            return rep;
        }

        // 1. Serialize active scene and collect/rewrite all referenced assets to collision-free virtual paths
        nlohmann::json sceneJson = SceneCodec::SerializeRegistryToJson(registry);
        StrataPakWriter pak;
        std::unordered_set<std::string> packedFiles;
        std::unordered_map<std::string, std::string> diskToVirtual;

        auto hash8 = [](const std::string& s) -> std::string {
            u32 h = 2166136261u;
            for (unsigned char c : s) { h ^= c; h *= 16777619u; }
            char buf[12];
            std::snprintf(buf, sizeof(buf), "%08x", h);
            return std::string(buf);
        };

        auto packExternalFile = [&](const std::string& rawPath, const std::string& virtualFolder) -> std::string {
            if (rawPath.empty()) return {};
            fs::path diskPath(rawPath);
            if (!fs::exists(diskPath, ec)) {
                diskPath = Core::PathResolver::GetProjectRoot() / rawPath;
            }
            if (!fs::exists(diskPath, ec) || !fs::is_regular_file(diskPath, ec)) {
                rep.warnings.push_back("Asset no encontrado al empaquetar: " + rawPath);
                return rawPath;
            }
            const std::string canonKey = fs::weakly_canonical(diskPath, ec).string();
            if (auto it = diskToVirtual.find(canonKey); it != diskToVirtual.end()) {
                return it->second;
            }
            std::string vpath = StrataPakWriter::NormalizeVirtualPath(virtualFolder + "/" + diskPath.filename().string());
            if (packedFiles.count(vpath)) {
                // Collision-free disambiguation when two different folders have the same filename
                vpath = StrataPakWriter::NormalizeVirtualPath(virtualFolder + "/" + hash8(canonKey) + "_" + diskPath.filename().string());
            }
            if (packedFiles.insert(vpath).second) {
                if (pak.AddFileFromDisk(vpath, diskPath.string())) {
                    rep.packedAssets++;
                }
            }
            diskToVirtual[canonKey] = vpath;
            return vpath;
        };

        auto packAndCompileScript = [&](const std::string& rawPath) -> std::string {
            if (rawPath.empty()) return {};
            fs::path diskPath(rawPath);
            if (!fs::exists(diskPath, ec)) {
                diskPath = Core::PathResolver::GetProjectRoot() / rawPath;
            }
            if (!fs::exists(diskPath, ec)) {
                rep.warnings.push_back("Script no encontrado: " + rawPath);
                return rawPath;
            }

            if (scriptCompiler) {
                std::vector<u8> sbcBytes;
                std::string compErr;
                if (scriptCompiler(diskPath.string(), sbcBytes, &compErr) && !sbcBytes.empty()) {
                    const std::string sbcVPath = StrataPakWriter::NormalizeVirtualPath("Scripts/" + diskPath.stem().string() + ".sbc");
                    if (packedFiles.insert(sbcVPath).second) {
                        pak.AddBytes(sbcVPath, sbcBytes);
                        rep.compiledScripts++;
                        rep.packedAssets++;
                    }
                    return sbcVPath;
                } else if (!compErr.empty()) {
                    rep.warnings.push_back("Script '" + diskPath.filename().string() + "' no compilo a .sbc (" + compErr + "), se incluye JSON.");
                }
            }
            return packExternalFile(diskPath.string(), "Scripts");
        };

        if (sceneJson.contains("entities") && sceneJson["entities"].is_array()) {
            for (auto& ent : sceneJson["entities"]) {
                if (ent.contains("mesh") && ent["mesh"].is_object()) {
                    std::string src = ent["mesh"].value("sourcePath", std::string(""));
                    if (!src.empty()) {
                        if (src.size() >= 11 && src.compare(src.size() - 11, 11, ".smesh.json") == 0) {
                            StaticMeshAsset sm{};
                            fs::path smDisk(src);
                            if (!fs::exists(smDisk, ec)) smDisk = Core::PathResolver::GetProjectRoot() / src;
                            if (LoadStaticMeshFromFile(smDisk.string(), sm)) {
                                sm.sourceModelPath = packExternalFile(sm.sourceModelPath, "Models");
                                const std::string smVPath = StrataPakWriter::NormalizeVirtualPath("Models/" + smDisk.filename().string());
                                nlohmann::json smJson;
                                smJson["name"] = sm.name;
                                smJson["sourceModelPath"] = sm.sourceModelPath;
                                smJson["meshIndex"] = sm.meshIndex;
                                smJson["defaultMaterialPath"] = sm.defaultMaterialPath;
                                smJson["boundsMin"] = { sm.boundsMin.x, sm.boundsMin.y, sm.boundsMin.z };
                                smJson["boundsMax"] = { sm.boundsMax.x, sm.boundsMax.y, sm.boundsMax.z };
                                if (packedFiles.insert(smVPath).second) {
                                    pak.AddString(smVPath, smJson.dump(2));
                                    rep.packedAssets++;
                                }
                                ent["mesh"]["sourcePath"] = smVPath;
                            }
                        } else {
                            if (src.rfind("procedural://", 0) != 0) {
                                ent["mesh"]["sourcePath"] = packExternalFile(src, "Models");
                            }
                        }
                    }
                }

                if (ent.contains("material") && ent["material"].is_object()) {
                    auto& m = ent["material"];
                    if (m.contains("albedoMapPath") && !m["albedoMapPath"].get<std::string>().empty())
                        m["albedoMapPath"] = packExternalFile(m["albedoMapPath"].get<std::string>(), "Textures");
                    if (m.contains("normalMapPath") && !m["normalMapPath"].get<std::string>().empty())
                        m["normalMapPath"] = packExternalFile(m["normalMapPath"].get<std::string>(), "Textures");
                    if (m.contains("metallicRoughnessMapPath") && !m["metallicRoughnessMapPath"].get<std::string>().empty())
                        m["metallicRoughnessMapPath"] = packExternalFile(m["metallicRoughnessMapPath"].get<std::string>(), "Textures");
                }

                if (ent.contains("nodeCode") && ent["nodeCode"].is_object()) {
                    std::string gp = ent["nodeCode"].value("graphPath", std::string(""));
                    if (!gp.empty()) {
                        ent["nodeCode"]["graphPath"] = packAndCompileScript(gp);
                    }
                }

                auto packFlipbookOrTex = [&](const std::string& rawPath) -> std::string {
                    if (rawPath.empty()) return {};
                    std::string low = rawPath;
                    for (auto& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    const bool isFlip = low.size() >= 11 && low.compare(low.size() - 11, 11, ".sflip.json") == 0;
                    if (!isFlip) return packExternalFile(rawPath, "Textures");

                    // Pack .sflip.json AND its referenced texturePath inside the JSON
                    fs::path resolved = rawPath;
                    if (!fs::exists(resolved, ec)) {
                        fs::path pRoot = Core::PathResolver::GetProjectRoot() / resolved;
                        if (fs::exists(pRoot, ec)) resolved = pRoot;
                    }
                    std::ifstream fin(resolved);
                    if (fin.is_open()) {
                        try {
                            nlohmann::json fj;
                            fin >> fj;
                            if (fj.contains("texturePath") && fj["texturePath"].is_string()) {
                                std::string tp = fj["texturePath"].get<std::string>();
                                if (!tp.empty()) fj["texturePath"] = packExternalFile(tp, "Textures");
                            }
                            // Per-clip sprite sheets (each state can use its own image)
                            if (fj.contains("clips") && fj["clips"].is_array()) {
                                for (auto& cj : fj["clips"]) {
                                    if (cj.contains("texturePath") && cj["texturePath"].is_string()) {
                                        std::string ctp = cj["texturePath"].get<std::string>();
                                        if (!ctp.empty()) cj["texturePath"] = packExternalFile(ctp, "Textures");
                                    }
                                }
                            }
                            const std::string vpath = StrataPakWriter::NormalizeVirtualPath("Sprites/" + resolved.filename().string());
                            if (packedFiles.insert(vpath).second) {
                                pak.AddString(vpath, fj.dump(2));
                                rep.packedAssets++;
                            }
                            return vpath;
                        } catch (...) {}
                    }
                    return packExternalFile(rawPath, "Sprites");
                };

                if (ent.contains("sprite2D") && ent["sprite2D"].is_object()) {
                    auto& sp = ent["sprite2D"];
                    if (sp.contains("texturePath") && !sp["texturePath"].get<std::string>().empty())
                        sp["texturePath"] = packExternalFile(sp["texturePath"].get<std::string>(), "Textures");
                    if (sp.contains("flipbookPath") && !sp["flipbookPath"].get<std::string>().empty())
                        sp["flipbookPath"] = packFlipbookOrTex(sp["flipbookPath"].get<std::string>());
                    for (const char* k : { "animIdle", "animUp", "animDown", "animLeft", "animRight", "animAttack", "animJump" }) {
                        if (sp.contains(k) && sp[k].is_string() && !sp[k].get<std::string>().empty()) {
                            sp[k] = packFlipbookOrTex(sp[k].get<std::string>());
                        }
                    }
                }

                if (ent.contains("audio") && ent["audio"].is_object()) {
                    auto& au = ent["audio"];
                    if (au.contains("clipPath") && !au["clipPath"].get<std::string>().empty())
                        au["clipPath"] = packExternalFile(au["clipPath"].get<std::string>(), "Audio");
                }

                if (ent.contains("S2DAnim") && ent["S2DAnim"].is_object()) {
                    auto& zd = ent["S2DAnim"];
                    auto packAnimSource = [&](const std::string& rawSrc) -> std::string {
                        if (rawSrc.empty()) return {};
                        fs::path resolved = rawSrc;
                        if (!fs::exists(resolved, ec)) {
                            fs::path pRoot = Core::PathResolver::GetProjectRoot() / resolved;
                            if (fs::exists(pRoot, ec)) resolved = pRoot;
                        }
                        std::ifstream fin(resolved);
                        if (fin.is_open()) {
                            try {
                                nlohmann::json sj;
                                fin >> sj;
                                if (sj.contains("sequences") && sj["sequences"].is_array()) {
                                    for (auto& seq : sj["sequences"]) {
                                        if (seq.contains("directions") && seq["directions"].is_array()) {
                                            for (auto& d : seq["directions"]) {
                                                if (d.contains("assetPath") && d["assetPath"].is_string()) {
                                                    std::string ap = d["assetPath"].get<std::string>();
                                                    if (!ap.empty()) d["assetPath"] = packFlipbookOrTex(ap);
                                                }
                                            }
                                        }
                                    }
                                }
                                const std::string vpath = StrataPakWriter::NormalizeVirtualPath("Sprites/" + resolved.filename().string());
                                if (packedFiles.insert(vpath).second) {
                                    pak.AddString(vpath, sj.dump(2));
                                    rep.packedAssets++;
                                }
                                return vpath;
                            } catch (...) {}
                        }
                        return packExternalFile(rawSrc, "Sprites");
                    };

                    if (zd.contains("animSourcePath") && !zd["animSourcePath"].get<std::string>().empty())
                        zd["animSourcePath"] = packAnimSource(zd["animSourcePath"].get<std::string>());
                    if (zd.contains("animLogicGraphPath") && !zd["animLogicGraphPath"].get<std::string>().empty()) {
                        const std::string rawBp = zd["animLogicGraphPath"].get<std::string>();
                        fs::path resolved = rawBp;
                        if (!fs::exists(resolved, ec)) {
                            fs::path pRoot = Core::PathResolver::GetProjectRoot() / resolved;
                            if (fs::exists(pRoot, ec)) resolved = pRoot;
                        }
                        std::ifstream fin(resolved);
                        if (fin.is_open()) {
                            try {
                                nlohmann::json bj;
                                fin >> bj;
                                if (bj.contains("animSourcePath") && bj["animSourcePath"].is_string()) {
                                    std::string sp = bj["animSourcePath"].get<std::string>();
                                    if (!sp.empty()) bj["animSourcePath"] = packAnimSource(sp);
                                }
                                const std::string vpath = StrataPakWriter::NormalizeVirtualPath("Sprites/" + resolved.filename().string());
                                if (packedFiles.insert(vpath).second) {
                                    pak.AddString(vpath, bj.dump(2));
                                    rep.packedAssets++;
                                }
                                zd["animLogicGraphPath"] = vpath;
                            } catch (...) {
                                zd["animLogicGraphPath"] = packExternalFile(rawBp, "Sprites");
                            }
                        } else {
                            zd["animLogicGraphPath"] = packExternalFile(rawBp, "Sprites");
                        }
                    }
                }

                // Pack Enemy Random S2D Variant Pool (.schar2d.json / .sanimbp.json / .sanimsrc.json / .sflip.json / .png)
                if (ent.contains("aiAgent") && ent["aiAgent"].is_object() &&
                    ent["aiAgent"].contains("spriteVariantPool") && ent["aiAgent"]["spriteVariantPool"].is_array()) {
                    for (auto& vp : ent["aiAgent"]["spriteVariantPool"]) {
                        if (!vp.is_string() || vp.get<std::string>().empty()) continue;
                        const std::string rawV = vp.get<std::string>();
                        std::string lowV = rawV;
                        for (auto& c : lowV) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        auto endsV = [&](const char* suf) {
                            const size_t n = std::strlen(suf);
                            return lowV.size() >= n && lowV.compare(lowV.size() - n, n, suf) == 0;
                        };
                        if (endsV(".schar2d.json")) {
                            fs::path res = rawV;
                            if (!fs::exists(res, ec)) {
                                fs::path pRoot = Core::PathResolver::GetProjectRoot() / res;
                                if (fs::exists(pRoot, ec)) res = pRoot;
                            }
                            std::ifstream fin(res);
                            if (fin.is_open()) {
                                try {
                                    nlohmann::json cj;
                                    fin >> cj;
                                    if (cj.contains("texturePath") && cj["texturePath"].is_string() && !cj["texturePath"].get<std::string>().empty())
                                        cj["texturePath"] = packExternalFile(cj["texturePath"].get<std::string>(), "Textures");
                                    if (cj.contains("flipbookPath") && cj["flipbookPath"].is_string() && !cj["flipbookPath"].get<std::string>().empty())
                                        cj["flipbookPath"] = packFlipbookOrTex(cj["flipbookPath"].get<std::string>());
                                    if (cj.contains("animSourcePath") && cj["animSourcePath"].is_string() && !cj["animSourcePath"].get<std::string>().empty())
                                        cj["animSourcePath"] = packExternalFile(cj["animSourcePath"].get<std::string>(), "Sprites");
                                    if (cj.contains("animLogicGraphPath") && cj["animLogicGraphPath"].is_string() && !cj["animLogicGraphPath"].get<std::string>().empty())
                                        cj["animLogicGraphPath"] = packExternalFile(cj["animLogicGraphPath"].get<std::string>(), "Sprites");
                                    const std::string vpath = StrataPakWriter::NormalizeVirtualPath("Sprites/" + res.filename().string());
                                    if (packedFiles.insert(vpath).second) {
                                        pak.AddString(vpath, cj.dump(2));
                                        rep.packedAssets++;
                                    }
                                    vp = vpath;
                                } catch (...) {
                                    vp = packExternalFile(rawV, "Sprites");
                                }
                            }
                        } else if (endsV(".sanimsrc.json") || endsV(".sanimbp.json")) {
                            vp = packExternalFile(rawV, "Sprites");
                        } else {
                            vp = packFlipbookOrTex(rawV);
                        }
                    }
                }
            }
        }

        // Pack HDRI Environment map if configured in scene settings
        if (sceneJson.contains("settings") && sceneJson["settings"].is_object() &&
            sceneJson["settings"].contains("environment") && sceneJson["settings"]["environment"].is_object()) {
            auto& envJ = sceneJson["settings"]["environment"];
            std::string hdr = envJ.value("hdrPath", std::string(""));
            if (!hdr.empty()) envJ["hdrPath"] = packExternalFile(hdr, "Environment");
        }

        // Pack companion StrataBake GI (.sbake), NavMesh (.snav.json), HUD (.sui.json), Shaders & Extra Scenes
        if (!cfg.bakedGiPath.empty() && fs::exists(cfg.bakedGiPath, ec)) {
            if (pak.AddFileFromDisk("Scenes/main.strata.sbake", cfg.bakedGiPath)) rep.packedAssets++;
        }
        if (!cfg.navMeshJson.empty()) {
            pak.AddString("Scenes/NavMesh.snav.json", cfg.navMeshJson);
            rep.packedAssets++;
        }
        if (!cfg.hudJson.empty()) {
            pak.AddString("UI/HUD.sui.json", cfg.hudJson);
            rep.packedAssets++;
        }
        for (const auto& extraSc : cfg.extraScenes) {
            packExternalFile(extraSc, "Scenes");
        }
        const fs::path shadersDir = Core::PathResolver::GetShadersDir();
        if (fs::exists(shadersDir, ec)) {
            for (const auto& sh : fs::directory_iterator(shadersDir, ec)) {
                if (sh.is_regular_file() && sh.path().extension() == ".hlsl") {
                    const std::string sv = StrataPakWriter::NormalizeVirtualPath("Shaders/" + sh.path().filename().string());
                    if (packedFiles.insert(sv).second && pak.AddFileFromDisk(sv, sh.path().string())) {
                        rep.packedAssets++;
                    }
                }
            }
        }

        const std::string startupSceneVPath = "Scenes/main.strata.json";
        pak.AddString(startupSceneVPath, sceneJson.dump(2));
        rep.packedAssets++;

        // 2. Write game.manifest both inside .spak and next to the .exe
        nlohmann::json manifest;
        manifest["projectName"]  = safeName;
        manifest["startupScene"] = startupSceneVPath;
        manifest["pakFile"]      = "Game.spak";
        manifest["width"]        = cfg.windowWidth;
        manifest["height"]       = cfg.windowHeight;
        manifest["fullscreen"]   = cfg.fullscreen;
        manifest["vsync"]        = cfg.vsync;
        manifest["rhiBackend"]   = cfg.rhiBackend;

        pak.AddString("game.manifest", manifest.dump(2));

        const fs::path pakOutPath = outFolder / "Game.spak";
        if (!pak.WriteToFile(pakOutPath.string())) {
            rep.errorMessage = "Fallo al escribir archivo Game.spak en: " + pakOutPath.string();
            return rep;
        }

        {
            std::ofstream mout(outFolder / "game.manifest");
            if (mout.is_open()) mout << manifest.dump(2);
        }

        // 3. Copy StrataRuntime.exe -> <ProjectName>.exe (+ sibling runtime DLLs if present)
        const fs::path exeOutPath = outFolder / (safeName + ".exe");
        fs::copy_file(runtimeTemplate, exeOutPath, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            rep.errorMessage = "Error copiando StrataRuntime.exe a " + exeOutPath.string() + ": " + ec.message();
            return rep;
        }

        const fs::path templateDir = runtimeTemplate.parent_path();
        for (const auto& entry : fs::directory_iterator(templateDir, ec)) {
            if (!entry.is_regular_file()) continue;
            if (entry.path().extension() == ".dll") {
                fs::copy_file(entry.path(), outFolder / entry.path().filename(), fs::copy_options::overwrite_existing, ec);
            }
        }

        rep.success       = true;
        rep.outputFolder  = fs::path(outFolder).make_preferred().string();
        rep.outputExePath = fs::path(exeOutPath).make_preferred().string();
        rep.outputPakPath = fs::path(pakOutPath).make_preferred().string();
        return rep;
    }

private:
    static std::string SanitizeProjectName(const std::string& raw) {
        std::string out;
        out.reserve(raw.size());
        for (char c : raw) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') {
                out.push_back(c);
            } else if (c == ' ') {
                out.push_back('_');
            }
        }
        return out.empty() ? "StrataGame" : out;
    }
};

} // namespace StrataEngine::Assets
