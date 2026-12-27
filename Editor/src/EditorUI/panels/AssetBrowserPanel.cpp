#include "EditorUI/panels/AssetBrowserPanel.hpp"
#include "Assets/MaterialAssetManager.hpp"
#include "Core/ConstructAsset.hpp"
#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Core/S2DAnimAsset.hpp"
#include "Core/SpriteAsset.hpp"
#include "Editor/EditorContext.hpp"
#include "Gameplay/S2DAnimRuntime.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "EditorUI/panels/construct/ConstructEditorPanel.hpp"
#include "EditorUI/panels/material/MaterialGraphTypes.hpp"
#include "RHI/TextureLoader.hpp"
#include "Renderer/EnvironmentSettings.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine {

namespace {

constexpr const char* kContentRoot = "E:/StrataEngine/Content";

std::string ToLowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool ContainsCI(const std::string& text, const char* query) {
    if (!query || query[0] == '\0') return true;
    return ToLowerStr(text).find(ToLowerStr(query)) != std::string::npos;
}

bool EndsWithCI(const std::string& text, const std::string& suffix) {
    if (suffix.size() > text.size()) return false;
    return ToLowerStr(text.substr(text.size() - suffix.size())) == ToLowerStr(suffix);
}

std::string SanitizeName(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            out.push_back('_');
        } else {
            out.push_back(c);
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    return out;
}

enum class AssetKind {
    Folder,
    Scene,
    Construct,
    StaticMesh,
    Model,
    Hdr,
    Texture,
    Material,
    NodeCode,
    Prefab,
    Audio,
    Flipbook,
    S2DAnimSource,
    S2DAnimLogicGraph,
    Character2DPreset,
    Other
};

AssetKind ClassifyPath(const std::filesystem::path& p, bool isDir) {
    if (isDir) return AssetKind::Folder;
    const std::string name = p.filename().string();
    const std::string ext  = ToLowerStr(p.extension().string());

    if (EndsWithCI(name, ".strata.json")) return AssetKind::Scene;
    if (EndsWithCI(name, ".scon.json"))   return AssetKind::Construct;
    if (EndsWithCI(name, ".smesh.json"))  return AssetKind::StaticMesh;
    if (EndsWithCI(name, ".smat.json"))   return AssetKind::Material;
    if (EndsWithCI(name, ".sflip.json"))    return AssetKind::Flipbook;
    if (EndsWithCI(name, ".sanimsrc.json")) return AssetKind::S2DAnimSource;
    if (EndsWithCI(name, ".sanimbp.json"))  return AssetKind::S2DAnimLogicGraph;
    if (EndsWithCI(name, ".schar2d.json"))  return AssetKind::Character2DPreset;
    if (EndsWithCI(name, ".snc.json") || EndsWithCI(name, ".sbp.json") || EndsWithCI(name, ".smg.json")) return AssetKind::NodeCode;
    if (EndsWithCI(name, ".prefab.json")) return AssetKind::Prefab;
    if (ext == ".glb" || ext == ".gltf" || ext == ".obj" || ext == ".fbx") return AssetKind::Model;
    if (ext == ".hdr") return AssetKind::Hdr;
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp") return AssetKind::Texture;
    if (ext == ".wav" || ext == ".ogg" || ext == ".mp3") return AssetKind::Audio;
    return AssetKind::Other;
}

const char* KindBadge(AssetKind k) noexcept {
    switch (k) {
        case AssetKind::Folder:     return "[DIR]";
        case AssetKind::Scene:      return "[SCENE]";
        case AssetKind::Construct:  return "[CONSTRUCT]";
        case AssetKind::StaticMesh: return "[SMESH]";
        case AssetKind::Model:      return "[MODEL]";
        case AssetKind::Hdr:        return "[HDRI]";
        case AssetKind::Texture:    return "[TEX]";
        case AssetKind::Material:   return "[MAT]";
        case AssetKind::NodeCode:   return "[CODE]";
        case AssetKind::Prefab:     return "[PREFAB]";
        case AssetKind::Audio:      return "[AUDIO]";
        case AssetKind::Flipbook:         return "[2D-ANIM]";
        case AssetKind::S2DAnimSource:     return "[S2D-SRC]";
        case AssetKind::S2DAnimLogicGraph:  return "[S2D-ASM]";
        case AssetKind::Character2DPreset: return "[S2D-CHAR]";
        default:                    return "[FILE]";
    }
}

ImVec4 KindColor(AssetKind k) noexcept {
    switch (k) {
        case AssetKind::Folder:     return ImVec4(0.95f, 0.80f, 0.35f, 1.0f);
        case AssetKind::Scene:      return ImVec4(0.35f, 0.85f, 0.98f, 1.0f);
        case AssetKind::Construct:  return ImVec4(0.28f, 0.88f, 0.85f, 1.0f);
        case AssetKind::StaticMesh: return ImVec4(0.32f, 0.72f, 1.00f, 1.0f);
        case AssetKind::Model:      return ImVec4(0.55f, 0.90f, 0.45f, 1.0f);
        case AssetKind::Hdr:        return ImVec4(1.00f, 0.85f, 0.25f, 1.0f);
        case AssetKind::Texture:    return ImVec4(0.95f, 0.55f, 0.75f, 1.0f);
        case AssetKind::Material:   return ImVec4(0.75f, 0.55f, 0.98f, 1.0f);
        case AssetKind::NodeCode:   return ImVec4(0.45f, 0.85f, 1.00f, 1.0f);
        case AssetKind::Prefab:     return ImVec4(0.98f, 0.65f, 0.30f, 1.0f);
        case AssetKind::Audio:      return ImVec4(0.40f, 0.92f, 0.72f, 1.0f);
        case AssetKind::Flipbook:         return ImVec4(0.98f, 0.58f, 0.32f, 1.0f);
        case AssetKind::S2DAnimSource:     return ImVec4(0.42f, 0.88f, 0.62f, 1.0f);
        case AssetKind::S2DAnimLogicGraph:  return ImVec4(0.32f, 0.78f, 0.98f, 1.0f);
        case AssetKind::Character2DPreset: return ImVec4(0.95f, 0.75f, 0.25f, 1.0f);
        default:                    return ImVec4(0.75f, 0.78f, 0.82f, 1.0f);
    }
}

void DrawAssetVectorIcon(ImDrawList* dl, AssetKind kind, ImVec2 pMin, ImVec2 pMax) noexcept {
    const f32 w  = pMax.x - pMin.x;
    const f32 h  = pMax.y - pMin.y;
    const f32 cx = (pMin.x + pMax.x) * 0.5f;
    const f32 cy = (pMin.y + pMax.y) * 0.5f;
    const f32 r  = std::min(w, h) * 0.34f;
    const ImVec4 kc = KindColor(kind);
    const ImU32 colMain = ImGui::ColorConvertFloat4ToU32(kc);
    const ImU32 colDark = ImGui::ColorConvertFloat4ToU32(ImVec4(kc.x * 0.45f, kc.y * 0.45f, kc.z * 0.45f, 1.0f));
    const ImU32 colLite = ImGui::ColorConvertFloat4ToU32(ImVec4(std::min(kc.x * 1.25f, 1.0f), std::min(kc.y * 1.25f, 1.0f), std::min(kc.z * 1.25f, 1.0f), 1.0f));

    switch (kind) {
        case AssetKind::Folder: {
            ImVec2 fMin(cx - r * 1.15f, cy - r * 0.72f);
            ImVec2 fMax(cx + r * 1.15f, cy + r * 0.82f);
            dl->AddRectFilled(ImVec2(fMin.x, fMin.y - r * 0.28f), ImVec2(fMin.x + r * 0.95f, fMin.y + r * 0.12f), colDark, 3.0f);
            dl->AddRectFilled(fMin, fMax, colMain, 4.0f);
            dl->AddRectFilled(ImVec2(fMin.x, fMin.y + r * 0.18f), fMax, colLite, 4.0f);
            break;
        }
        case AssetKind::Material: {
            dl->AddCircleFilled(ImVec2(cx, cy), r, colDark, 28);
            dl->AddCircleFilled(ImVec2(cx - r * 0.08f, cy - r * 0.08f), r * 0.86f, colMain, 28);
            dl->AddCircleFilled(ImVec2(cx - r * 0.32f, cy - r * 0.32f), r * 0.28f, IM_COL32(255, 255, 255, 195), 16);
            dl->AddCircle(ImVec2(cx, cy), r, colLite, 28, 1.5f);
            break;
        }
        case AssetKind::StaticMesh:
        case AssetKind::Model: {
            ImVec2 top(cx, cy - r);
            ImVec2 mid(cx, cy);
            ImVec2 bot(cx, cy + r);
            ImVec2 tl(cx - r * 0.9f, cy - r * 0.45f);
            ImVec2 tr(cx + r * 0.9f, cy - r * 0.45f);
            ImVec2 bl(cx - r * 0.9f, cy + r * 0.45f);
            ImVec2 br(cx + r * 0.9f, cy + r * 0.45f);
            dl->AddQuadFilled(top, tr, mid, tl, colLite);
            dl->AddQuadFilled(tl, mid, bot, bl, colMain);
            dl->AddQuadFilled(mid, tr, br, bot, colDark);
            dl->AddLine(top, tr, IM_COL32(255, 255, 255, 110), 1.2f);
            dl->AddLine(top, tl, IM_COL32(255, 255, 255, 110), 1.2f);
            dl->AddLine(mid, bot, IM_COL32(0, 0, 0, 110), 1.2f);
            break;
        }
        case AssetKind::Scene: {
            ImVec2 b0(cx - r * 1.1f, cy - r * 0.8f), b1(cx + r * 1.1f, cy + r * 0.8f);
            dl->AddRectFilled(b0, b1, colDark, 4.0f);
            dl->AddTriangleFilled(ImVec2(b0.x + 3, b1.y - 3), ImVec2(cx - r * 0.2f, cy - r * 0.1f), ImVec2(cx + r * 0.5f, b1.y - 3), colMain);
            dl->AddTriangleFilled(ImVec2(cx - r * 0.1f, b1.y - 3), ImVec2(cx + r * 0.45f, cy - r * 0.35f), ImVec2(b1.x - 3, b1.y - 3), colLite);
            dl->AddCircleFilled(ImVec2(b0.x + r * 0.45f, b0.y + r * 0.42f), r * 0.22f, IM_COL32(255, 230, 110, 240));
            dl->AddRect(b0, b1, colLite, 4.0f, 0, 1.3f);
            break;
        }
        case AssetKind::NodeCode: {
            ImVec2 a0(cx - r * 1.05f, cy - r * 0.55f), a1(cx - r * 0.25f, cy + r * 0.05f);
            ImVec2 b0(cx + r * 0.20f, cy - r * 0.05f), b1(cx + r * 1.05f, cy + r * 0.55f);
            dl->AddBezierCubic(ImVec2(a1.x, (a0.y + a1.y) * 0.5f), ImVec2(cx + r * 0.1f, (a0.y + a1.y) * 0.5f),
                               ImVec2(cx - r * 0.1f, (b0.y + b1.y) * 0.5f), ImVec2(b0.x, (b0.y + b1.y) * 0.5f), colLite, 2.0f);
            dl->AddRectFilled(a0, a1, colMain, 3.0f);
            dl->AddRectFilled(b0, b1, colMain, 3.0f);
            dl->AddRect(a0, a1, colLite, 3.0f);
            dl->AddRect(b0, b1, colLite, 3.0f);
            break;
        }
        case AssetKind::Audio: {
            const f32 heights[5] = { 0.35f, 0.85f, 0.55f, 1.0f, 0.45f };
            for (int i = 0; i < 5; ++i) {
                f32 bx = cx + (i - 2) * r * 0.42f;
                f32 bh = r * 0.85f * heights[i];
                dl->AddRectFilled(ImVec2(bx - r * 0.12f, cy - bh), ImVec2(bx + r * 0.12f, cy + bh), colMain, 2.0f);
            }
            break;
        }
        case AssetKind::Hdr: {
            dl->AddCircleFilled(ImVec2(cx, cy), r * 0.52f, colMain, 24);
            for (int i = 0; i < 8; ++i) {
                f32 a = static_cast<f32>(i) * 0.785398f;
                dl->AddLine(ImVec2(cx + std::cos(a) * r * 0.68f, cy + std::sin(a) * r * 0.68f),
                            ImVec2(cx + std::cos(a) * r * 1.05f, cy + std::sin(a) * r * 1.05f), colLite, 2.0f);
            }
            break;
        }
        default: {
            ImVec2 d0(cx - r * 0.78f, cy - r * 0.95f), d1(cx + r * 0.78f, cy + r * 0.95f);
            dl->AddRectFilled(d0, d1, colDark, 3.0f);
            dl->AddRect(d0, d1, colMain, 3.0f, 0, 1.5f);
            dl->AddLine(ImVec2(d0.x + r * 0.28f, cy - r * 0.3f), ImVec2(d1.x - r * 0.28f, cy - r * 0.3f), colLite, 1.5f);
            dl->AddLine(ImVec2(d0.x + r * 0.28f, cy + r * 0.1f), ImVec2(d1.x - r * 0.28f, cy + r * 0.1f), colLite, 1.5f);
            dl->AddLine(ImVec2(d0.x + r * 0.28f, cy + r * 0.5f), ImVec2(d1.x - r * 0.45f, cy + r * 0.5f), colLite, 1.5f);
            break;
        }
    }
}

void ApplyTextureToSelected(const std::string& texPath, int slot) {
    auto* reg = EditorContext::GetRegistry();
    const auto& sel = EditorContext::GetSelectedEntities();
    if (!reg || sel.empty()) {
        ConsolePanel::LogWarning("Select at least one entity to apply the texture.");
        return;
    }
    EditorContext::PushUndoSnapshot();
    u32 applied = 0;
    for (auto e : sel) {
        if (!reg->valid(e)) continue;
        auto& mat = reg->get_or_emplace<MaterialComponent>(e);
        if (slot == 0)      mat.albedoMapPath = texPath;
        else if (slot == 1) mat.normalMapPath = texPath;
        else if (slot == 2) mat.metallicRoughnessMapPath = texPath;
        applied++;
    }
    ConsolePanel::LogInfo("Texture applied to " + std::to_string(applied) + " entity(ies): " +
                          std::filesystem::path(texPath).filename().string());
}

void ApplyMaterialAssetToSelected(const std::string& matPath) {
    auto* reg = EditorContext::GetRegistry();
    const auto& sel = EditorContext::GetSelectedEntities();
    if (!reg || sel.empty()) {
        ConsolePanel::LogWarning("Select at least one entity to apply the material.");
        return;
    }
    MaterialComponent loaded{};
    if (!Assets::MaterialAssetManager::LoadMaterialFromFile(matPath, loaded)) {
        ConsolePanel::LogError("Failed to load material: " + matPath);
        return;
    }
    EditorContext::PushUndoSnapshot();
    u32 applied = 0;
    for (auto e : sel) {
        if (!reg->valid(e)) continue;
        reg->emplace_or_replace<MaterialComponent>(e, loaded);
        applied++;
    }
    ConsolePanel::LogInfo("Material '" + std::filesystem::path(matPath).filename().string() +
                          "' applied to " + std::to_string(applied) + " entity(ies).");
}

void ApplyHdrAsEnvironmentLight(const std::string& hdrPath) {
    auto& env = Renderer::GetGlobalEnvironmentSettings();
    env.SetHdr(hdrPath);
    ConsolePanel::LogInfo("[HDRI] Active environment light emitter: " +
                          std::filesystem::path(hdrPath).filename().string());
}

void ImportAssetIntoDirectory(const std::filesystem::path& targetDir) {
    char fileBuf[MAX_PATH] = {};
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(OPENFILENAMEA);
    ofn.hwndOwner   = GetActiveWindow();
    ofn.lpstrFilter =
        "Supported Assets (*.glb;*.gltf;*.obj;*.fbx;*.hdr;*.png;*.jpg;*.jpeg;*.bmp;*.wav;*.ogg;*.mp3)\0"
        "*.glb;*.gltf;*.obj;*.fbx;*.hdr;*.png;*.jpg;*.jpeg;*.bmp;*.wav;*.ogg;*.mp3\0"
        "3D Models (*.glb;*.gltf;*.obj;*.fbx)\0*.glb;*.gltf;*.obj;*.fbx\0"
        "HDRI Environment (*.hdr)\0*.hdr\0"
        "Textures (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0"
        "Audio (*.wav;*.ogg;*.mp3)\0*.wav;*.ogg;*.mp3\0"
        "All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = fileBuf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrTitle  = "Import Asset into Strata Content";
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetOpenFileNameA(&ofn)) return;

