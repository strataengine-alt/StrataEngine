#include "EditorUI/panels/InspectorPanel.hpp"
#include "Animation/StrataAnimConstruct.hpp"
#include "Animation/StrataAutoRigger.hpp"
#include "Assets/AssetRegistry.hpp"
#include "Assets/MaterialAssetManager.hpp"
#include "Assets/StrataRetargeter.hpp"
#include "Core/ConstructAsset.hpp"
#include "Core/ECS.hpp"
#include "Core/Input.hpp"
#include "Core/PathResolver.hpp"
#include "Core/S2DAnimAsset.hpp"
#include "Core/SpriteAsset.hpp"
#include "Editor/EditorContext.hpp"
#include "Gameplay/AnimationRuntimeSystem.hpp"
#include "Gameplay/EnemyAISystem.hpp"
#include "Gameplay/S2DAnimRuntime.hpp"
#include "EditorUI/core/EditableWidgets.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "EditorUI/panels/nodecode/NodeCodeTypes.hpp"
#include "EditorUI/panels/material/MaterialGraphTypes.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <imgui.h>
#include <sstream>
#include <string>
#include <unordered_map>

namespace StrataEngine {

namespace {

std::string OpenTextureFileDialog(const char* title) {
    char fileBuf[MAX_PATH] = {};
    OPENFILENAMEA ofn{};
    ofn.lStructSize     = sizeof(OPENFILENAMEA);
    ofn.lpstrFilter     = "Images (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile       = fileBuf;
    ofn.nMaxFile        = MAX_PATH;
    ofn.lpstrInitialDir = "E:\\StrataEngine\\Content\\Textures";
    ofn.lpstrTitle      = title;
    ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameA(&ofn)) return std::string(fileBuf);
    return {};
}

std::string OpenMaterialFileDialog() {
    char fileBuf[MAX_PATH] = {};
    OPENFILENAMEA ofn{};
    ofn.lStructSize     = sizeof(OPENFILENAMEA);
    ofn.lpstrFilter     = "Strata Material (*.smat.json)\0*.smat.json\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile       = fileBuf;
    ofn.nMaxFile        = MAX_PATH;
    ofn.lpstrInitialDir = "E:\\StrataEngine\\Content\\Materials";
    ofn.lpstrTitle      = "Load Material Asset (.smat.json)";
    ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameA(&ofn)) return std::string(fileBuf);
    return {};
}

std::string SaveMaterialFileDialog(const std::string& defaultName) {
    char fileBuf[MAX_PATH] = {};
    std::strncpy(fileBuf, defaultName.c_str(), MAX_PATH - 1);
    OPENFILENAMEA ofn{};
    ofn.lStructSize     = sizeof(OPENFILENAMEA);
    ofn.lpstrFilter     = "Strata Material (*.smat.json)\0*.smat.json\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile       = fileBuf;
    ofn.nMaxFile        = MAX_PATH;
    ofn.lpstrInitialDir = "E:\\StrataEngine\\Content\\Materials";
    ofn.lpstrTitle      = "Save Material Asset (.smat.json)";
    ofn.lpstrDefExt     = "json";
    ofn.Flags           = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameA(&ofn)) {
        std::string res(fileBuf);
        if (res.size() < 10 || res.substr(res.size() - 10) != ".smat.json") res += ".smat.json";
        return res;
    }
    return {};
}

std::string OpenNodeCodeFileDialog() {
    char fileBuf[MAX_PATH] = {};
    OPENFILENAMEA ofn{};
    ofn.lStructSize     = sizeof(OPENFILENAMEA);
    ofn.lpstrFilter     = "Strata NodeCode (*.snc.json;*.sbp.json)\0*.snc.json;*.sbp.json\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile       = fileBuf;
    ofn.nMaxFile        = MAX_PATH;
    ofn.lpstrInitialDir = "E:\\StrataEngine\\Content";
    ofn.lpstrTitle      = "Select NodeCode Script (.snc.json)";
    ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameA(&ofn)) return std::string(fileBuf);
    return {};
}

bool IsNodeCodeFile(const std::string& path) {
    std::string low = path;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return low.size() >= 9 && (low.substr(low.size() - 9) == ".snc.json" || low.substr(low.size() - 9) == ".sbp.json");
}

void DrawTextureSlot(const char* label, std::string& pathRef, const char* idSuffix, bool& outChanged) {
    ImGui::PushID(idSuffix);
    const std::string display = pathRef.empty() ? "<None>" : std::filesystem::path(pathRef).filename().string();
    ImGui::Text("%s: %s", label, display.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("...")) {
        std::string chosen = OpenTextureFileDialog(label);
        if (!chosen.empty()) {
            EditorContext::PushUndoSnapshot();
            pathRef = chosen;
            outChanged = true;
        }
    }
    if (!pathRef.empty()) {
        ImGui::SameLine();
        if (ImGui::SmallButton("X")) {
            EditorContext::PushUndoSnapshot();
            pathRef.clear();
            outChanged = true;
        }
    }
    ImGui::PopID();
}

const ConstructAsset* GetCachedConstructAsset(const std::string& path, bool forceReload = false) {
    static std::unordered_map<std::string, ConstructAsset> s_cache;
    if (path.empty()) return nullptr;
    if (!forceReload) {
        if (auto it = s_cache.find(path); it != s_cache.end()) {
            return &it->second;
        }
    }
    ConstructAsset loaded{};
    if (!LoadConstructFromFile(path, loaded)) {
        return nullptr;
    }
    auto [it, _] = s_cache.insert_or_assign(path, std::move(loaded));
    return &it->second;
}

std::string FormatVec3(const Vec3& v) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%.4f,%.4f,%.4f", v.x, v.y, v.z);
    return std::string(buf);
}

bool ParseVec3(const std::string& s, Vec3& out) {
    f32 x = 0.0f, y = 0.0f, z = 0.0f;
    if (std::sscanf(s.c_str(), "%f,%f,%f", &x, &y, &z) == 3) {
        out = Vec3(x, y, z);
        return true;
    }
    return false;
}

void DrawExposedConstructOverrides(entt::registry* reg, entt::entity entity, const ConstructInstanceComponent& ci) {
    if (ImGui::CollapsingHeader("Construct Instance Overrides", ImGuiTreeNodeFlags_DefaultOpen)) {
        const std::string fileLabel = ci.constructPath.empty()
            ? "<None>"
            : std::filesystem::path(ci.constructPath).filename().string();
        ImGui::TextColored(ImVec4(0.28f, 0.88f, 0.85f, 1.0f), "Construct: %s", fileLabel.c_str());
        ImGui::SameLine();
        bool forceReload = ImGui::SmallButton("Reload##ReloadConstructMeta");

        const ConstructAsset* asset = GetCachedConstructAsset(ci.constructPath, forceReload);
        if (!asset) {
            ImGui::TextDisabled("Could not load Construct asset.");
            return;
        }

        bool anyExposed = false;
        auto* nc = reg->try_get<NodeCodeComponent>(entity);

        for (size_t i = 0; i < asset->variables.size(); ++i) {
            const auto& v = asset->variables[i];
            if (!v.exposeOnSpawn) continue;
            anyExposed = true;

            ImGui::PushID(static_cast<int>(9200 + i));
            const bool hasOverride = (nc != nullptr) && (nc->varOverrides.find(v.name) != nc->varOverrides.end());
            const std::string ovStr = hasOverride ? nc->varOverrides.at(v.name) : std::string();

            if (hasOverride) {
                ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.25f, 1.0f), "*");
                ImGui::SameLine();
            }

            if (v.typeName == "Float") {
                f32 val = v.floatVal;
                if (hasOverride) { try { val = std::stof(ovStr); } catch (...) {} }
                if (ImGui::DragFloat(v.name.c_str(), &val, 0.1f)) {
                    auto& ncRef = reg->get_or_emplace<NodeCodeComponent>(entity);
                    ncRef.varOverrides[v.name] = std::to_string(val);
                    nc = &ncRef;
                }
            } else if (v.typeName == "Int") {
                int val = v.intVal;
                if (hasOverride) { try { val = std::stoi(ovStr); } catch (...) {} }
                if (ImGui::DragInt(v.name.c_str(), &val)) {
                    auto& ncRef = reg->get_or_emplace<NodeCodeComponent>(entity);
                    ncRef.varOverrides[v.name] = std::to_string(val);
                    nc = &ncRef;
                }
            } else if (v.typeName == "Bool") {
                bool val = v.boolVal;
                if (hasOverride) { val = (ovStr == "1" || ovStr == "true" || ovStr == "True"); }
                if (ImGui::Checkbox(v.name.c_str(), &val)) {
                    EditorContext::PushUndoSnapshot();
                    auto& ncRef = reg->get_or_emplace<NodeCodeComponent>(entity);
                    ncRef.varOverrides[v.name] = val ? "true" : "false";
                    nc = &ncRef;
                }
            } else if (v.typeName == "Vector" || v.typeName == "Rotator") {
                Vec3 val = v.vecVal;
                if (hasOverride) { ParseVec3(ovStr, val); }
                if (ImGui::DragFloat3(v.name.c_str(), &val.x, 0.1f)) {
                    auto& ncRef = reg->get_or_emplace<NodeCodeComponent>(entity);
                    ncRef.varOverrides[v.name] = FormatVec3(val);
                    nc = &ncRef;
                }
            } else {
                std::string cur = hasOverride ? ovStr : v.strVal;
                char buf[128] = {};
                std::strncpy(buf, cur.c_str(), sizeof(buf) - 1);
                if (ImGui::InputText(v.name.c_str(), buf, sizeof(buf))) {
                    auto& ncRef = reg->get_or_emplace<NodeCodeComponent>(entity);
                    ncRef.varOverrides[v.name] = buf;
                    nc = &ncRef;
                }
            }

            if (hasOverride && nc) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Reset")) {
                    EditorContext::PushUndoSnapshot();
                    nc->varOverrides.erase(v.name);
                }
            }
            ImGui::PopID();
        }

        if (!anyExposed) {
            ImGui::TextDisabled("No exposed variables in this Construct.");
        }
    }
}

void DrawManualNodeCodeOverrides(NodeCodeComponent& nc) {
    if (ImGui::TreeNode("Variable Overrides (Manual)")) {
        static char s_newKey[64] = {};
        static char s_newVal[128] = {};
        ImGui::SetNextItemWidth(100.0f);
        ImGui::InputTextWithHint("##OvKey", "VarName", s_newKey, sizeof(s_newKey));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100.0f);
        ImGui::InputTextWithHint("##OvVal", "Value", s_newVal, sizeof(s_newVal));
        ImGui::SameLine();
        if (ImGui::SmallButton("+ Set") && s_newKey[0] != '\0') {
            EditorContext::PushUndoSnapshot();
            nc.varOverrides[s_newKey] = s_newVal;
            s_newKey[0] = '\0';
            s_newVal[0] = '\0';
        }

        std::string toErase;
        int idx = 0;
        for (auto& [k, v] : nc.varOverrides) {
            ImGui::PushID(idx++);
            char vbuf[128] = {};
            std::strncpy(vbuf, v.c_str(), sizeof(vbuf) - 1);
            ImGui::SetNextItemWidth(140.0f);
            if (ImGui::InputText(k.c_str(), vbuf, sizeof(vbuf))) {
                v = vbuf;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) {
                toErase = k;
            }
            ImGui::PopID();
        }
        if (!toErase.empty()) {
            EditorContext::PushUndoSnapshot();
            nc.varOverrides.erase(toErase);
        }
        ImGui::TreePop();
    }
}

} // namespace