    namespace fs = std::filesystem;
    fs::path destDir = targetDir.empty() ? Core::PathResolver::GetContentDir() : targetDir;
    fs::path src(fileBuf);
    fs::path dst = destDir / src.filename();

    std::error_code ec;
    fs::create_directories(destDir, ec);
    if (fs::weakly_canonical(src, ec) != fs::weakly_canonical(dst, ec)) {
        fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            ConsolePanel::LogError("[Import] Failed to copy asset: " + src.filename().string());
            return;
        }
    }

    const std::string ext = ToLowerStr(dst.extension().string());
    ConsolePanel::LogInfo("[Import] Imported: " + dst.filename().string());

    if (ext == ".hdr") {
        ApplyHdrAsEnvironmentLight(dst.string());
    } else if (ext == ".glb" || ext == ".gltf" || ext == ".obj" || ext == ".fbx") {
        fs::path outDir = dst.parent_path() / dst.stem();
        EditorContext::ImportGltfAsStaticMeshes(dst.string(), outDir.string());

        // Export materials (.smat.json) into <Model>/Materials/ so they appear in Asset Explorer
        if (const Assets::SceneAsset* scn = Assets::StaticMeshCache::Get().GetOrLoadScene(dst.string())) {
            if (!scn->materials.empty()) {
                fs::path matDir = outDir / "Materials";
                fs::create_directories(matDir, ec);
                for (size_t mi = 0; mi < scn->materials.size(); ++mi) {
                    const auto& srcMat = scn->materials[mi];
                    MaterialComponent mc{};
                    mc.albedo    = Vec3(srcMat.albedoColor.x, srcMat.albedoColor.y, srcMat.albedoColor.z);
                    mc.metallic  = srcMat.metallic;
                    mc.roughness = srcMat.roughness;
                    mc.emissive  = Vec3(srcMat.emissiveColor.x, srcMat.emissiveColor.y, srcMat.emissiveColor.z);
                    mc.albedoMapPath            = srcMat.albedoMap;
                    mc.normalMapPath            = srcMat.normalMap;
                    mc.metallicRoughnessMapPath = !srcMat.metallicMap.empty() ? srcMat.metallicMap : srcMat.roughnessMap;
                    const fs::path matFile = matDir / (dst.stem().string() + "_Mat_" + std::to_string(mi) + ".smat.json");
                    Assets::MaterialAssetManager::SaveMaterialToFile(mc, matFile.string());
                }
            }
        }

        EditorContext::SpawnGltfModel(dst.string());
    }
}