void InspectorPanel::Render() noexcept {
    if (ImGui::Begin("Inspector")) {
        auto* reg = EditorContext::GetRegistry();
        const auto& selected = EditorContext::GetSelectedEntities();

        if (!reg || selected.empty()) {
            ImGui::TextDisabled("Ninguna entidad seleccionada.");
            ImGui::End();
            return;
        }

        if (selected.size() > 1) {
            ImGui::Text("Seleccion multiple: %zu entidades", selected.size());
            if (ImGui::Button("Group Selected (Ctrl+G)")) {
                EditorContext::GroupSelectedEntities("Group");
                ImGui::End();
                return;
            }
            ImGui::SameLine();
            if (ImGui::Button("Ocultar")) {
                EditorContext::PushUndoSnapshot();
                for (auto e : selected) if (reg->valid(e)) reg->get_or_emplace<TagComponent>(e).visible = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("Mostrar")) {
                EditorContext::PushUndoSnapshot();
                for (auto e : selected) if (reg->valid(e)) reg->get_or_emplace<TagComponent>(e).visible = true;
            }
            ImGui::Separator();

            if (ImGui::CollapsingHeader("Material (Multi-Edit)", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::SmallButton("Assign .smat.json to All...")) {
                    std::string matPath = OpenMaterialFileDialog();
                    MaterialComponent loaded{};
                    if (!matPath.empty() && Assets::MaterialAssetManager::LoadMaterialFromFile(matPath, loaded)) {
                        EditorContext::PushUndoSnapshot();
                        for (auto e : selected) if (reg->valid(e)) reg->emplace_or_replace<MaterialComponent>(e, loaded);
                    }
                }
                MaterialComponent* firstMat = nullptr;
                for (auto e : selected) {
                    if (reg->valid(e) && reg->all_of<MaterialComponent>(e)) { firstMat = &reg->get<MaterialComponent>(e); break; }
                }
                if (firstMat) {
                    Vec3 albedo = firstMat->albedo;
                    if (ImGui::ColorEdit3("Albedo", &albedo.x)) {
                        for (auto e : selected) if (reg->valid(e) && reg->all_of<MaterialComponent>(e)) reg->get<MaterialComponent>(e).albedo = albedo;
                    }
                    f32 metallic = firstMat->metallic;
                    if (StrataUI::SliderFloat("Metallic", &metallic, 0.0f, 1.0f)) {
                        for (auto e : selected) if (reg->valid(e) && reg->all_of<MaterialComponent>(e)) reg->get<MaterialComponent>(e).metallic = metallic;
                    }
                    f32 roughness = firstMat->roughness;
                    if (StrataUI::SliderFloat("Roughness", &roughness, 0.05f, 1.0f)) {
                        for (auto e : selected) if (reg->valid(e) && reg->all_of<MaterialComponent>(e)) reg->get<MaterialComponent>(e).roughness = roughness;
                    }
                }
            }
            ImGui::End();
            return;
        }

        entt::entity entity = selected.front();
        if (!reg->valid(entity)) { ImGui::End(); return; }

        auto& tag = reg->get_or_emplace<TagComponent>(entity);
        char nameBuf[128] = {};
        std::strncpy(nameBuf, tag.name.c_str(), sizeof(nameBuf) - 1);
        if (ImGui::InputText("Name", nameBuf, sizeof(nameBuf))) {
            if (ImGui::IsItemActivated()) EditorContext::PushUndoSnapshot();
            tag.name = nameBuf;
        }
        char tagBuf[64] = {};
        std::strncpy(tagBuf, tag.tag.c_str(), sizeof(tagBuf) - 1);
        if (ImGui::InputText("Tag", tagBuf, sizeof(tagBuf))) {
            if (ImGui::IsItemActivated()) EditorContext::PushUndoSnapshot();
            tag.tag = tagBuf;
        }
        if (ImGui::Checkbox("Visible", &tag.visible)) EditorContext::PushUndoSnapshot();
        ImGui::SameLine();
        if (ImGui::Checkbox("Locked", &tag.locked))   EditorContext::PushUndoSnapshot();

        // Group Edit Mode (select parts inside a group without ungrouping!)
        const bool isGroupEntity = (tag.tag == "Group") ||
            (reg->all_of<ChildrenComponent>(entity) && !reg->all_of<MeshComponent>(entity) &&
             !reg->all_of<LightComponent>(entity) && !reg->all_of<CameraComponent>(entity));
        const entt::entity activeEditGroup = EditorContext::GetEditingGroup();
        if (isGroupEntity) {
            const bool isEditingThis = (activeEditGroup == entity);
            ImGui::PushStyleColor(ImGuiCol_Button, isEditingThis ? ImVec4(0.75f, 0.35f, 0.15f, 1.0f) : ImVec4(0.20f, 0.50f, 0.78f, 1.0f));
            if (ImGui::Button(isEditingThis ? "Exit Group Editing (Esc)" : "Edit Group (Select Parts Inside)", ImVec2(-1.0f, 0.0f))) {
                if (isEditingThis) EditorContext::ExitEditingGroup();
                else EditorContext::SetEditingGroup(entity);
            }
            ImGui::PopStyleColor();
        } else if (activeEditGroup != entt::null) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.35f, 0.15f, 1.0f));
            if (ImGui::Button("Exit Group Editing (Esc)", ImVec2(-1.0f, 0.0f))) {
                EditorContext::ExitEditingGroup();
                EditorContext::SetSelectedEntity(activeEditGroup);
            }
            ImGui::PopStyleColor();
        }

        ImGui::Separator();

        if (auto* tr = reg->try_get<TransformComponent>(entity)) {
            if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::BeginDisabled(tag.locked);
                if (ImGui::DragFloat3("Position", &tr->position.x, 0.1f)) tr->shadowCacheDirty = true;
                Vec3 rotDeg(RadToDeg(tr->rotation.x), RadToDeg(tr->rotation.y), RadToDeg(tr->rotation.z));
                if (ImGui::DragFloat3("Rotation (deg)", &rotDeg.x, 1.0f)) {
                    tr->rotation = Vec3(DegToRad(rotDeg.x), DegToRad(rotDeg.y), DegToRad(rotDeg.z));
                    tr->shadowCacheDirty = true;
                }
                if (ImGui::DragFloat3("Scale", &tr->scale.x, 0.05f, 0.001f, 1000.0f)) tr->shadowCacheDirty = true;
                if (ImGui::Button("Reset Transform")) { EditorContext::PushUndoSnapshot(); *tr = TransformComponent{}; }
                ImGui::EndDisabled();
            }
        }

        if (auto* ci = reg->try_get<ConstructInstanceComponent>(entity)) {
            DrawExposedConstructOverrides(reg, entity, *ci);
        }

        if (auto* nc = reg->try_get<NodeCodeComponent>(entity)) {
            if (ImGui::CollapsingHeader("NodeCode Script", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Enabled##NcScript", &nc->enabled);
                ImGui::SameLine();
                ImGui::Checkbox("Auto Start##NcScript", &nc->autoStart);

                const std::string scriptLabel = nc->graphPath.empty()
                    ? "<Arrastra .snc.json aqui o selecciona>"
                    : std::filesystem::path(nc->graphPath).filename().string();
                ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "Script: %s", scriptLabel.c_str());

                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                        std::string dropped(static_cast<const char*>(payload->Data));
                        if (IsNodeCodeFile(dropped)) {
                            EditorContext::PushUndoSnapshot();
                            nc->graphPath = dropped;
                            ConsolePanel::LogInfo("NodeCode asignado a '" + tag.name + "': " + std::filesystem::path(dropped).filename().string());
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                if (ImGui::SmallButton("Browse .snc.json")) {
                    std::string chosen = OpenNodeCodeFileDialog();
                    if (!chosen.empty()) {
                        EditorContext::PushUndoSnapshot();
                        nc->graphPath = chosen;
                    }
                }
                if (!nc->graphPath.empty()) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Open in NodeCode")) {
                        LogicGraph::ActiveGraphRequest::Get().pendingOpenPath = nc->graphPath;
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Clear##NcClear")) {
                        EditorContext::PushUndoSnapshot();
                        nc->graphPath.clear();
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Remove##NcRemove")) {
                    EditorContext::PushUndoSnapshot();
                    reg->remove<NodeCodeComponent>(entity);
                } else {
                    DrawManualNodeCodeOverrides(*nc);
                }
            }
        }

        if (auto* mat = reg->try_get<MaterialComponent>(entity)) {
            if (ImGui::CollapsingHeader("Material (Click en sliders para escribir)", ImGuiTreeNodeFlags_DefaultOpen)) {
                const std::string assetLabel = mat->materialAssetPath.empty()
                    ? "<Embedded / Unique>"
                    : std::filesystem::path(mat->materialAssetPath).filename().string();
                ImGui::TextColored(ImVec4(0.75f, 0.55f, 0.98f, 1.0f), "Asset: %s", assetLabel.c_str());

                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.34f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.26f, 0.60f, 0.42f, 1.0f));
                if (ImGui::Button("Open in Shader Graph", ImVec2(-1.0f, 0.0f))) {
                    MaterialGraph::MaterialGraphRequest::Get().RequestOpenEntity(entity);
                }
                ImGui::PopStyleColor(2);

                if (ImGui::SmallButton("Load .smat")) {
                    std::string chosen = OpenMaterialFileDialog();
                    MaterialComponent loaded{};
                    if (!chosen.empty() && Assets::MaterialAssetManager::LoadMaterialFromFile(chosen, loaded)) {
                        if (loaded.albedoMapPath.empty() && loaded.normalMapPath.empty() && loaded.metallicRoughnessMapPath.empty()) {
                            Assets::MaterialAssetManager::AutoAssignTexturesFromFolder(loaded, chosen);
                        }
                        EditorContext::PushUndoSnapshot();
                        *mat = loaded;
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Auto-Match Maps")) {
                    std::string ref = !mat->albedoMapPath.empty() ? mat->albedoMapPath
                                    : (!mat->normalMapPath.empty() ? mat->normalMapPath : mat->materialAssetPath);
                    if (ref.empty()) ref = OpenTextureFileDialog("Select PBR Texture (Auto-Match Folder)");
                    if (!ref.empty()) {
                        EditorContext::PushUndoSnapshot();
                        u32 n = Assets::MaterialAssetManager::AutoAssignTexturesFromFolder(*mat, ref);
                        ConsolePanel::LogInfo("Auto-Match PBR asigno " + std::to_string(n) + " mapa(s) automaticamente.");
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Save As .smat")) {
                    std::string defName = (tag.name.empty() ? "Material" : tag.name) + ".smat.json";
                    std::string chosen = SaveMaterialFileDialog(defName);
                    if (!chosen.empty()) {
                        mat->materialAssetPath = chosen;
                        Assets::MaterialAssetManager::SaveMaterialToFile(*mat, chosen);
                        Assets::AssetRegistry::Get().Refresh();
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Save Instance")) {
                    std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Materials";
                    std::error_code ec;
                    std::filesystem::create_directories(dir, ec);
                    const std::string base = tag.name.empty() ? "Mat" : tag.name;
                    const std::string instPath = (dir / (base + "_Inst.smatinst.json")).generic_string();
                    if (Assets::MaterialAssetManager::SaveMaterialInstanceToFile(*mat, mat->materialAssetPath, instPath)) {
                        mat->materialAssetPath = instPath;
                        Assets::AssetRegistry::Get().Refresh();
                        ConsolePanel::LogInfo("[MaterialInstance] Saved: " + instPath);
                    }
                }
                if (!mat->materialAssetPath.empty()) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Save & Sync")) {
                        if (Assets::MaterialAssetManager::SaveMaterialToFile(*mat, mat->materialAssetPath)) {
                            Assets::MaterialAssetManager::SyncMaterialAcrossRegistry(reg, mat->materialAssetPath, *mat);
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Make Unique")) mat->materialAssetPath.clear();
                }

                ImGui::Separator();
                bool matChanged = false;
                const char* lobeNames[] = { "Standard GGX + KC", "Charlie Sheen (Cloth)", "Clearcoat (Car/Wet)", "Anisotropic GGX (Metal)" };
                int lm = static_cast<int>(mat->lobeModel);
                if (ImGui::Combo("BRDF Model", &lm, lobeNames, 4)) { mat->lobeModel = static_cast<MaterialComponent::LobeModel>(lm); matChanged = true; }

                const char* shadingNames[] = { "Default Lit (PBR)", "Unlit", "Clear Coat", "Cloth / Sheen", "Anisotropic", "Stylized Anime (CEDEC NPR)" };
                int sm = static_cast<int>(std::min(mat->shadingModel, 5u));
                if (ImGui::Combo("Shading Model", &sm, shadingNames, 6)) {
                    mat->shadingModel = static_cast<u32>(sm);
                    matChanged = true;
                }

                const char* blendNames[] = { "Opaque", "Masked", "Translucent (Glass)", "Additive" };
                int bm = static_cast<int>(std::min(mat->blendMode, 3u));
                if (ImGui::Combo("Blend Mode", &bm, blendNames, 4)) {
                    mat->blendMode = static_cast<u32>(bm);
                    if (bm == 2 && mat->opacity >= 0.99f) {
                        mat->opacity = 0.22f; // Sensible glass default when switching to Translucent
                        if (mat->roughness > 0.25f) mat->roughness = 0.06f;
                    }
                    matChanged = true;
                }
                if (mat->blendMode == 1u) {
                    matChanged |= StrataUI::SliderFloat("Opacity Mask Clip", &mat->opacityMaskClip, 0.0f, 1.0f);
                } else if (mat->blendMode == 2u || mat->blendMode == 3u) {
                    matChanged |= StrataUI::SliderFloat("Opacity", &mat->opacity, 0.0f, 1.0f);
                    if (mat->blendMode == 2u) {
                        matChanged |= StrataUI::SliderFloat("IOR (Glass)", &mat->ior, 1.0f, 2.4f);
                    }
                }
                matChanged |= ImGui::Checkbox("Two Sided", &mat->twoSided);

                matChanged |= ImGui::ColorEdit3("Albedo", &mat->albedo.x);
                matChanged |= StrataUI::SliderFloat("Metallic", &mat->metallic, 0.0f, 1.0f);
                matChanged |= StrataUI::SliderFloat("Roughness", &mat->roughness, 0.05f, 1.0f);
                matChanged |= StrataUI::SliderFloat("Porosity (Rain)", &mat->porosity, 0.0f, 1.0f);

                ImGui::Separator();
                DrawTextureSlot("Albedo Map", mat->albedoMapPath, "TexAlbedo", matChanged);
                DrawTextureSlot("Normal Map", mat->normalMapPath, "TexNormal", matChanged);
                DrawTextureSlot("Metallic/Rough", mat->metallicRoughnessMapPath, "TexMR", matChanged);
                ImGui::Separator();

                if (mat->lobeModel == MaterialComponent::LobeModel::CharlieSheen) {
                    matChanged |= ImGui::ColorEdit3("Sheen Color", &mat->sheenColor.x);
                    matChanged |= StrataUI::SliderFloat("Sheen Roughness", &mat->secondaryRoughness, 0.1f, 1.0f);
                    matChanged |= StrataUI::SliderFloat("Sheen Intensity", &mat->clearcoatWeight, 0.0f, 1.0f);
                } else if (mat->lobeModel == MaterialComponent::LobeModel::Clearcoat) {
                    matChanged |= StrataUI::SliderFloat("Clearcoat Weight", &mat->clearcoatWeight, 0.0f, 1.0f);
                    matChanged |= StrataUI::SliderFloat("Clearcoat Roughness", &mat->secondaryRoughness, 0.02f, 0.5f);
                    matChanged |= StrataUI::SliderFloat("Clearcoat F0", &mat->clearcoatF0, 0.01f, 0.15f);
                } else if (mat->lobeModel == MaterialComponent::LobeModel::AnisotropicGGX) {
                    matChanged |= StrataUI::SliderFloat("Anisotropy", &mat->anisotropy, -0.95f, 0.95f);
                    f32 angleDeg = RadToDeg(mat->anisotropyAngle);
                    if (StrataUI::SliderFloat("Brush Angle (deg)", &angleDeg, 0.0f, 180.0f)) { mat->anisotropyAngle = DegToRad(angleDeg); matChanged = true; }
                }

                matChanged |= ImGui::ColorEdit3("Emissive", &mat->emissive.x);
                matChanged |= StrataUI::DragFloat("Emissive Intensity", &mat->emissiveIntensity, 0.05f, 0.0f, 10.0f);
                const char* uvProjModes[] = { "Mesh Default", "Planar (Top / XZ)", "Box / Triplanar", "Cylindrical", "Spherical" };
                int uvp = static_cast<int>(mat->uvProjection);
                if (ImGui::Combo("UV Projection", &uvp, uvProjModes, 5)) {
                    mat->uvProjection = static_cast<u32>(uvp);
                    matChanged = true;
                }

                if (matChanged && !mat->materialAssetPath.empty()) {
                    Assets::MaterialAssetManager::SyncMaterialAcrossRegistry(reg, mat->materialAssetPath, *mat);
                }
            }
        }

        if (auto* rb = reg->try_get<RigidBodyComponent>(entity)) {
            if (ImGui::CollapsingHeader("RigidBody", ImGuiTreeNodeFlags_DefaultOpen)) {
                StrataUI::DragFloat("Mass", &rb->mass, 0.1f, 0.01f, 1000.0f);
                StrataUI::SliderFloat("Friction", &rb->friction, 0.0f, 1.0f);
                StrataUI::SliderFloat("Restitution", &rb->restitution, 0.0f, 1.0f);
                ImGui::Checkbox("Is Static", &rb->isStatic);
                ImGui::SameLine();
                ImGui::Checkbox("Is Kinematic", &rb->isKinematic);
            }
        }

        if (auto* col = reg->try_get<ColliderComponent>(entity)) {
            if (ImGui::CollapsingHeader("Collider (Solid Obstacle / Query / Mesh)", ImGuiTreeNodeFlags_DefaultOpen)) {
                const char* colModes[] = {
                    "No Collision",
                    "Query Only (No Physics)",
                    "Physics Only (No Query)",
                    "Query and Physics"
                };
                int cm = static_cast<int>(col->collisionEnabled);
                if (ImGui::Combo("Collision Enabled##ColEn", &cm, colModes, 4)) {
                    col->collisionEnabled = static_cast<ColliderComponent::CollisionEnabled>(cm);
                }

                const char* colTypes[] = { "Box", "Sphere", "Capsule", "Original Mesh" };
                int ct = static_cast<int>(col->type);
                if (ImGui::Combo("Shape##ColType", &ct, colTypes, 4)) col->type = static_cast<ColliderComponent::Type>(ct);
                if (reg->all_of<MeshComponent>(entity) && col->type != ColliderComponent::Type::Mesh) {
                    if (ImGui::SmallButton("Use Original Mesh as Collider")) {
                        col->type = ColliderComponent::Type::Mesh;
                    }
                }

                ImGui::Checkbox("Is Trigger (Pass-Through)", &col->isTrigger);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Desactivado = Obstaculo solido que bloquea al Player y Enemigos. Activado = Zona atravesable.");
                }
                ImGui::DragFloat3("Center Offset##ColCtr", &col->center.x, 0.05f);
                if (col->type == ColliderComponent::Type::Box) {
                    ImGui::DragFloat3("Box Size##ColBox", &col->boxSize.x, 0.05f, 0.05f, 100.0f);
                } else if (col->type == ColliderComponent::Type::Sphere) {
                    StrataUI::DragFloat("Sphere Radius##ColSph", &col->sphereRadius, 0.05f, 0.05f, 100.0f);
                } else if (col->type == ColliderComponent::Type::Capsule) {
                    StrataUI::DragFloat("Capsule Radius##ColCapR", &col->capsuleRadius, 0.05f, 0.05f, 50.0f);
                    StrataUI::DragFloat("Capsule Height##ColCapH", &col->capsuleHeight, 0.05f, 0.1f, 100.0f);
                }
                if (ImGui::SmallButton("Remove Collider")) {
                    EditorContext::PushUndoSnapshot();
                    reg->remove<ColliderComponent>(entity);
                }
            }
        }

        if (auto* light = reg->try_get<LightComponent>(entity)) {
            if (ImGui::CollapsingHeader("Light", ImGuiTreeNodeFlags_DefaultOpen)) {
                const char* lightTypes[] = { "Point", "Spot", "Directional" };
                int lt = static_cast<int>(light->type);
                if (ImGui::Combo("Type", &lt, lightTypes, 3)) light->type = static_cast<LightComponent::Type>(lt);
                ImGui::ColorEdit3("Color", &light->color.x);
                StrataUI::DragFloat("Intensity", &light->intensity, 0.1f, 0.0f, 100.0f);
                if (light->type != LightComponent::Type::Directional) StrataUI::DragFloat("Radius", &light->radius, 0.5f, 0.5f, 500.0f);
                if (light->type == LightComponent::Type::Spot) {
                    StrataUI::SliderFloat("Spot Outer Angle", &light->spotAngle, 5.0f, 170.0f);
                    StrataUI::SliderFloat("Spot Inner Angle", &light->spotInnerAngle, 1.0f, light->spotAngle);
                }
                if (light->type == LightComponent::Type::Directional) {
                    ImGui::Checkbox("Link to Time of Day & Sky", &light->linkToTimeOfDay);
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Sincroniza direccion, color e intensidad con la Hora del Dia y Azimuth Solar en Sky & Streaming.");
                    }
                }
                ImGui::Checkbox("Cast Shadow (Atlas 16x)", &light->castShadow);
            }
        }

        if (auto* aud = reg->try_get<AudioSourceComponent>(entity)) {
            if (ImGui::CollapsingHeader("Audio Source", ImGuiTreeNodeFlags_DefaultOpen)) {
                StrataUI::SliderFloat("Volume", &aud->volume, 0.0f, 1.0f);
                StrataUI::SliderFloat("Pitch", &aud->pitch, 0.25f, 2.0f);
                ImGui::Checkbox("Loop", &aud->loop);
                ImGui::SameLine();
                ImGui::Checkbox("Spatial 3D", &aud->spatial3D);
            }
        }

        if (auto* pe = reg->try_get<ParticleEmitterComponent>(entity)) {
            if (ImGui::CollapsingHeader("Particle Emitter", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Enabled", &pe->enabled);
                StrataUI::DragFloat("Emission Rate", &pe->emissionRate, 0.5f, 0.0f, 200.0f);
                StrataUI::DragFloat("Lifetime", &pe->particleLifetime, 0.05f, 0.1f, 10.0f);
                StrataUI::DragFloat("Size", &pe->particleSize, 0.01f, 0.02f, 2.0f);
                StrataUI::DragFloat("Spread", &pe->spread, 0.05f, 0.0f, 10.0f);
                StrataUI::DragFloat("Gravity", &pe->gravity, 0.1f, -30.0f, 30.0f);
                ImGui::ColorEdit3("Color", &pe->color.x);
            }
        }

        if (auto* sp = reg->try_get<Sprite2DComponent>(entity)) {
            if (ImGui::CollapsingHeader("2D Sprite / Strip (HD-2D)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.56f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.58f, 0.72f, 1.0f));
                if (ImGui::Button("Open 2D Sprite Studio", ImVec2(-1.0f, 0.0f))) {
                    if (!sp->flipbookPath.empty()) Sprites::SpriteEditorRequest::Get().OpenFlipbook(sp->flipbookPath);
                    else Sprites::SpriteEditorRequest::Get().OpenTexture(sp->texturePath);
                }
                ImGui::PopStyleColor(2);

                bool dummyChanged = false;
                DrawTextureSlot("Sprite Sheet", sp->texturePath, "SpriteTex", dummyChanged);

                if (!sp->flipbookPath.empty()) {
                    ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.85f, 1.0f), "Flipbook: %s",
                        std::filesystem::path(sp->flipbookPath).filename().string().c_str());
                    if (const auto* fb = Sprites::FlipbookCache::Get().GetOrLoad(sp->flipbookPath); fb && !fb->clips.empty()) {
                        if (ImGui::BeginCombo("Active Clip", sp->activeClip.c_str())) {
                            for (const auto& c : fb->clips) {
                                bool isSel = (sp->activeClip == c.name);
                                if (ImGui::Selectable(c.name.c_str(), isSel)) {
                                    sp->activeClip = c.name;
                                    sp->currentFrame = 0u;
                                    sp->animTimer = 0.0f;
                                }
                            }
                            ImGui::EndCombo();
                        }
                    }
                    if (ImGui::SmallButton("Clear Flipbook")) sp->flipbookPath.clear();
                }

                ImGui::Checkbox("Visible##SpVis", &sp->visible);
                ImGui::SameLine();
                ImGui::Checkbox("Play##SpPlay", &sp->playing);
                ImGui::SameLine();
                ImGui::Checkbox("Loop##SpLoop", &sp->loop);

                ImGui::Checkbox("Flip X", &sp->flipX);
                ImGui::SameLine();
                ImGui::Checkbox("Flip Y", &sp->flipY);
                ImGui::SameLine();
                ImGui::Checkbox("Lit (HD-2D)", &sp->litPbr);

                ImGui::Checkbox("Pixel-Perfect (Point Filter)", &sp->pixelPerfect);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Desactiva el filtrado bilinear/trilinear (Point/Nearest Sampling) para pixel art 100%% nitido.");
                }

                const char* bbModes[] = { "World Plane 3D", "Cylindrical Y (HD-2D)", "Full Camera Billboard" };
                int bb = static_cast<int>(sp->billboardMode);
                if (ImGui::Combo("Billboard Mode", &bb, bbModes, 3)) sp->billboardMode = static_cast<u32>(bb);

                ImGui::ColorEdit4("Tint", &sp->tint.x);
                ImGui::DragFloat2("Size (W, H)", &sp->size.x, 0.05f, 0.05f, 50.0f, "%.2f");
                StrataUI::SliderFloat2("Pivot (X, Y)", &sp->pivot.x, 0.0f, 1.0f, "%.2f");
                StrataUI::DragFloat("Ground Offset Y (m)", &sp->groundOffsetY, 0.01f, -3.0f, 3.0f);
                StrataUI::SliderFloat("Alpha Cutoff", &sp->alphaCutoff, 0.01f, 0.95f);

                // Save / Load reusable S2D Character Preset (.schar2d.json)
                if (ImGui::Button("Save S2D Character...")) {
                    char buf[MAX_PATH] = "Hero2D.schar2d.json";
                    OPENFILENAMEA ofn{};
                    ofn.lStructSize = sizeof(ofn);
                    ofn.lpstrFilter = "S2D Character Preset (*.schar2d.json)\0*.schar2d.json\0All (*.*)\0*.*\0";
                    ofn.lpstrFile   = buf;
                    ofn.nMaxFile    = MAX_PATH;
                    ofn.lpstrDefExt = "json";
                    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
                    if (GetSaveFileNameA(&ofn)) {
                        const auto preset = Gameplay::S2DAnimRuntime::CaptureCharacterPreset(reg, entity);
                        if (preset.SaveToFile(buf)) {
                            ConsolePanel::LogInfo("Personaje S2D guardado: " + std::string(buf));
                        }
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Load S2D Character...")) {
                    char buf[MAX_PATH] = {};
                    OPENFILENAMEA ofn{};
                    ofn.lStructSize = sizeof(ofn);
                    ofn.lpstrFilter = "S2D Character Preset (*.schar2d.json)\0*.schar2d.json\0All (*.*)\0*.*\0";
                    ofn.lpstrFile   = buf;
                    ofn.nMaxFile    = MAX_PATH;
                    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                    if (GetOpenFileNameA(&ofn)) {
                        EditorContext::PushUndoSnapshot();
                        if (Gameplay::S2DAnimRuntime::ApplyVariantPathToEntity(reg, entity, buf)) {
                            ConsolePanel::LogInfo("Personaje S2D cargado: " + std::filesystem::path(buf).filename().string());
                        }
                    }
                }

                int cols = static_cast<int>(sp->gridCols);
                int rows = static_cast<int>(sp->gridRows);
                if (StrataUI::SliderInt("Grid Cols", &cols, 1, 32)) sp->gridCols = static_cast<u32>(std::max(1, cols));
                if (StrataUI::SliderInt("Grid Rows", &rows, 1, 32)) sp->gridRows = static_cast<u32>(std::max(1, rows));
                StrataUI::SliderFloat("FPS", &sp->fps, 1.0f, 60.0f);

                if (ImGui::TreeNodeEx("Directional / Key Flipbooks (W/S/A/D/Attack/Jump)", ImGuiTreeNodeFlags_DefaultOpen)) {
                    auto drawAnimSlot = [&](const char* lbl, std::string& slotPath, const char* idSuffix) {
                        ImGui::PushID(idSuffix);
                        const std::string fn = slotPath.empty() ? "<None>" : std::filesystem::path(slotPath).filename().string();
                        ImGui::Text("%s: %s", lbl, fn.c_str());
                        if (ImGui::BeginDragDropTarget()) {
                            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                                slotPath = static_cast<const char*>(pl->Data);
                            }
                            ImGui::EndDragDropTarget();
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton("...")) {
                            char buf[MAX_PATH] = {};
                            OPENFILENAMEA ofn{};
                            ofn.lStructSize = sizeof(OPENFILENAMEA);
                            ofn.lpstrFilter = "Sprite / Flipbook (*.sflip.json;*.png;*.jpg)\0*.sflip.json;*.png;*.jpg;*.jpeg\0All Files (*.*)\0*.*\0";
                            ofn.lpstrFile   = buf;
                            ofn.nMaxFile    = MAX_PATH;
                            ofn.lpstrTitle  = lbl;
                            ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                            if (GetOpenFileNameA(&ofn)) slotPath = buf;
                        }
                        if (!slotPath.empty()) {
                            ImGui::SameLine();
                            if (ImGui::SmallButton("X")) slotPath.clear();
                        }
                        ImGui::PopID();
                    };
                    drawAnimSlot("Idle",          sp->animIdle,   "AnimIdle");
                    drawAnimSlot("Up (W)",        sp->animUp,     "AnimUp");
                    drawAnimSlot("Down (S)",      sp->animDown,   "AnimDown");
                    drawAnimSlot("Left (A)",      sp->animLeft,   "AnimLeft");
                    drawAnimSlot("Right (D)",     sp->animRight,  "AnimRight");
                    drawAnimSlot("Attack (F/LMB)",sp->animAttack, "AnimAtk");
                    drawAnimSlot("Jump (Space)",  sp->animJump,   "AnimJump");
                    ImGui::TextDisabled("Arrastra un .sflip.json o .png desde Asset Explorer a cada tecla.");
                    ImGui::TreePop();
                }
            }
        }

        if (auto* cc = reg->try_get<CharacterControllerComponent>(entity)) {
            if (ImGui::CollapsingHeader("Character Controller (Player / Gamepad)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Enabled##CcEn", &cc->enabled);
                ImGui::SameLine();
                ImGui::Checkbox("Is Player", &cc->isPlayer);
                ImGui::SameLine();
                ImGui::TextDisabled(Input::IsGamepadConnected(0) ? "[Gamepad OK]" : "[KB+Mouse]");

                const char* camModes[] = { "First Person", "Third Person", "2.5D Side-Scroller", "Top-Down" };
                int cm = static_cast<int>(cc->cameraMode);
                if (ImGui::Combo("Camera Mode", &cm, camModes, 4)) cc->cameraMode = static_cast<u32>(cm);

                StrataUI::DragFloat("Move Speed", &cc->moveSpeed, 0.1f, 0.5f, 30.0f);
                StrataUI::DragFloat("Sprint Mult", &cc->sprintMultiplier, 0.05f, 1.0f, 4.0f);
                StrataUI::DragFloat("Jump Velocity", &cc->jumpVelocity, 0.1f, 0.0f, 30.0f);
                StrataUI::DragFloat("Gravity", &cc->gravity, 0.25f, -50.0f, -1.0f);
                StrataUI::DragFloat("Ground Height", &cc->groundHeight, 0.1f, -100.0f, 100.0f);
                StrataUI::DragFloat("Camera Distance", &cc->cameraDistance, 0.1f, 1.0f, 25.0f);
                StrataUI::DragFloat("Camera Height", &cc->cameraHeight, 0.05f, 0.2f, 10.0f);
                ImGui::Checkbox("Auto-Flip Sprite 2D", &cc->autoFlipSprite);
            }
        }

        if (auto* hp = reg->try_get<HealthComponent>(entity)) {
            if (ImGui::CollapsingHeader("Health & Damage", ImGuiTreeNodeFlags_DefaultOpen)) {
                const f32 frac = (hp->maxHealth > 0.01f) ? Clamp(hp->currentHealth / hp->maxHealth, 0.0f, 1.0f) : 0.0f;
                ImGui::ProgressBar(frac, ImVec2(-1.0f, 16.0f));
                StrataUI::DragFloat("Max Health", &hp->maxHealth, 1.0f, 1.0f, 10000.0f);
                StrataUI::SliderFloat("Current Health", &hp->currentHealth, 0.0f, hp->maxHealth);
                ImGui::Checkbox("Invulnerable", &hp->invulnerable);
                ImGui::SameLine();
                ImGui::Checkbox("Destroy On Death", &hp->destroyOnDeath);
                char dmgSig[64] = {}, dthSig[64] = {};
                std::strncpy(dmgSig, hp->onDamageSignal.c_str(), sizeof(dmgSig) - 1);
                std::strncpy(dthSig, hp->onDeathSignal.c_str(), sizeof(dthSig) - 1);
                if (ImGui::InputText("OnDamage Signal", dmgSig, sizeof(dmgSig))) hp->onDamageSignal = dmgSig;
                if (ImGui::InputText("OnDeath Signal",  dthSig, sizeof(dthSig))) hp->onDeathSignal  = dthSig;
            }
        }

        if (auto* tv = reg->try_get<TriggerVolumeComponent>(entity)) {
            if (ImGui::CollapsingHeader("Trigger Volume (Zone / Hazard / Heal)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Enabled##TvEn", &tv->enabled);
                ImGui::SameLine();
                ImGui::Checkbox("One Shot", &tv->oneShot);
                ImGui::DragFloat3("Half Extents", &tv->halfExtents.x, 0.1f, 0.1f, 50.0f);
                StrataUI::DragFloat("Instant Damage", &tv->instantDamage, 0.5f, 0.0f, 1000.0f);
                StrataUI::DragFloat("Damage / Sec",   &tv->damagePerSecond, 0.5f, 0.0f, 500.0f);
                StrataUI::DragFloat("Heal Amount",    &tv->healAmount, 0.5f, 0.0f, 1000.0f);
                char trigTagBuf[64] = {}, entSig[64] = {}, exSig[64] = {};
                std::strncpy(trigTagBuf, tv->targetTag.c_str(), sizeof(trigTagBuf) - 1);
                std::strncpy(entSig, tv->onEnterSignal.c_str(), sizeof(entSig) - 1);
                std::strncpy(exSig,  tv->onExitSignal.c_str(),  sizeof(exSig) - 1);
                if (ImGui::InputText("Target Tag",     trigTagBuf, sizeof(trigTagBuf))) tv->targetTag     = trigTagBuf;
                if (ImGui::InputText("OnEnter Signal", entSig, sizeof(entSig))) tv->onEnterSignal = entSig;
                if (ImGui::InputText("OnExit Signal",  exSig,  sizeof(exSig)))  tv->onExitSignal  = exSig;
            }
        }

        if (auto* ai = reg->try_get<AIAgentComponent>(entity)) {
            if (ImGui::CollapsingHeader("AI Agent (NavMesh + Perception + BT)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Enabled##AiEn", &ai->enabled);
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.65f, 1.0f), "[%s | Alert %.0f%%]",
                    Gameplay::EnemyAISystem::StateName(ai->state), ai->alertLevel * 100.0f);

                const char* presets[] = { "Patrol & Chase", "Guard Post & Alert", "Flee on Sight", "Custom BT (.sbt.json)" };
                int pr = static_cast<int>(ai->behaviorPreset);
                if (ImGui::Combo("Behavior Preset", &pr, presets, 4)) ai->behaviorPreset = static_cast<u32>(pr);

                StrataUI::DragFloat("Patrol Speed",      &ai->moveSpeed,        0.1f, 0.5f, 20.0f);
                StrataUI::DragFloat("Chase Speed",       &ai->chaseSpeed,       0.1f, 0.5f, 25.0f);
                StrataUI::DragFloat("Patrol Radius",     &ai->patrolRadius,     0.25f, 1.0f, 60.0f);
                StrataUI::DragFloat("Sight Range (m)",   &ai->sightRange,       0.25f, 1.0f, 80.0f);
                StrataUI::SliderFloat("Sight FOV (deg)", &ai->sightFovDeg,      20.0f, 360.0f);
                StrataUI::DragFloat("Hearing Range (m)", &ai->hearingRange,     0.25f, 0.0f, 40.0f);
                StrataUI::DragFloat("Attack Range (m)",  &ai->attackRange,      0.1f, 0.5f, 20.0f);
                StrataUI::DragFloat("Attack Damage",     &ai->attackDamage,     0.5f, 0.0f, 500.0f);
                StrataUI::DragFloat("Attack Cooldown",   &ai->attackCooldown,   0.05f, 0.1f, 10.0f);
                char aiTarget[64] = {};
                std::strncpy(aiTarget, ai->targetTag.c_str(), sizeof(aiTarget) - 1);
                if (ImGui::InputText("Target Tag##AiT", aiTarget, sizeof(aiTarget))) ai->targetTag = aiTarget;

                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.45f, 0.88f, 1.0f, 1.0f), "Random S2D Variant Pool (%zu)", ai->spriteVariantPool.size());
                ImGui::Checkbox("Randomize Variant On Spawn", &ai->randomizeVariantOnSpawn);
                ImGui::Button("Drop .schar2d / .sanimbp / .sanimsrc / .sflip / .png here", ImVec2(-1.0f, 0.0f));
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                        std::string dropped(static_cast<const char*>(payload->Data));
                        if (!dropped.empty()) {
                            ai->spriteVariantPool.push_back(dropped);
                            ConsolePanel::LogInfo("Variante S2D agregada al pool del enemigo: " + std::filesystem::path(dropped).filename().string());
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                if (ImGui::SmallButton("+ Add Variant File...")) {
                    char vbuf[MAX_PATH] = {};
                    OPENFILENAMEA ofn{};
                    ofn.lStructSize = sizeof(ofn);
                    ofn.lpstrFilter = "S2D Assets (*.schar2d.json;*.sanimbp.json;*.sanimsrc.json;*.sflip.json;*.png)\0*.schar2d.json;*.sanimbp.json;*.sanimsrc.json;*.sflip.json;*.png;*.jpg\0All (*.*)\0*.*\0";
                    ofn.lpstrFile   = vbuf;
                    ofn.nMaxFile    = MAX_PATH;
                    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                    if (GetOpenFileNameA(&ofn)) {
                        ai->spriteVariantPool.push_back(vbuf);
                    }
                }
                if (!ai->spriteVariantPool.empty()) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Test Random Now")) {
                        const size_t pick = static_cast<size_t>(std::rand()) % ai->spriteVariantPool.size();
                        Gameplay::S2DAnimRuntime::ApplyVariantPathToEntity(reg, entity, ai->spriteVariantPool[pick]);
                    }
                    for (size_t vi = 0; vi < ai->spriteVariantPool.size(); ++vi) {
                        ImGui::PushID(static_cast<int>(8200 + vi));
                        ImGui::BulletText("%s", std::filesystem::path(ai->spriteVariantPool[vi]).filename().string().c_str());
                        ImGui::SameLine();
                        if (ImGui::SmallButton("X")) {
                            ai->spriteVariantPool.erase(ai->spriteVariantPool.begin() + static_cast<ptrdiff_t>(vi));
                            ImGui::PopID();
                            break;
                        }
                        ImGui::PopID();
                    }
                }
            }
        }

        if (auto* zd = reg->try_get<S2DAnimAnimComponent>(entity)) {
            if (ImGui::CollapsingHeader("S2D Anim Controller", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Enabled##ZdEn", &zd->enabled);
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.55f, 1.0f), "[%s | Sec %u | F%u]",
                    zd->activeStateName.c_str(), zd->activeSector, zd->currentFrame);

                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.42f, 0.68f, 1.0f));
                if (ImGui::Button("Open 2D Anim Studio (S2D)", ImVec2(-1.0f, 0.0f))) {
                    if (!zd->animLogicGraphPath.empty()) {
                        S2DAnim::S2DAnimEditorRequest::Get().OpenLogicGraph(zd->animLogicGraphPath);
                    } else if (!zd->animSourcePath.empty()) {
                        S2DAnim::S2DAnimEditorRequest::Get().OpenSource(zd->animSourcePath);
                    } else {
                        S2DAnim::S2DAnimEditorRequest::Get().focusRequested = true;
                    }
                }
                ImGui::PopStyleColor();

                auto drawZdSlot = [&](const char* label, std::string& pathStr) {
                    std::string disp = pathStr.empty() ? "<None - Drag from Asset Explorer>" : std::filesystem::path(pathStr).filename().string();
                    ImGui::Text("%s: %s", label, disp.c_str());
                    if (ImGui::BeginDragDropTarget()) {
                        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                            pathStr = std::string(static_cast<const char*>(payload->Data));
                        }
                        ImGui::EndDragDropTarget();
                    }
                };
                drawZdSlot("S2D Source (.sanimsrc)", zd->animSourcePath);
                drawZdSlot("S2D State Graph (.sanimbp)", zd->animLogicGraphPath);
                StrataUI::DragFloat("Playback Rate##ZdPR", &zd->playbackRate, 0.05f, 0.1f, 4.0f);
                ImGui::Checkbox("Auto Direction from Velocity", &zd->autoUpdateFromVel);
            }
        }

        // Anim Construct Component (StrataEngine Animation Blueprint equivalent — GLB / FBX / BVH / .sanimconstruct.json)
        if (auto* ac = reg->try_get<AnimConstructComponent>(entity)) {
            if (ImGui::CollapsingHeader("Anim Construct (3D Animation)", ImGuiTreeNodeFlags_DefaultOpen)) {
                auto& bridge = Animation::AnimConstructLiveBridge::Get();
                auto& ar     = Animation::AutoRigLivePreviewState::Get();

                ImGui::Checkbox("Enabled##AnimConstruct", &ac->enabled);
                ImGui::SameLine();
                ImGui::Checkbox("Play in Editor##AnimConstruct", &ac->playInEditor);
                ImGui::Checkbox("Sync Player (WASD / Gamepad)##AnimConstruct", &ac->syncWithPlayer);

                if (ImGui::Checkbox("Foot-Lock IK##AnimConstruct", &ac->enableFootLockIK)) {
                    ar.procRigSettings.enableFootLockIK = ac->enableFootLockIK;
                }
                ImGui::SameLine();
                if (ImGui::Checkbox("Spring Inertia##AnimConstruct", &ac->enableSpringInertia)) {
                    ar.procRigSettings.enableSpringInertia = ac->enableSpringInertia;
                }
                StrataUI::SliderFloat("Play Rate##AnimConstruct", &ac->playRate, 0.1f, 3.0f);

                const std::string acDisp = ac->constructPath.empty()
                    ? ("(Active: " + bridge.activeConstructName + ")")
                    : std::filesystem::path(ac->constructPath).filename().string();
                ImGui::Text("Construct: %s", acDisp.c_str());
                if (ImGui::SmallButton("Browse .sanimconstruct...##AC")) {
                    char fb[MAX_PATH] = {};
                    OPENFILENAMEA ofn{};
                    ofn.lStructSize = sizeof(OPENFILENAMEA);
                    ofn.lpstrFilter = "Strata Anim Construct (*.sanimconstruct.json)\0*.sanimconstruct.json\0All Files (*.*)\0*.*\0";
                    ofn.lpstrFile   = fb;
                    ofn.nMaxFile    = MAX_PATH;
                    ofn.lpstrTitle  = "Select Anim Construct (.sanimconstruct.json)";
                    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                    if (GetOpenFileNameA(&ofn)) {
                        EditorContext::PushUndoSnapshot();
                        ac->constructPath = fb;
                        Gameplay::AnimationRuntimeSystem::Get().InvalidateEntity(entity);
                        ConsolePanel::LogInfo("[AnimConstruct] Connected to '" + tag.name + "': " + std::filesystem::path(fb).filename().string());
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Bind Active Construct##AC")) {
                    bridge.RequestAutoBindCharacter(entity);
                    ConsolePanel::LogInfo("[AnimConstruct] Bound active Anim Construct to '" + tag.name + "'.");
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Open in 3D Anim Studio##AC")) {
                    bridge.focusAnimStudioRequested = true;
                }

                const std::string clipDisp = ac->directClipPath.empty()
                    ? "<None>"
                    : std::filesystem::path(ac->directClipPath).filename().string();
                ImGui::Text("Direct Clip: %s", clipDisp.c_str());

                auto assignOrImportAnimFile = [&](const std::string& chosenPath) {
                    std::string low = chosenPath;
                    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (low.size() >= 11 && low.compare(low.size() - 11, 11, ".sanim.json") == 0) {
                        ac->directClipPath = chosenPath;
                        Gameplay::AnimationRuntimeSystem::Get().InvalidateEntity(entity);
                        ConsolePanel::LogInfo("[AnimConstruct] Playing .sanim.json on '" + tag.name + "': " + std::filesystem::path(chosenPath).filename().string());
                    } else {
                        const Animation::SkeletonAsset skel = ar.skeleton.bones.empty()
                            ? Animation::SkeletonAsset::CreateDefaultStrataHumanoid()
                            : ar.skeleton;
                        Animation::StrataAnimClip retargeted{};
                        auto rep = Assets::StrataRetargeter::RetargetFile(chosenPath, skel, retargeted, 30.0f);
                        if (rep.success) {
                            Assets::StrataRetargeter::ApplyOneEuroFilterToClip(retargeted, 1.4f, 0.08f);
                            std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
                            std::error_code ec;
                            std::filesystem::create_directories(dir, ec);
                            const std::string savedPath = (dir / (retargeted.name + ".sanim.json")).generic_string();
                            if (retargeted.SaveToFile(savedPath)) {
                                ac->directClipPath = savedPath;
                                Gameplay::AnimationRuntimeSystem::Get().InvalidateEntity(entity);
                                ConsolePanel::LogInfo("[AnimConstruct] Imported & playing on '" + tag.name + "': " + rep.message);
                            }
                        } else {
                            ConsolePanel::LogWarning("[AnimConstruct] Import failed: " + rep.message);
                        }
                    }
                };

                if (ImGui::Button("Assign / Import Anim (.glb/.fbx/.bvh/.sanim)")) {
                    char fb[MAX_PATH] = {};
                    OPENFILENAMEA ofn{};
                    ofn.lStructSize = sizeof(OPENFILENAMEA);
                    ofn.lpstrFilter = "All Animations (*.glb;*.gltf;*.fbx;*.bvh;*.sanim.json)\0*.glb;*.gltf;*.fbx;*.bvh;*.sanim.json\0glTF / GLB (*.glb;*.gltf)\0*.glb;*.gltf\0FBX (*.fbx)\0*.fbx\0BVH (*.bvh)\0*.bvh\0Strata Clip (*.sanim.json)\0*.sanim.json\0All Files (*.*)\0*.*\0";
                    ofn.lpstrFile   = fb;
                    ofn.nMaxFile    = MAX_PATH;
                    ofn.lpstrTitle  = "Assign or Import Animation (.glb / .fbx / .bvh / .sanim.json)";
                    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                    if (GetOpenFileNameA(&ofn)) {
                        EditorContext::PushUndoSnapshot();
                        assignOrImportAnimFile(fb);
                        Assets::AssetRegistry::Get().Refresh();
                    }
                }

                // Phase 2: Instant 1-Click AssetRegistry Quick-Pickers (no Windows file dialog needed!)
                {
                    auto& regAssets = Assets::AssetRegistry::Get();
                    const auto animSources = regAssets.GetAnimationSources();
                    ImGui::SetNextItemWidth(-64.0f);
                    if (ImGui::BeginCombo("##QuickPickAnim", "Quick Pick Anim (Content/)...")) {
                        for (const auto& rec : animSources) {
                            const std::string label = rec.name + "  [" + Assets::AssetKindName(rec.kind) + "]";
                            if (ImGui::Selectable(label.c_str())) {
                                EditorContext::PushUndoSnapshot();
                                assignOrImportAnimFile(rec.absolutePath);
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Refresh##AR")) {
                        regAssets.ScanDirectory(Core::PathResolver::GetContentDir());
                    }

                    const auto constructs = regAssets.GetByKind(Assets::AssetKind::AnimConstruct);
                    if (!constructs.empty()) {
                        if (ImGui::BeginCombo("##QuickPickAC", "Quick Pick Anim Construct...")) {
                            for (const auto& rec : constructs) {
                                if (ImGui::Selectable(rec.name.c_str())) {
                                    EditorContext::PushUndoSnapshot();
                                    ac->constructPath = rec.absolutePath;
                                    bridge.RequestLoadConstruct(entity, rec.absolutePath);
                                    ConsolePanel::LogInfo("[AnimConstruct] Connected: " + rec.name);
                                }
                            }
                            ImGui::EndCombo();
                        }
                    }
                }
                ImGui::TextDisabled("Live State: %s", bridge.activeStateName.c_str());
                if (ImGui::SmallButton("Remove Anim Construct")) {
                    EditorContext::PushUndoSnapshot();
                    reg->remove<AnimConstructComponent>(entity);
                }
            }
        }

        if (auto* sk = reg->try_get<SkeletalAnimationComponent>(entity)) {
            if (ImGui::CollapsingHeader("Skeletal Animation (FBX)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Enabled##SkelAnim", &sk->enabled);
                ImGui::SameLine();
                ImGui::Checkbox("Play##SkelAnim", &sk->playing);
                ImGui::SameLine();
                ImGui::Checkbox("Loop##SkelAnim", &sk->loop);
                StrataUI::DragFloat("Playback Rate##SkelPR", &sk->playbackRate, 0.05f, 0.0f, 4.0f);
                ImGui::DragInt("Clip Index##SkelClip", &sk->clipIndex, 1.0f, 0, 32);
                {
                    char agBuf[260]{};
                    std::snprintf(agBuf, sizeof(agBuf), "%s", sk->animGraphPath.c_str());
                    if (ImGui::InputText("3D Anim Graph (.sanim3d.json)", agBuf, sizeof(agBuf))) {
                        sk->animGraphPath = agBuf;
                    }
                }

                const std::string disp = sk->animFilePath.empty()
                    ? "<None>"
                    : std::filesystem::path(sk->animFilePath).filename().string();
                ImGui::Text("FBX Anim: %s", disp.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Browse .fbx/.glb...##SkelAnim")) {
                    char fb[MAX_PATH] = {};
                    OPENFILENAMEA ofn{};
                    ofn.lStructSize = sizeof(OPENFILENAMEA);
                    ofn.lpstrFilter = "Animation Files (*.fbx;*.glb;*.gltf;*.bvh)\0*.fbx;*.glb;*.gltf;*.bvh\0FBX Animation (*.fbx)\0*.fbx\0All Files (*.*)\0*.*\0";
                    ofn.lpstrFile   = fb;
                    ofn.nMaxFile    = MAX_PATH;
                    ofn.lpstrTitle  = "Select Skeletal Animation (.fbx / .glb / .bvh)";
                    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                    if (GetOpenFileNameA(&ofn)) {
                        EditorContext::PushUndoSnapshot();
                        sk->animFilePath = fb;
                        sk->currentTime  = 0.0f;
                    }
                }
                if (ImGui::SmallButton("Remove Skeletal Animation")) {
                    EditorContext::PushUndoSnapshot();
                    reg->remove<SkeletalAnimationComponent>(entity);
                }
            }
        }

        ImGui::Separator();
        if (ImGui::Button("+ Add Component")) ImGui::OpenPopup("AddComponentPopup");
        if (ImGui::BeginPopup("AddComponentPopup")) {
            if (!reg->all_of<AnimConstructComponent>(entity) && ImGui::MenuItem("Anim Construct (GLB / FBX / BVH / State Machine)")) {
                EditorContext::PushUndoSnapshot();
                reg->emplace<AnimConstructComponent>(entity);
                Animation::AnimConstructLiveBridge::Get().RequestAutoBindCharacter(entity);
            }
            if (!reg->all_of<SkeletalAnimationComponent>(entity) && ImGui::MenuItem("Skeletal Animation (FBX / GLB)")) {
                EditorContext::PushUndoSnapshot();
                auto& sk = reg->emplace<SkeletalAnimationComponent>(entity);
                if (const auto* mc = reg->try_get<MeshComponent>(entity); mc && !mc->sourcePath.empty()) {
                    sk.animFilePath = mc->sourcePath;
                }
            }
            if (!reg->all_of<NodeCodeComponent>(entity) && ImGui::MenuItem("NodeCode Script")) { EditorContext::PushUndoSnapshot(); reg->emplace<NodeCodeComponent>(entity); }
            if (!reg->all_of<MaterialComponent>(entity) && ImGui::MenuItem("Material")) { EditorContext::PushUndoSnapshot(); reg->emplace<MaterialComponent>(entity); }
            if (!reg->all_of<Sprite2DComponent>(entity) && ImGui::MenuItem("2D Sprite / Strip (HD-2D)")) { EditorContext::PushUndoSnapshot(); reg->emplace<Sprite2DComponent>(entity); }
            if (!reg->all_of<S2DAnimAnimComponent>(entity) && ImGui::MenuItem("S2D Anim Controller")) { EditorContext::PushUndoSnapshot(); reg->emplace<S2DAnimAnimComponent>(entity); }
            if (!reg->all_of<CharacterControllerComponent>(entity) && ImGui::MenuItem("Character Controller (Player)")) { EditorContext::PushUndoSnapshot(); reg->emplace<CharacterControllerComponent>(entity); }
            if (!reg->all_of<HealthComponent>(entity) && ImGui::MenuItem("Health & Damage")) { EditorContext::PushUndoSnapshot(); reg->emplace<HealthComponent>(entity); }
            if (!reg->all_of<TriggerVolumeComponent>(entity) && ImGui::MenuItem("Trigger Volume")) { EditorContext::PushUndoSnapshot(); reg->emplace<TriggerVolumeComponent>(entity); }
            if (!reg->all_of<AIAgentComponent>(entity) && ImGui::MenuItem("AI Agent (Enemy)")) { EditorContext::PushUndoSnapshot(); reg->emplace<AIAgentComponent>(entity); }
            if (!reg->all_of<RigidBodyComponent>(entity) && ImGui::MenuItem("RigidBody")) { EditorContext::PushUndoSnapshot(); reg->emplace<RigidBodyComponent>(entity); }
            if (!reg->all_of<ColliderComponent>(entity) && ImGui::MenuItem("Collider")) { EditorContext::PushUndoSnapshot(); reg->emplace<ColliderComponent>(entity); }
            if (!reg->all_of<LightComponent>(entity) && ImGui::MenuItem("Light")) { EditorContext::PushUndoSnapshot(); reg->emplace<LightComponent>(entity); }
            if (!reg->all_of<CameraComponent>(entity) && ImGui::MenuItem("Camera")) { EditorContext::PushUndoSnapshot(); reg->emplace<CameraComponent>(entity); }
            if (!reg->all_of<AudioSourceComponent>(entity) && ImGui::MenuItem("Audio Source")) { EditorContext::PushUndoSnapshot(); reg->emplace<AudioSourceComponent>(entity); }
            if (!reg->all_of<ParticleEmitterComponent>(entity) && ImGui::MenuItem("Particle Emitter")) { EditorContext::PushUndoSnapshot(); reg->emplace<ParticleEmitterComponent>(entity); }
            ImGui::EndPopup();
        }

        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                std::string dropped(static_cast<const char*>(payload->Data));
                if (IsNodeCodeFile(dropped)) {
                    EditorContext::PushUndoSnapshot();
                    auto& ncComp = reg->get_or_emplace<NodeCodeComponent>(entity);
                    ncComp.graphPath = dropped;
                    ncComp.enabled = true;
                    ConsolePanel::LogInfo("NodeCode asignado a '" + tag.name + "': " + std::filesystem::path(dropped).filename().string());
                } else {
                    std::string low = dropped;
                    for (auto& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if ((low.size() >= 10 && low.compare(low.size() - 10, 10, ".smat.json") == 0) ||
                        (low.size() >= 14 && low.compare(low.size() - 14, 14, ".smatinst.json") == 0)) {
                        MaterialComponent loaded{};
                        if (Assets::MaterialAssetManager::LoadMaterialFromFile(dropped, loaded)) {
                            EditorContext::PushUndoSnapshot();
                            reg->get_or_emplace<MaterialComponent>(entity) = loaded;
                            ConsolePanel::LogInfo("Material asignado a '" + tag.name + "': " + std::filesystem::path(dropped).filename().string());
                        }
                    } else if (low.size() >= 14 && low.compare(low.size() - 14, 14, ".sanimsrc.json") == 0) {
                        EditorContext::PushUndoSnapshot();
                        auto& zdComp = reg->get_or_emplace<S2DAnimAnimComponent>(entity);
                        zdComp.animSourcePath = dropped;
                        zdComp.enabled = true;
                        ConsolePanel::LogInfo("S2DAnim AnimSource asignado a '" + tag.name + "'.");
                    } else if (low.size() >= 13 && low.compare(low.size() - 13, 13, ".sanimbp.json") == 0) {
                        EditorContext::PushUndoSnapshot();
                        auto& zdComp = reg->get_or_emplace<S2DAnimAnimComponent>(entity);
                        zdComp.animLogicGraphPath = dropped;
                        zdComp.enabled = true;
                        ConsolePanel::LogInfo("S2D State Graph asignado a '" + tag.name + "'.");
                    } else if (low.size() >= 13 && low.compare(low.size() - 13, 13, ".schar2d.json") == 0) {
                        EditorContext::PushUndoSnapshot();
                        if (Gameplay::S2DAnimRuntime::ApplyVariantPathToEntity(reg, entity, dropped)) {
                            ConsolePanel::LogInfo("Personaje S2D aplicado a '" + tag.name + "'.");
                        }
                    } else if (low.size() >= 20 && low.compare(low.size() - 20, 20, ".sanimconstruct.json") == 0) {
                        EditorContext::PushUndoSnapshot();
                        auto& acComp = reg->get_or_emplace<AnimConstructComponent>(entity);
                        acComp.constructPath = dropped;
                        acComp.enabled = true;
                        Animation::AnimConstructLiveBridge::Get().RequestLoadConstruct(entity, dropped);
                        ConsolePanel::LogInfo("[AnimConstruct] Asignado por Drag&Drop a '" + tag.name + "'.");
                    } else if ((low.size() >= 11 && low.compare(low.size() - 11, 11, ".sanim.json") == 0) ||
                               (low.size() >= 4  && (low.compare(low.size() - 4, 4, ".glb") == 0 ||
                                                     low.compare(low.size() - 4, 4, ".fbx") == 0 ||
                                                     low.compare(low.size() - 4, 4, ".bvh") == 0)) ||
                               (low.size() >= 5  && low.compare(low.size() - 5, 5, ".gltf") == 0)) {
                        EditorContext::PushUndoSnapshot();
                        auto& acComp = reg->get_or_emplace<AnimConstructComponent>(entity);
                        acComp.enabled = true;
                        if (low.size() >= 11 && low.compare(low.size() - 11, 11, ".sanim.json") == 0) {
                            acComp.directClipPath = dropped;
                            Animation::AnimConstructLiveBridge::Get().RequestPlayDirectClip(entity, dropped);
                        } else {
                            const auto& ar = Animation::AutoRigLivePreviewState::Get();
                            const Animation::SkeletonAsset skel = ar.skeleton.bones.empty()
                                ? Animation::SkeletonAsset::CreateDefaultStrataHumanoid()
                                : ar.skeleton;
                            Animation::StrataAnimClip retargeted{};
                            auto rep = Assets::StrataRetargeter::RetargetFile(dropped, skel, retargeted, 30.0f);
                            if (rep.success) {
                                Assets::StrataRetargeter::ApplyOneEuroFilterToClip(retargeted, 1.4f, 0.08f);
                                std::filesystem::path dir = Core::PathResolver::GetContentDir() / "Animations";
                                std::error_code ec;
                                std::filesystem::create_directories(dir, ec);
                                const std::string savedPath = (dir / (retargeted.name + ".sanim.json")).generic_string();
                                if (retargeted.SaveToFile(savedPath)) {
                                    acComp.directClipPath = savedPath;
                                    Animation::AnimConstructLiveBridge::Get().RequestPlayDirectClip(entity, savedPath);
                                    ConsolePanel::LogInfo("[AnimConstruct] Drag&Drop retargeted: " + rep.message);
                                }
                            } else {
                                ConsolePanel::LogWarning("[AnimConstruct] Drag&Drop retarget failed: " + rep.message);
                            }
                        }
                    }
                }
            }
            ImGui::EndDragDropTarget();
        }
    }
    ImGui::End();
}

} // namespace StrataEngine