void OpenInExplorer(const std::filesystem::path& p) {
    std::string target = std::filesystem::is_directory(p) ? p.string() : p.parent_path().string();
    ShellExecuteA(nullptr, "open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace

AssetBrowserPanel::AssetBrowserPanel()
    : rootDir_(Core::PathResolver::GetContentDir())
    , currentDir_(Core::PathResolver::GetContentDir())
{
    EnsureBaseDirectories();
}

void AssetBrowserPanel::EnsureBaseDirectories() const {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(rootDir_, ec);
    fs::create_directories(rootDir_ / "Constructs", ec);
    fs::create_directories(rootDir_ / "Scenes", ec);
    fs::create_directories(rootDir_ / "Models", ec);
    fs::create_directories(rootDir_ / "Textures", ec);
    fs::create_directories(rootDir_ / "Materials", ec);
    fs::create_directories(rootDir_ / "Prefabs", ec);
    fs::create_directories(rootDir_ / "Audio", ec);
}

void AssetBrowserPanel::DrawFolderTree(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return;

    std::vector<fs::path> subDirs;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.is_directory(ec)) {
            subDirs.push_back(entry.path());
        }
    }
    std::sort(subDirs.begin(), subDirs.end(), [](const fs::path& a, const fs::path& b) {
        return ToLowerStr(a.filename().string()) < ToLowerStr(b.filename().string());
    });

    const bool isRoot = (dir == rootDir_);
    const std::string label = isRoot ? "Content" : dir.filename().string();

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (isRoot) flags |= ImGuiTreeNodeFlags_DefaultOpen;
    if (subDirs.empty()) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (currentDir_ == dir) flags |= ImGuiTreeNodeFlags_Selected;

    ImGui::PushID(dir.string().c_str());
    bool opened = ImGui::TreeNodeEx(label.c_str(), flags);

    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) {
        currentDir_ = dir;
        selectedPath_.clear();
    }

    if (ImGui::BeginPopupContextItem()) {
        if (ImGui::MenuItem("Import Asset Here...")) {
            currentDir_ = dir;
            EditorContext::ImportModelInteractive(dir.string());
        }
        ImGui::Separator();
        if (ImGui::MenuItem("New Subfolder...")) {
            currentDir_ = dir;
            std::strncpy(newFolderName_, "NewFolder", sizeof(newFolderName_) - 1);
            openNewFolderPopup_ = true;
        }
        if (ImGui::MenuItem("Create Strata Construct (.scon.json)...")) {
            currentDir_ = dir;
            std::strncpy(newFileName_, "NewConstruct", sizeof(newFileName_) - 1);
            newFileTypeIndex_ = 1;
            openNewFilePopup_ = true;
        }
        if (ImGui::MenuItem("New Scene Here...")) {
            currentDir_ = dir;
            std::strncpy(newSceneName_, "NewScene", sizeof(newSceneName_) - 1);
            newSceneSaveCurrent_ = false;
            openNewScenePopup_ = true;
        }
        if (ImGui::MenuItem("Open in Explorer")) {
            OpenInExplorer(dir);
        }
        if (!isRoot) {
            ImGui::Separator();
            if (ImGui::MenuItem("Rename...")) {
                contextTargetPath_ = dir;
                std::strncpy(renameBuffer_, dir.filename().string().c_str(), sizeof(renameBuffer_) - 1);
                openRenamePopup_ = true;
            }
            if (ImGui::MenuItem("Delete Folder")) {
                contextTargetPath_ = dir;
                openDeletePopup_ = true;
            }
        }
        ImGui::EndPopup();
    }

    if (opened && !subDirs.empty()) {
        for (const auto& sub : subDirs) {
            DrawFolderTree(sub);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void AssetBrowserPanel::DrawToolbar() {
    namespace fs = std::filesystem;

    const bool canGoUp = (currentDir_ != rootDir_ && currentDir_.has_parent_path());
    ImGui::BeginDisabled(!canGoUp);
    if (ImGui::Button("Up")) {
        currentDir_ = currentDir_.parent_path();
        selectedPath_.clear();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("Import")) {
        EditorContext::ImportModelInteractive(currentDir_.string());
    }

    ImGui::SameLine();
    if (ImGui::Button("+ Folder")) {
        std::strncpy(newFolderName_, "NewFolder", sizeof(newFolderName_) - 1);
        openNewFolderPopup_ = true;
    }

    ImGui::SameLine();
    if (ImGui::Button("+ Construct")) {
        std::strncpy(newFileName_, "NewConstruct", sizeof(newFileName_) - 1);
        newFileTypeIndex_ = 1;
        openNewFilePopup_ = true;
    }

    ImGui::SameLine();
    if (ImGui::Button("+ Scene")) {
        std::strncpy(newSceneName_, "NewScene", sizeof(newSceneName_) - 1);
        newSceneSaveCurrent_ = false;
        openNewScenePopup_ = true;
    }

    ImGui::SameLine();
    if (ImGui::Button("+ File")) {
        std::strncpy(newFileName_, "NewAsset", sizeof(newFileName_) - 1);
        newFileTypeIndex_ = 0;
        openNewFilePopup_ = true;
    }

    ImGui::SameLine();
    if (ImGui::Button("Explorer")) {
        OpenInExplorer(currentDir_);
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(175.0f);
    ImGui::InputTextWithHint("##AssetSearch", "Search assets...", searchBuffer_, sizeof(searchBuffer_));

    ImGui::SameLine();
    if (ImGui::SmallButton(gridView_ ? "Grid" : "List")) {
        gridView_ = !gridView_;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cambiar entre Grid View (Strata) y List View");
    if (gridView_) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(68.0f);
        StrataUI::SliderFloat("##ThumbSz", &thumbnailSize_, 64.0f, 144.0f, "%.0fpx");
    }

    ImGui::SameLine();
    std::error_code ec;
    fs::path rel = fs::relative(currentDir_, rootDir_, ec);
    if (ImGui::SmallButton("Content")) {
        currentDir_ = rootDir_;
    }
    if (!ec && rel != "." && !rel.empty()) {
        fs::path accum = rootDir_;
        for (const auto& part : rel) {
            accum /= part;
            ImGui::SameLine();
            ImGui::TextDisabled(">");
            ImGui::SameLine();
            if (ImGui::SmallButton(part.string().c_str())) {
                currentDir_ = accum;
            }
        }
    }
}

void AssetBrowserPanel::DrawContentArea() {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(currentDir_, ec)) {
        currentDir_ = rootDir_;
    }

    struct EntryItem {
        fs::path    path;
        std::string name;
        bool        isDir = false;
        AssetKind   kind  = AssetKind::Other;
        u64         sizeBytes = 0;
    };

    std::vector<EntryItem> items;
    for (const auto& entry : fs::directory_iterator(currentDir_, ec)) {
        const bool isDir = entry.is_directory(ec);
        const std::string name = entry.path().filename().string();
        if (!ContainsCI(name, searchBuffer_)) continue;

        EntryItem item{};
        item.path  = entry.path();
        item.name  = name;
        item.isDir = isDir;
        item.kind  = ClassifyPath(entry.path(), isDir);
        if (!isDir) {
            item.sizeBytes = entry.file_size(ec);
        }
        items.push_back(std::move(item));
    }

    std::sort(items.begin(), items.end(), [](const EntryItem& a, const EntryItem& b) {
        if (a.isDir != b.isDir) return a.isDir > b.isDir;
        return ToLowerStr(a.name) < ToLowerStr(b.name);
    });

    if (items.empty()) {
        ImGui::TextDisabled("Empty folder. Use 'Import', '+ Folder', '+ Construct' or '+ Scene' to add content.");
    }

    auto triggerDoubleClick = [&](const EntryItem& item) {
        if (item.isDir) {
            currentDir_ = item.path;
            selectedPath_.clear();
        } else if (item.kind == AssetKind::Scene) {
            EditorContext::LoadScene(item.path.string());
        } else if (item.kind == AssetKind::Construct) {
            ConstructEditorRequest::Get().pendingOpenPath = item.path.string();
        } else if (item.kind == AssetKind::StaticMesh) {
            EditorContext::SpawnStaticMesh(item.path.string());
        } else if (item.kind == AssetKind::Model) {
            EditorContext::SpawnGltfModel(item.path.string());
        } else if (item.kind == AssetKind::Hdr) {
            ApplyHdrAsEnvironmentLight(item.path.string());
        } else if (item.kind == AssetKind::Prefab) {
            EditorContext::SpawnPrefab(item.path.string());
        } else if (item.kind == AssetKind::Texture) {
            ApplyTextureToSelected(item.path.string(), 0);
        } else if (item.kind == AssetKind::Material) {
            MaterialGraph::MaterialGraphRequest::Get().RequestOpenAsset(item.path.string());
        } else if (item.kind == AssetKind::Flipbook) {
            Sprites::SpriteEditorRequest::Get().OpenFlipbook(item.path.string());
        } else if (item.kind == AssetKind::S2DAnimSource) {
            S2DAnim::S2DAnimEditorRequest::Get().OpenSource(item.path.string());
        } else if (item.kind == AssetKind::S2DAnimLogicGraph) {
            S2DAnim::S2DAnimEditorRequest::Get().OpenLogicGraph(item.path.string());
        } else if (item.kind == AssetKind::Character2DPreset) {
            auto* reg = EditorContext::GetRegistry();
            auto  sel = EditorContext::GetSelectedEntity();
            if (reg && reg->valid(sel)) {
                EditorContext::PushUndoSnapshot();
                if (Gameplay::S2DAnimRuntime::ApplyVariantPathToEntity(reg, sel, item.path.string())) {
                    ConsolePanel::LogInfo("Personaje S2D aplicado a la entidad seleccionada.");
                }
            }
        }
    };

    auto drawContextMenu = [&](const EntryItem& item) {
        if (ImGui::BeginPopupContextItem()) {
            selectedPath_ = item.path;
            if (item.isDir) {
                if (ImGui::MenuItem("Open Folder")) {
                    currentDir_ = item.path;
                    selectedPath_.clear();
                }
            } else {
                if (item.kind == AssetKind::Scene) {
                    if (ImGui::MenuItem("Open Scene")) EditorContext::LoadScene(item.path.string());
                    if (ImGui::MenuItem("Overwrite with Current Scene")) EditorContext::SaveScene(item.path.string());
                    ImGui::Separator();
                } else if (item.kind == AssetKind::Construct) {
                    if (ImGui::MenuItem("Open in Construct Editor")) {
                        ConstructEditorRequest::Get().pendingOpenPath = item.path.string();
                    }
                    if (ImGui::MenuItem("Spawn Construct in Scene")) {
                        EditorContext::SpawnConstruct(item.path.string());
                    }
                    ImGui::Separator();
                } else if (item.kind == AssetKind::StaticMesh) {
                    if (ImGui::MenuItem("Spawn Static Mesh in Scene")) {
                        EditorContext::SpawnStaticMesh(item.path.string());
                    }
                    ImGui::Separator();
                } else if (item.kind == AssetKind::Model) {
                    if (ImGui::MenuItem("Decompose into Static Meshes (.smesh.json)")) {
                        fs::path outDir = item.path.parent_path() / item.path.stem();
                        EditorContext::ImportGltfAsStaticMeshes(item.path.string(), outDir.string());
                    }
                    if (ImGui::MenuItem("Spawn Full Model in Scene")) {
                        EditorContext::SpawnGltfModel(item.path.string());
                    }
                    ImGui::Separator();
                } else if (item.kind == AssetKind::Hdr) {
                    if (ImGui::MenuItem("Set as HDRI Light Emitter (IBL + Skybox)")) {
                        ApplyHdrAsEnvironmentLight(item.path.string());
                    }
                    ImGui::Separator();
                } else if (item.kind == AssetKind::Prefab) {
                    if (ImGui::MenuItem("Spawn Prefab")) EditorContext::SpawnPrefab(item.path.string());
                    ImGui::Separator();
                } else if (item.kind == AssetKind::Texture) {
                    if (ImGui::MenuItem("Apply as Albedo Map"))             ApplyTextureToSelected(item.path.string(), 0);
                    if (ImGui::MenuItem("Apply as Normal Map"))             ApplyTextureToSelected(item.path.string(), 1);
                    if (ImGui::MenuItem("Apply as Metallic/Roughness Map")) ApplyTextureToSelected(item.path.string(), 2);
                    ImGui::Separator();
                } else if (item.kind == AssetKind::Material) {
                    if (ImGui::MenuItem("Open in Shader Graph")) {
                        MaterialGraph::MaterialGraphRequest::Get().RequestOpenAsset(item.path.string());
                    }
                    if (ImGui::MenuItem("Apply Material to Selected")) ApplyMaterialAssetToSelected(item.path.string());
                    ImGui::Separator();
                } else if (item.kind == AssetKind::Flipbook) {
                    if (ImGui::MenuItem("Open in 2D Sprite Studio")) {
                        Sprites::SpriteEditorRequest::Get().OpenFlipbook(item.path.string());
                    }
                    ImGui::Separator();
                } else if (item.kind == AssetKind::S2DAnimSource) {
                    if (ImGui::MenuItem("Open in 2D Anim Studio (S2D)")) {
                        S2DAnim::S2DAnimEditorRequest::Get().OpenSource(item.path.string());
                    }
                    ImGui::Separator();
                } else if (item.kind == AssetKind::S2DAnimLogicGraph) {
                    if (ImGui::MenuItem("Open in 2D Anim Studio (S2D)")) {
                        S2DAnim::S2DAnimEditorRequest::Get().OpenLogicGraph(item.path.string());
                    }
                    ImGui::Separator();
                } else if (item.kind == AssetKind::Character2DPreset) {
                    if (ImGui::MenuItem("Apply S2D Character to Selected")) {
                        auto* reg = EditorContext::GetRegistry();
                        auto  sel = EditorContext::GetSelectedEntity();
                        if (reg && reg->valid(sel)) {
                            EditorContext::PushUndoSnapshot();
                            Gameplay::S2DAnimRuntime::ApplyVariantPathToEntity(reg, sel, item.path.string());
                        }
                    }
                    ImGui::Separator();
                }
            }

            if (ImGui::MenuItem("Rename...")) {
                contextTargetPath_ = item.path;
                std::strncpy(renameBuffer_, item.name.c_str(), sizeof(renameBuffer_) - 1);
                openRenamePopup_ = true;
            }
            if (ImGui::MenuItem("Delete")) {
                contextTargetPath_ = item.path;
                openDeletePopup_ = true;
            }
            if (ImGui::MenuItem("Show in Explorer")) {
                OpenInExplorer(item.path);
            }
            ImGui::EndPopup();
        }
    };

    if (gridView_) {
        static std::unordered_map<std::string, RHI::DescriptorHandle> s_thumbCache;
        int loadsThisFrame = 0;
        constexpr int kMaxLoadsPerFrame = 3;

        const f32 pad    = 10.0f;
        const f32 cellW  = thumbnailSize_ + 18.0f;
        const f32 cardH  = thumbnailSize_ + 36.0f;
        const f32 availW = std::max(cellW, ImGui::GetContentRegionAvail().x);
        const int cols   = std::max(1, static_cast<int>(availW / (cellW + pad)));

        if (ImGui::BeginChild("AssetGridScroll", ImVec2(0.0f, 0.0f), false)) {
            int col = 0;
            for (const auto& item : items) {
                if (col > 0) ImGui::SameLine(0.0f, pad);
                ImGui::PushID(item.path.string().c_str());

                const ImVec2 p0 = ImGui::GetCursorScreenPos();
                const ImVec2 p1(p0.x + cellW, p0.y + cardH);
                const bool isSelected = (selectedPath_ == item.path);

                if (ImGui::InvisibleButton("##Card", ImVec2(cellW, cardH))) {
                    selectedPath_ = item.path;
                }
                const bool hovered = ImGui::IsItemHovered();
                if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    selectedPath_ = item.path;
                    triggerDoubleClick(item);
                }
                if (hovered) {
                    ImGui::SetTooltip("%s\n%s", item.name.c_str(), KindBadge(item.kind));
                }

                if (!item.isDir && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                    const std::string fullPath = item.path.string();
                    ImGui::SetDragDropPayload("STRATA_ASSET_PATH", fullPath.c_str(), fullPath.size() + 1);
                    ImGui::TextColored(KindColor(item.kind), "%s %s", KindBadge(item.kind), item.name.c_str());
                    ImGui::EndDragDropSource();
                }

                drawContextMenu(item);

                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImU32 bgCol = isSelected ? IM_COL32(46, 68, 98, 255)
                                  : (hovered   ? IM_COL32(42, 46, 56, 255) : IM_COL32(30, 33, 40, 255));
                const ImU32 borderCol = isSelected ? IM_COL32(95, 175, 255, 255) : IM_COL32(55, 60, 72, 220);
                dl->AddRectFilled(p0, p1, bgCol, 5.0f);
                dl->AddRect(p0, p1, borderCol, 5.0f, 0, isSelected ? 1.8f : 1.0f);

                const ImVec2 thumbMin(p0.x + 6.0f, p0.y + 6.0f);
                const ImVec2 thumbMax(p1.x - 6.0f, p0.y + thumbnailSize_);
                dl->AddRectFilled(thumbMin, thumbMax, IM_COL32(20, 22, 28, 255), 3.0f);

                bool drewGpuThumb = false;
                if (item.kind == AssetKind::Texture) {
                    const std::string pStr = item.path.string();
                    auto it = s_thumbCache.find(pStr);
                    if (it == s_thumbCache.end() && loadsThisFrame < kMaxLoadsPerFrame) {
                        auto srv = RHI::TextureLoader::Get().GetOrLoadSrv(pStr, false);
                        s_thumbCache[pStr] = srv;
                        it = s_thumbCache.find(pStr);
                        loadsThisFrame++;
                    }
                    if (it != s_thumbCache.end() && it->second.Valid()) {
                        dl->AddImage(static_cast<ImTextureID>(it->second.gpuPtr), thumbMin, thumbMax);
                        drewGpuThumb = true;
                    }
                }
                if (!drewGpuThumb) {
                    DrawAssetVectorIcon(dl, item.kind, thumbMin, thumbMax);
                }

                // Strata-style colored type accent bar under thumbnail
                const ImU32 accentCol = ImGui::ColorConvertFloat4ToU32(KindColor(item.kind));
                dl->AddRectFilled(ImVec2(p0.x + 1.0f, thumbMax.y + 1.0f), ImVec2(p1.x - 1.0f, thumbMax.y + 4.0f), accentCol);

                // Truncated asset label
                const ImVec2 textMin(p0.x + 5.0f, thumbMax.y + 7.0f);
                const ImVec2 textMax(p1.x - 5.0f, p1.y - 3.0f);
                dl->PushClipRect(textMin, textMax, true);
                dl->AddText(textMin, IM_COL32(232, 236, 244, 255), item.name.c_str());
                dl->PopClipRect();

                ImGui::PopID();
                col = (col + 1) % cols;
            }
        }
        ImGui::EndChild();
        return;
    }

    if (ImGui::BeginTable("AssetBrowserTable", 3,
        ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY))
    {
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 92.0f);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 85.0f);
        ImGui::TableHeadersRow();

        for (const auto& item : items) {
            ImGui::TableNextRow();
            ImGui::PushID(item.path.string().c_str());

            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(KindColor(item.kind), "%s", KindBadge(item.kind));

            ImGui::TableSetColumnIndex(1);
            const bool isSelected = (selectedPath_ == item.path);
            if (ImGui::Selectable(item.name.c_str(), isSelected,
                ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick))
            {
                selectedPath_ = item.path;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    triggerDoubleClick(item);
                }
            }

            if (!item.isDir && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                const std::string fullPath = item.path.string();
                ImGui::SetDragDropPayload("STRATA_ASSET_PATH", fullPath.c_str(), fullPath.size() + 1);
                ImGui::TextColored(KindColor(item.kind), "%s %s", KindBadge(item.kind), item.name.c_str());
                ImGui::EndDragDropSource();
            }

            drawContextMenu(item);

            ImGui::TableSetColumnIndex(2);
            if (item.isDir) {
                ImGui::TextDisabled("--");
            } else if (item.sizeBytes >= 1024ull * 1024ull) {
                ImGui::TextDisabled("%.1f MB", static_cast<f64>(item.sizeBytes) / (1024.0 * 1024.0));
            } else if (item.sizeBytes >= 1024ull) {
                ImGui::TextDisabled("%.1f KB", static_cast<f64>(item.sizeBytes) / 1024.0);
            } else {
                ImGui::TextDisabled("%llu B", static_cast<unsigned long long>(item.sizeBytes));
            }

            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void AssetBrowserPanel::DrawPopups() {
    namespace fs = std::filesystem;

    if (openNewFolderPopup_) { ImGui::OpenPopup("Create New Folder"); openNewFolderPopup_ = false; }
    if (ImGui::BeginPopupModal("Create New Folder", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Location: %s", currentDir_.string().c_str());
        ImGui::InputText("Folder Name", newFolderName_, sizeof(newFolderName_));
        if (ImGui::Button("Create", ImVec2(100, 0))) {
            std::string clean = SanitizeName(newFolderName_);
            if (!clean.empty()) {
                std::error_code ec;
                fs::path target = currentDir_ / clean;
                if (fs::create_directories(target, ec)) ConsolePanel::LogInfo("Folder created: " + target.string());
                else if (fs::exists(target)) ConsolePanel::LogWarning("Folder already exists: " + clean);
                else ConsolePanel::LogError("Failed to create folder: " + clean);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (openNewScenePopup_) { ImGui::OpenPopup("Create New Scene"); openNewScenePopup_ = false; }
    if (ImGui::BeginPopupModal("Create New Scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Location: %s", currentDir_.string().c_str());
        ImGui::InputText("Scene Name", newSceneName_, sizeof(newSceneName_));
        ImGui::Checkbox("Save current scene into this file", &newSceneSaveCurrent_);
        if (!newSceneSaveCurrent_) ImGui::Checkbox("Open new empty scene after creation", &newSceneOpenAfterCreate_);

        if (ImGui::Button("Create Scene", ImVec2(120, 0))) {
            std::string clean = SanitizeName(newSceneName_);
            if (!clean.empty()) {
                if (!EndsWithCI(clean, ".strata.json")) clean += ".strata.json";
                fs::path target = currentDir_ / clean;
                if (newSceneSaveCurrent_) {
                    EditorContext::SaveScene(target.string());
                } else {
                    std::ofstream out(target);
                    if (out.is_open()) {
                        nlohmann::json emptyScene;
                        emptyScene["entities"] = nlohmann::json::array();
                        out << emptyScene.dump(2);
                        out.close();
                        ConsolePanel::LogInfo("Scene file created: " + target.filename().string());
                        if (newSceneOpenAfterCreate_) EditorContext::LoadScene(target.string());
                    }
                }
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (openNewFilePopup_) { ImGui::OpenPopup("Create New Asset"); openNewFilePopup_ = false; }
    if (ImGui::BeginPopupModal("Create New Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Location: %s", currentDir_.string().c_str());
        const char* fileTypes[] = {
            "Scene (.strata.json)",
            "Strata Construct (.scon.json)",
            "Material (.smat.json)",
            "Prefab (.prefab.json)",
            "Config JSON (.json)",
            "Text / Notes (.txt)"
        };
        ImGui::Combo("Asset Type", &newFileTypeIndex_, fileTypes, 6);
        ImGui::InputText("Name", newFileName_, sizeof(newFileName_));

        if (ImGui::Button("Create", ImVec2(100, 0))) {
            std::string clean = SanitizeName(newFileName_);
            if (!clean.empty()) {
                const char* exts[] = { ".strata.json", ".scon.json", ".smat.json", ".prefab.json", ".json", ".txt" };
                const int idx = std::clamp(newFileTypeIndex_, 0, 5);
                const std::string ext = exts[idx];
                std::string stemName = clean;
                if (EndsWithCI(stemName, ext)) {
                    stemName = stemName.substr(0, stemName.size() - ext.size());
                } else {
                    clean += ext;
                }

                fs::path target = currentDir_ / clean;
                if (idx == 1) {
                    ConstructAsset def = ConstructAsset::CreateDefault(stemName.empty() ? "NewConstruct" : stemName);
                    if (SaveConstructToFile(def, target.string())) {
                        ConstructEditorRequest::Get().pendingOpenPath = target.string();
                        ConsolePanel::LogInfo("[Construct] Created: " + target.filename().string());
                    }
                } else if (idx == 2) {
                    MaterialComponent defaultMat{};
                    Assets::MaterialAssetManager::SaveMaterialToFile(defaultMat, target.string());
                    ConsolePanel::LogInfo("Material created: " + target.filename().string());
                } else {
                    std::ofstream out(target);
                    if (out.is_open()) {
                        if (idx == 0)      out << "{\n  \"entities\": []\n}\n";
                        else if (idx == 3) out << "{\n  \"name\": \"Prefab\"\n}\n";
                        else if (idx == 4) out << "{}\n";
                        else               out << "# Strata Engine File\n";
                    }
                    ConsolePanel::LogInfo("File created: " + target.filename().string());
                }
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (openRenamePopup_) { ImGui::OpenPopup("Rename Asset"); openRenamePopup_ = false; }
    if (ImGui::BeginPopupModal("Rename Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("New Name", renameBuffer_, sizeof(renameBuffer_));
        if (ImGui::Button("Rename", ImVec2(100, 0))) {
            std::string clean = SanitizeName(renameBuffer_);
            if (!clean.empty() && !contextTargetPath_.empty()) {
                fs::path newPath = contextTargetPath_.parent_path() / clean;
                std::error_code ec;
                fs::rename(contextTargetPath_, newPath, ec);
                if (!ec) {
                    if (currentDir_ == contextTargetPath_) currentDir_ = newPath;
                    if (selectedPath_ == contextTargetPath_) selectedPath_ = newPath;
                    ConsolePanel::LogInfo("Renamed to: " + clean);
                }
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (openDeletePopup_) { ImGui::OpenPopup("Confirm Delete"); openDeletePopup_ = false; }
    if (ImGui::BeginPopupModal("Confirm Delete", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Are you sure you want to delete:\n%s", contextTargetPath_.filename().string().c_str());
        if (ImGui::Button("Delete", ImVec2(100, 0))) {
            if (!contextTargetPath_.empty() && contextTargetPath_ != rootDir_) {
                std::error_code ec;
                if (currentDir_ == contextTargetPath_) currentDir_ = contextTargetPath_.parent_path();
                fs::remove_all(contextTargetPath_, ec);
                if (!ec) selectedPath_.clear();
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void AssetBrowserPanel::Render() noexcept {
    if (ImGui::Begin("Asset Explorer")) {
        DrawToolbar();
        ImGui::Separator();

        const auto activeContent = Core::PathResolver::GetContentDir();
        if (rootDir_ != activeContent) {
            rootDir_    = activeContent;
            currentDir_ = activeContent;
            EnsureBaseDirectories();
        }
        if (ImGui::BeginChild("AssetTreePane", ImVec2(210.0f, 0.0f), true)) {
            DrawFolderTree(rootDir_);
        }
        ImGui::EndChild();

        ImGui::SameLine();

        if (ImGui::BeginChild("AssetContentPane", ImVec2(0.0f, 0.0f), true)) {
            DrawContentArea();
        }
        ImGui::EndChild();

        DrawPopups();
    }
    ImGui::End();
}

} // namespace StrataEngine
