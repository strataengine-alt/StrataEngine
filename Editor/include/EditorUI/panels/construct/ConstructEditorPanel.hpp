#pragma once

#include "Assets/StaticMeshCache.hpp"
#include "Core/CollisionProfile.hpp"
#include "Core/ConstructAsset.hpp"
#include "Core/ECS.hpp"
#include "Editor/EditorContext.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "EditorUI/panels/construct/ConstructViewportHost.hpp"
#include "EditorUI/panels/nodecode/NodeCodeTypes.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <imgui.h>
#include "EditorUI/core/EditableWidgets.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace StrataEngine {

struct ConstructEditorRequest {
    std::string pendingOpenPath;

    static ConstructEditorRequest& Get() noexcept {
        static ConstructEditorRequest instance;
        return instance;
    }
};

class ConstructEditorPanel {
public:
    ConstructEditorPanel() {
        asset_ = ConstructAsset::CreateDefault("NewConstruct");
        selectedComponentIndex_ = asset_.components.empty() ? -1 : 0;
    }

    ~ConstructEditorPanel() {
        Construct::ConstructViewportHost::Get().Unregister(&previewViewport_);
        previewViewport_.Shutdown();
    }

    void Render() noexcept {
        if (!ConstructEditorRequest::Get().pendingOpenPath.empty()) {
            std::string req = std::move(ConstructEditorRequest::Get().pendingOpenPath);
            ConstructEditorRequest::Get().pendingOpenPath.clear();
            OpenFromFile(req);
        }

        std::string windowTitle = "Construct Editor";
        if (ImGui::Begin(windowTitle.c_str())) {
            HandleLocalShortcuts();

            DrawToolbar();
            ImGui::Separator();

            const f32 leftW   = 230.0f;
            const f32 rightW  = 310.0f;
            const f32 availW  = ImGui::GetContentRegionAvail().x;
            const f32 centerW = std::max(260.0f, availW - leftW - rightW - 16.0f);

            if (ImGui::BeginChild("ConstructLeftPane", ImVec2(leftW, 0.0f), true)) {
                DrawComponentsTree();
                ImGui::Separator();
                DrawVariablesList();
            }
            ImGui::EndChild();

            ImGui::SameLine();

            if (ImGui::BeginChild("ConstructCenterPane", ImVec2(centerW, 0.0f), true)) {
                if (ImGui::BeginTabBar("ConstructCenterTabs")) {
                    if (ImGui::BeginTabItem("Viewport")) {
                        DrawViewportTab();
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem("NodeCode Graph")) {
                        DrawNodeCodeTab();
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem("Class Defaults")) {
                        DrawClassDefaultsTab();
                        ImGui::EndTabItem();
                    }
                    ImGui::EndTabBar();
                }
            }
            ImGui::EndChild();

            // Allow dropping a .smesh.json directly onto the Construct Viewport pane
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                    std::string dropped(static_cast<const char*>(payload->Data));
                    if (EndsWithCI(dropped, ".smesh.json")) {
                        AddStaticMeshComponentFromAsset(dropped);
                    }
                }
                ImGui::EndDragDropTarget();
            }

            ImGui::SameLine();

            if (ImGui::BeginChild("ConstructDetailsPane", ImVec2(rightW, 0.0f), true)) {
                DrawDetailsPanel();
            }
            ImGui::EndChild();
        }
        ImGui::End();
    }

    bool OpenFromFile(const std::string& path) {
        ConstructAsset loaded{};
        if (!LoadConstructFromFile(path, loaded)) {
            ConsolePanel::LogError("[Construct] Failed to load: " + path);
            return false;
        }
        asset_ = std::move(loaded);
        currentFilePath_ = path;
        selectedComponentIndex_ = asset_.components.empty() ? -1 : 0;
        renamingComponentIndex_ = -1;
        undoStack_.clear();
        redoStack_.clear();
        isDirty_ = false;
        previewEntities_.clear();
        previewRegistry_.clear();
        ConsolePanel::LogInfo("[Construct] Opened: " + std::filesystem::path(path).filename().string());
        return true;
    }

private:
    static constexpr const char* kConstructsDir = "E:\\StrataEngine\\Content\\Constructs";

    static bool EndsWithCI(const std::string& text, const std::string& suffix) {
        if (suffix.size() > text.size()) return false;
        for (size_t i = 0; i < suffix.size(); ++i) {
            const unsigned char a = static_cast<unsigned char>(text[text.size() - suffix.size() + i]);
            const unsigned char b = static_cast<unsigned char>(suffix[i]);
            if (std::tolower(a) != std::tolower(b)) return false;
        }
        return true;
    }

    void PushLocalUndo() {
        undoStack_.push_back(asset_);
        if (undoStack_.size() > 40) {
            undoStack_.erase(undoStack_.begin());
        }
        redoStack_.clear();
        isDirty_ = true;
    }

    void LocalUndo() {
        if (undoStack_.empty()) return;
        redoStack_.push_back(asset_);
        asset_ = std::move(undoStack_.back());
        undoStack_.pop_back();
        if (selectedComponentIndex_ >= static_cast<int>(asset_.components.size())) {
            selectedComponentIndex_ = static_cast<int>(asset_.components.size()) - 1;
        }
        renamingComponentIndex_ = -1;
        isDirty_ = true;
        previewEntities_.clear();
        previewRegistry_.clear();
    }

    void LocalRedo() {
        if (redoStack_.empty()) return;
        undoStack_.push_back(asset_);
        asset_ = std::move(redoStack_.back());
        redoStack_.pop_back();
        if (selectedComponentIndex_ >= static_cast<int>(asset_.components.size())) {
            selectedComponentIndex_ = static_cast<int>(asset_.components.size()) - 1;
        }
        renamingComponentIndex_ = -1;
        isDirty_ = true;
        previewEntities_.clear();
        previewRegistry_.clear();
    }

    void DuplicateSelectedComponent() {
        if (selectedComponentIndex_ < 0 || selectedComponentIndex_ >= static_cast<int>(asset_.components.size())) return;
        PushLocalUndo();
        ConstructComponentDesc copy = asset_.components[static_cast<size_t>(selectedComponentIndex_)];
        copy.id = "comp_" + std::to_string(asset_.components.size() + 1) + "_dup";
        copy.name += " (Copy)";
        copy.localPosition.x += 0.5f;
        asset_.components.push_back(std::move(copy));
        selectedComponentIndex_ = static_cast<int>(asset_.components.size()) - 1;
        previewEntities_.clear();
    }

    void RemoveSelectedComponent() {
        if (selectedComponentIndex_ < 0 || selectedComponentIndex_ >= static_cast<int>(asset_.components.size())) return;
        PushLocalUndo();
        asset_.components.erase(asset_.components.begin() + selectedComponentIndex_);
        if (selectedComponentIndex_ >= static_cast<int>(asset_.components.size())) {
            selectedComponentIndex_ = static_cast<int>(asset_.components.size()) - 1;
        }
        renamingComponentIndex_ = -1;
        previewEntities_.clear();
        previewRegistry_.clear();
    }

    void SaveCurrentConstruct() {
        std::string p = currentFilePath_.empty() ? SaveConstructDialog(asset_.constructName) : currentFilePath_;
        if (!p.empty() && SaveConstructToFile(asset_, p)) {
            currentFilePath_ = p;
            isDirty_ = false;
            ConsolePanel::LogInfo("[Construct] Saved: " + std::filesystem::path(p).filename().string());
        }
    }

    void HandleLocalShortcuts() {
        if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
        ImGuiIO& io = ImGui::GetIO();
        if (io.WantTextInput) return;

        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            LocalUndo();
        } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            LocalRedo();
        } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) {
            DuplicateSelectedComponent();
        } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            SaveCurrentConstruct();
        } else if (ImGui::IsKeyPressed(ImGuiKey_F2, false)) {
            if (selectedComponentIndex_ >= 0 && selectedComponentIndex_ < static_cast<int>(asset_.components.size())) {
                renamingComponentIndex_ = selectedComponentIndex_;
                std::strncpy(renameCompBuf_, asset_.components[static_cast<size_t>(selectedComponentIndex_)].name.c_str(), sizeof(renameCompBuf_) - 1);
                renameCompBuf_[sizeof(renameCompBuf_) - 1] = '\0';
                focusRenameInput_ = true;
            }
        } else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
            RemoveSelectedComponent();
        }
    }

    void AddStaticMeshComponentFromAsset(const std::string& smeshPath) {
        PushLocalUndo();
        ConstructComponentDesc c{};
        c.id       = "comp_" + std::to_string(asset_.components.size() + 1);
        c.type     = ConstructComponentType::StaticMesh;
        c.meshPath = smeshPath;

        Assets::ResolvedStaticMesh resolved{};
        if (Assets::StaticMeshCache::Get().Resolve(smeshPath, resolved)) {
            c.name         = resolved.name.empty() ? std::filesystem::path(smeshPath).stem().string() : resolved.name;
            c.materialPath = resolved.defaultMaterialPath;
        } else {
            c.name = std::filesystem::path(smeshPath).stem().string();
        }

        asset_.components.push_back(std::move(c));
        selectedComponentIndex_ = static_cast<int>(asset_.components.size()) - 1;
        previewEntities_.clear();
        ConsolePanel::LogInfo("[Construct] Added StaticMesh component: " + asset_.components.back().name);
    }

    static std::string OpenConstructDialog() {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::create_directories(kConstructsDir, ec);

        char fileBuf[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize     = sizeof(OPENFILENAMEA);
        ofn.lpstrFilter     = "Strata Construct (*.scon.json)\0*.scon.json\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile       = fileBuf;
        ofn.nMaxFile        = MAX_PATH;
        ofn.lpstrInitialDir = kConstructsDir;
        ofn.lpstrTitle      = "Open Strata Construct (.scon.json)";
        ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) return std::string(fileBuf);
        return {};
    }

    static std::string SaveConstructDialog(const std::string& defaultName) {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::create_directories(kConstructsDir, ec);

        char fileBuf[MAX_PATH] = {};
        std::string initName = defaultName.empty() ? "NewConstruct.scon.json" : (defaultName + ".scon.json");
        std::strncpy(fileBuf, initName.c_str(), MAX_PATH - 1);

        OPENFILENAMEA ofn{};
        ofn.lStructSize     = sizeof(OPENFILENAMEA);
        ofn.lpstrFilter     = "Strata Construct (*.scon.json)\0*.scon.json\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile       = fileBuf;
        ofn.nMaxFile        = MAX_PATH;
        ofn.lpstrInitialDir = kConstructsDir;
        ofn.lpstrTitle      = "Save Strata Construct (.scon.json)";
        ofn.lpstrDefExt     = "json";
        ofn.Flags           = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetSaveFileNameA(&ofn)) {
            std::string res(fileBuf);
            const std::string ext = ".scon.json";
            if (res.size() < ext.size() || res.substr(res.size() - ext.size()) != ext) {
                res += ext;
            }
            return res;
        }
        return {};
    }

    static std::string BrowseNodeCodeDialog() {
        char fileBuf[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize     = sizeof(OPENFILENAMEA);
        ofn.lpstrFilter     = "Strata NodeCode (*.snc.json)\0*.snc.json\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile       = fileBuf;
        ofn.nMaxFile        = MAX_PATH;
        ofn.lpstrInitialDir = "E:\\StrataEngine\\Content";
        ofn.lpstrTitle      = "Select NodeCode Graph (.snc.json)";
        ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) return std::string(fileBuf);
        return {};
    }

    static LightComponent::Type MapLightType(ConstructComponentType t) noexcept {
        if (t == ConstructComponentType::SpotLight)        return LightComponent::Type::Spot;
        if (t == ConstructComponentType::DirectionalLight) return LightComponent::Type::Directional;
        return LightComponent::Type::Point;
    }

    static void PopulateComponentEntity(entt::registry* reg, entt::entity e, const ConstructComponentDesc& c) {
        auto& tag = reg->get_or_emplace<TagComponent>(e);
        tag.name = c.name;

        auto& tr = reg->get_or_emplace<TransformComponent>(e);
        tr.position = c.localPosition;
        tr.rotation = Vec3(DegToRad(c.localRotation.x), DegToRad(c.localRotation.y), DegToRad(c.localRotation.z));
        tr.scale    = c.localScale;
        tr.shadowCacheDirty = true;

        if (c.type == ConstructComponentType::StaticMesh) {
            auto& mat = reg->get_or_emplace<MaterialComponent>(e);
            mat.albedo            = c.albedo;
            mat.metallic          = c.metallic;
            mat.roughness         = c.roughness;
            mat.materialAssetPath = c.materialPath;

            if (!c.meshPath.empty()) {
                Assets::ResolvedStaticMesh resolved{};
                if (Assets::StaticMeshCache::Get().Resolve(c.meshPath, resolved)) {
                    auto& mc = reg->get_or_emplace<MeshComponent>(e);
                    mc.mesh        = resolved.vertexBuffer;
                    mc.indexBuffer = resolved.indexBuffer;
                    mc.vertexCount = resolved.vertexCount;
                    mc.indexCount  = resolved.indexCount;
                    mc.castShadow  = c.castShadow;
                    mc.sourcePath  = c.meshPath;
                }
            }
        } else if (c.type == ConstructComponentType::Collider) {
            auto& col = reg->get_or_emplace<ColliderComponent>(e);
            col.type          = static_cast<ColliderComponent::Type>(c.colliderShape);
            col.boxSize       = c.boxSize;
            col.sphereRadius  = c.sphereRadius;
            col.capsuleHeight = c.capsuleHeight;
            col.capsuleRadius = c.capsuleRadius;
            col.center        = c.colliderCenter;
            col.collision     = c.collision;
            col.isTrigger     = (c.collision.preset == CollisionPreset::TriggerVolume) ||
                                (c.collision.objectChannel == CollisionChannel::Trigger);

            if (c.simulatePhysics || c.isStatic || c.isKinematic) {
                auto& rb = reg->get_or_emplace<RigidBodyComponent>(e);
                rb.mass        = c.mass;
                rb.friction    = c.friction;
                rb.restitution = c.restitution;
                rb.isStatic    = c.isStatic;
                rb.isKinematic = c.isKinematic || !c.simulatePhysics;
            }
        } else if (IsConstructLightType(c.type)) {
            auto& l = reg->get_or_emplace<LightComponent>(e);
            l.type       = MapLightType(c.type);
            l.color      = c.lightColor;
            l.intensity  = c.lightIntensity;
            l.radius     = c.lightRadius;
            l.castShadow = c.lightCastShadow;
        } else if (c.type == ConstructComponentType::AudioSource) {
            auto& a = reg->get_or_emplace<AudioSourceComponent>(e);
            a.clipPath  = c.audioClipPath;
            a.volume    = c.audioVolume;
            a.loop      = c.audioLoop;
            a.spatial3D = c.audioSpatial;
        }
    }

    void SyncAssetToPreviewRegistry() {
        if (previewEntities_.size() != asset_.components.size() ||
            (studioFloorEntity_ != entt::null && !previewRegistry_.valid(studioFloorEntity_))) {
            previewRegistry_.clear();
            previewEntities_.clear();
            studioFloorEntity_ = entt::null;

            studioFloorEntity_ = previewRegistry_.create();
            auto& fTag = previewRegistry_.emplace<TagComponent>(studioFloorEntity_);
            fTag.name    = "__ConstructStudioFloor";
            fTag.locked  = true;
            fTag.visible = showStudioFloor_;
            auto& fTr = previewRegistry_.emplace<TransformComponent>(studioFloorEntity_);
            fTr.position = Vec3(0.0f, -0.55f, 0.0f);
            fTr.scale    = Vec3(12.0f, 0.1f, 12.0f);
            auto& fMat = previewRegistry_.emplace<MaterialComponent>(studioFloorEntity_);
            fMat.albedo    = Vec3(0.18f, 0.19f, 0.22f);
            fMat.metallic  = 0.05f;
            fMat.roughness = 0.78f;

            previewEntities_.reserve(asset_.components.size());
            for (size_t i = 0; i < asset_.components.size(); ++i) {
                previewEntities_.push_back(previewRegistry_.create());
            }
        }

        if (studioFloorEntity_ != entt::null && previewRegistry_.valid(studioFloorEntity_)) {
            previewRegistry_.get<TagComponent>(studioFloorEntity_).visible = showStudioFloor_;
        }

        for (size_t i = 0; i < asset_.components.size(); ++i) {
            const auto& c = asset_.components[i];
            entt::entity e = previewEntities_[i];
            if (!previewRegistry_.valid(e)) continue;

            auto& tag = previewRegistry_.get_or_emplace<TagComponent>(e);
            tag.name    = c.name;
            tag.locked  = false;
            tag.visible = (c.type == ConstructComponentType::Collider) ? showColliders_ : true;

            auto& tr = previewRegistry_.get_or_emplace<TransformComponent>(e);
            tr.position = c.localPosition;
            tr.rotation = Vec3(DegToRad(c.localRotation.x), DegToRad(c.localRotation.y), DegToRad(c.localRotation.z));
            tr.scale    = c.localScale;
            tr.shadowCacheDirty = true;

            if (c.type == ConstructComponentType::StaticMesh) {
                auto& mat = previewRegistry_.get_or_emplace<MaterialComponent>(e);
                mat.albedo            = c.albedo;
                mat.metallic          = c.metallic;
                mat.roughness         = c.roughness;
                mat.emissive          = Vec3::Zero();
                mat.emissiveIntensity = 0.0f;
                mat.materialAssetPath = c.materialPath;

                if (!c.meshPath.empty()) {
                    Assets::ResolvedStaticMesh resolved{};
                    if (Assets::StaticMeshCache::Get().Resolve(c.meshPath, resolved)) {
                        auto& mc = previewRegistry_.get_or_emplace<MeshComponent>(e);
                        mc.mesh        = resolved.vertexBuffer;
                        mc.indexBuffer = resolved.indexBuffer;
                        mc.vertexCount = resolved.vertexCount;
                        mc.indexCount  = resolved.indexCount;
                        mc.castShadow  = c.castShadow;
                        mc.sourcePath  = c.meshPath;
                    } else if (previewRegistry_.all_of<MeshComponent>(e)) {
                        previewRegistry_.remove<MeshComponent>(e);
                    }
                } else if (previewRegistry_.all_of<MeshComponent>(e)) {
                    previewRegistry_.remove<MeshComponent>(e);
                }

                if (previewRegistry_.all_of<LightComponent>(e)) previewRegistry_.remove<LightComponent>(e);
            } else if (IsConstructLightType(c.type)) {
                auto& light = previewRegistry_.get_or_emplace<LightComponent>(e);
                light.type       = MapLightType(c.type);
                light.color      = c.lightColor;
                light.intensity  = c.lightIntensity;
                light.radius     = c.lightRadius;
                light.castShadow = c.lightCastShadow;

                auto& mat = previewRegistry_.get_or_emplace<MaterialComponent>(e);
                mat.albedo            = c.lightColor;
                mat.emissive          = c.lightColor;
                mat.emissiveIntensity = 2.0f;
                mat.roughness         = 0.3f;
                mat.metallic          = 0.0f;
                if (previewRegistry_.all_of<MeshComponent>(e)) previewRegistry_.remove<MeshComponent>(e);
            } else if (c.type == ConstructComponentType::Collider) {
                auto& col = previewRegistry_.get_or_emplace<ColliderComponent>(e);
                col.type          = static_cast<ColliderComponent::Type>(c.colliderShape);
                col.boxSize       = c.boxSize;
                col.sphereRadius  = c.sphereRadius;
                col.capsuleHeight = c.capsuleHeight;
                col.capsuleRadius = c.capsuleRadius;
                col.center        = c.colliderCenter;
                col.collision     = c.collision;

                auto& mat = previewRegistry_.get_or_emplace<MaterialComponent>(e);
                const bool isTrig = (c.collision.preset == CollisionPreset::TriggerVolume) ||
                                    (c.collision.objectChannel == CollisionChannel::Trigger);
                mat.albedo            = isTrig ? Vec3(0.95f, 0.78f, 0.20f) : Vec3(0.22f, 0.85f, 0.42f);
                mat.emissive          = mat.albedo;
                mat.emissiveIntensity = 0.15f;
                mat.roughness         = 0.85f;
                mat.metallic          = 0.0f;
                if (previewRegistry_.all_of<LightComponent>(e)) previewRegistry_.remove<LightComponent>(e);
                if (previewRegistry_.all_of<MeshComponent>(e)) previewRegistry_.remove<MeshComponent>(e);
            } else if (c.type == ConstructComponentType::AudioSource) {
                auto& a = previewRegistry_.get_or_emplace<AudioSourceComponent>(e);
                a.clipPath  = c.audioClipPath;
                a.volume    = c.audioVolume;
                a.loop      = c.audioLoop;
                a.spatial3D = c.audioSpatial;

                auto& mat = previewRegistry_.get_or_emplace<MaterialComponent>(e);
                mat.albedo            = Vec3(0.20f, 0.85f, 0.55f);
                mat.emissive          = Vec3(0.10f, 0.45f, 0.25f);
                mat.emissiveIntensity = 0.4f;
                if (previewRegistry_.all_of<LightComponent>(e)) previewRegistry_.remove<LightComponent>(e);
                if (previewRegistry_.all_of<MeshComponent>(e)) previewRegistry_.remove<MeshComponent>(e);
            }
        }
    }

    void RebuildConstructHierarchyOnRoot(entt::registry* reg, entt::entity root) const {
        if (!reg || !reg->valid(root)) return;

        auto& tag = reg->get_or_emplace<TagComponent>(root);
        if (!asset_.constructName.empty()) tag.name = asset_.constructName;
        if (!asset_.tags.empty()) tag.tag = asset_.tags.front();
        else tag.tag = "Construct";

        if (!currentFilePath_.empty()) {
            reg->emplace_or_replace<ConstructInstanceComponent>(root, ConstructInstanceComponent{ currentFilePath_ });
        }

        if (!asset_.nodeCodeGraphPath.empty()) {
            auto& nc = reg->get_or_emplace<NodeCodeComponent>(root);
            nc.graphPath = asset_.nodeCodeGraphPath;
            nc.enabled   = true;
            nc.autoStart = asset_.lifecycle.autoStartNodeCode;
        }

        // Destroy previous child entities before rebuilding
        if (auto* ch = reg->try_get<ChildrenComponent>(root)) {
            auto oldChildren = ch->children;
            ch->children.clear();
            for (auto c : oldChildren) {
                if (reg->valid(c)) {
                    reg->destroy(c);
                }
            }
        } else {
            reg->emplace<ChildrenComponent>(root);
        }

        for (const auto& c : asset_.components) {
            auto child = reg->create();
            PopulateComponentEntity(reg, child, c);
            EditorContext::SetParent(child, root);
        }
    }

    void SpawnInScene() {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;
        EditorContext::PushUndoSnapshot();

        auto root = reg->create();
        auto& tr = reg->emplace<TransformComponent>(root);
        tr.position = Vec3(0.0f, 1.5f, 0.0f);
        tr.shadowCacheDirty = true;

        RebuildConstructHierarchyOnRoot(reg, root);
        EditorContext::SetSelectedEntity(root);
        ConsolePanel::LogInfo("[Construct] Spawned '" + asset_.constructName + "' (" +
                              std::to_string(asset_.components.size()) + " component(s)).");
    }

    void SyncInstancesInScene() {
        auto* reg = EditorContext::GetRegistry();
        if (!reg || currentFilePath_.empty()) return;

        std::vector<entt::entity> roots;
        for (auto [entity, inst] : reg->view<ConstructInstanceComponent>().each()) {
            if (inst.constructPath == currentFilePath_) {
                roots.push_back(entity);
            }
        }
        for (auto root : roots) {
            RebuildConstructHierarchyOnRoot(reg, root);
        }
        ConsolePanel::LogInfo("[Construct] Synced " + std::to_string(roots.size()) + " instance(s) in scene.");
    }

    void FitColliderToFirstMesh(ConstructComponentDesc& colliderComp) {
        for (const auto& c : asset_.components) {
            if (c.type != ConstructComponentType::StaticMesh || c.meshPath.empty()) continue;
            Assets::ResolvedStaticMesh resolved{};
            if (!Assets::StaticMeshCache::Get().Resolve(c.meshPath, resolved)) continue;

            PushLocalUndo();
            const Vec3 sz(
                std::max(0.05f, (resolved.boundsMax.x - resolved.boundsMin.x) * c.localScale.x),
                std::max(0.05f, (resolved.boundsMax.y - resolved.boundsMin.y) * c.localScale.y),
                std::max(0.05f, (resolved.boundsMax.z - resolved.boundsMin.z) * c.localScale.z)
            );
            const Vec3 center(
                (resolved.boundsMin.x + resolved.boundsMax.x) * 0.5f * c.localScale.x,
                (resolved.boundsMin.y + resolved.boundsMax.y) * 0.5f * c.localScale.y,
                (resolved.boundsMin.z + resolved.boundsMax.z) * 0.5f * c.localScale.z
            );

            colliderComp.colliderCenter = center;
            if (colliderComp.colliderShape == ConstructColliderShape::Box) {
                colliderComp.boxSize = sz;
            } else if (colliderComp.colliderShape == ConstructColliderShape::Sphere) {
                colliderComp.sphereRadius = std::max({ sz.x, sz.y, sz.z }) * 0.5f;
            } else if (colliderComp.colliderShape == ConstructColliderShape::Capsule) {
                colliderComp.capsuleRadius = std::max(sz.x, sz.z) * 0.5f;
                colliderComp.capsuleHeight = sz.y;
            }
            ConsolePanel::LogInfo("[Construct] Fitted collider to mesh bounds: " + c.name);
            return;
        }
        ConsolePanel::LogWarning("[Construct] No StaticMesh with a valid .smesh.json found to fit collider.");
    }

    void DrawToolbar() {
        if (ImGui::Button("New")) {
            asset_ = ConstructAsset::CreateDefault("NewConstruct");
            currentFilePath_.clear();
            selectedComponentIndex_ = asset_.components.empty() ? -1 : 0;
            renamingComponentIndex_ = -1;
            undoStack_.clear();
            redoStack_.clear();
            isDirty_ = false;
            previewEntities_.clear();
            previewRegistry_.clear();
        }
        ImGui::SameLine();
        if (ImGui::Button("Open...")) {
            std::string p = OpenConstructDialog();
            if (!p.empty()) OpenFromFile(p);
        }
        ImGui::SameLine();
        if (ImGui::Button("Save")) {
            SaveCurrentConstruct();
        }
        ImGui::SameLine();
        if (ImGui::Button("Save & Sync")) {
            std::string p = currentFilePath_.empty() ? SaveConstructDialog(asset_.constructName) : currentFilePath_;
            if (!p.empty() && SaveConstructToFile(asset_, p)) {
                currentFilePath_ = p;
                isDirty_ = false;
                SyncInstancesInScene();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Spawn in Scene")) {
            SpawnInScene();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(undoStack_.empty());
        if (ImGui::SmallButton("Undo")) LocalUndo();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(redoStack_.empty());
        if (ImGui::SmallButton("Redo")) LocalRedo();
        ImGui::EndDisabled();

        ImGui::SameLine();
        const std::string dirtyMark = isDirty_ ? "*" : "";
        const std::string fileLabel = currentFilePath_.empty()
            ? ("[Unsaved: " + asset_.constructName + dirtyMark + "]")
            : ("[" + std::filesystem::path(currentFilePath_).filename().string() + dirtyMark + "]");
        ImGui::TextDisabled("%s", fileLabel.c_str());
    }

    void DrawComponentsTree() {
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "Components");
        ImGui::SameLine();
        if (ImGui::SmallButton("+ Add")) {
            ImGui::OpenPopup("AddConstructCompPopup");
        }

        if (ImGui::BeginPopup("AddConstructCompPopup")) {
            auto addComp = [&](const char* label, ConstructComponentType type, ConstructColliderShape shape = ConstructColliderShape::Box) {
                if (ImGui::MenuItem(label)) {
                    PushLocalUndo();
                    ConstructComponentDesc c{};
                    c.id   = "comp_" + std::to_string(asset_.components.size() + 1);
                    c.name = label;
                    c.type = type;
                    c.colliderShape = shape;
                    if (type == ConstructComponentType::Collider) {
                        c.collision.ApplyPreset(CollisionPreset::BlockAllDynamic);
                    } else if (type == ConstructComponentType::PointLight) {
                        c.localPosition  = Vec3(0.0f, 2.2f, 0.0f);
                        c.localScale     = Vec3(0.25f, 0.25f, 0.25f);
                        c.lightIntensity = 4.0f;
                        c.lightRadius    = 10.0f;
                    } else if (type == ConstructComponentType::SpotLight) {
                        c.localPosition  = Vec3(0.0f, 2.5f, 1.2f);
                        c.localRotation  = Vec3(-45.0f, 0.0f, 0.0f);
                        c.localScale     = Vec3(0.25f, 0.25f, 0.35f);
                        c.lightIntensity = 5.0f;
                        c.lightRadius    = 14.0f;
                        c.spotAngle      = 45.0f;
                        c.spotInnerAngle = 28.0f;
                    } else if (type == ConstructComponentType::DirectionalLight) {
                        c.localPosition  = Vec3(0.0f, 3.5f, 0.0f);
                        c.localRotation  = Vec3(-50.0f, 35.0f, 0.0f);
                        c.localScale     = Vec3(0.30f, 0.30f, 0.30f);
                        c.lightIntensity = 2.5f;
                    } else if (type == ConstructComponentType::AudioSource) {
                        c.localPosition = Vec3(0.0f, 1.2f, 0.0f);
                        c.localScale    = Vec3(0.35f, 0.35f, 0.35f);
                    }
                    asset_.components.push_back(std::move(c));
                    selectedComponentIndex_ = static_cast<int>(asset_.components.size()) - 1;
                    previewEntities_.clear();
                }
            };
            addComp("StaticMesh",        ConstructComponentType::StaticMesh);
            ImGui::Separator();
            addComp("Box Collider",      ConstructComponentType::Collider, ConstructColliderShape::Box);
            addComp("Sphere Collider",   ConstructComponentType::Collider, ConstructColliderShape::Sphere);
            addComp("Capsule Collider",  ConstructComponentType::Collider, ConstructColliderShape::Capsule);
            ImGui::Separator();
            addComp("PointLight",        ConstructComponentType::PointLight);
            addComp("SpotLight",         ConstructComponentType::SpotLight);
            addComp("DirectionalLight",  ConstructComponentType::DirectionalLight);
            ImGui::Separator();
            addComp("AudioSource",       ConstructComponentType::AudioSource);
            ImGui::EndPopup();
        }

        ImGui::BeginChild("ComponentsList", ImVec2(0.0f, 200.0f), false);
        for (int i = 0; i < static_cast<int>(asset_.components.size()); ++i) {
            auto& c = asset_.components[static_cast<size_t>(i)];
            ImGui::PushID(i);

            if (renamingComponentIndex_ == i) {
                if (focusRenameInput_) {
                    ImGui::SetKeyboardFocusHere();
                    focusRenameInput_ = false;
                }
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::InputText("##InlineRename", renameCompBuf_, sizeof(renameCompBuf_),
                    ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
                    if (renameCompBuf_[0] != '\0') {
                        PushLocalUndo();
                        c.name = renameCompBuf_;
                    }
                    renamingComponentIndex_ = -1;
                } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                           (!ImGui::IsItemActive() && !ImGui::IsItemFocused() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
                    renamingComponentIndex_ = -1;
                }
            } else {
                std::string label = std::string(c.name) + " (" + ConstructComponentTypeName(c.type) + ")";
                if (ImGui::Selectable(label.c_str(), selectedComponentIndex_ == i)) {
                    selectedComponentIndex_ = i;
                }
                if (ImGui::BeginPopupContextItem()) {
                    selectedComponentIndex_ = i;
                    if (ImGui::MenuItem("Rename (F2)")) {
                        renamingComponentIndex_ = i;
                        std::strncpy(renameCompBuf_, c.name.c_str(), sizeof(renameCompBuf_) - 1);
                        renameCompBuf_[sizeof(renameCompBuf_) - 1] = '\0';
                        focusRenameInput_ = true;
                    }
                    if (ImGui::MenuItem("Duplicate (Ctrl+D)")) {
                        DuplicateSelectedComponent();
                        ImGui::EndPopup();
                        ImGui::PopID();
                        break;
                    }
                    if (ImGui::MenuItem("Remove Component (Del)")) {
                        RemoveSelectedComponent();
                        ImGui::EndPopup();
                        ImGui::PopID();
                        break;
                    }
                    ImGui::EndPopup();
                }
            }
            ImGui::PopID();
        }
        ImGui::EndChild();

        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                std::string dropped(static_cast<const char*>(payload->Data));
                if (EndsWithCI(dropped, ".smesh.json")) {
                    AddStaticMeshComponentFromAsset(dropped);
                }
            }
            ImGui::EndDragDropTarget();
        }
    }

    void DrawVariablesList() {
        ImGui::TextColored(ImVec4(0.35f, 0.90f, 0.72f, 1.0f), "Variables");
        ImGui::SetNextItemWidth(130.0f);
        ImGui::InputTextWithHint("##NewConstructVar", "Name...", newVarBuf_, sizeof(newVarBuf_));
        ImGui::SameLine();
        if (ImGui::SmallButton("+ Var") && newVarBuf_[0] != '\0') {
            PushLocalUndo();
            ConstructVariableDesc v{};
            v.name = newVarBuf_;
            asset_.variables.push_back(std::move(v));
            newVarBuf_[0] = '\0';
        }

        const char* varTypes[] = { "Float", "Int", "Bool", "Vector", "Rotator", "String" };
        for (size_t i = 0; i < asset_.variables.size(); ++i) {
            auto& v = asset_.variables[i];
            ImGui::PushID(static_cast<int>(5000 + i));
            ImGui::Text("%s", v.name.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) {
                PushLocalUndo();
                asset_.variables.erase(asset_.variables.begin() + static_cast<ptrdiff_t>(i));
                ImGui::PopID();
                break;
            }
            int typeIdx = 0;
            for (int t = 0; t < 6; ++t) if (v.typeName == varTypes[t]) { typeIdx = t; break; }
            ImGui::SetNextItemWidth(95.0f);
            if (ImGui::Combo("##Type", &typeIdx, varTypes, 6)) { v.typeName = varTypes[typeIdx]; isDirty_ = true; }
            ImGui::SameLine();
            if (ImGui::Checkbox("Expose", &v.exposeOnSpawn)) isDirty_ = true;

            if (v.typeName == "Float") {
                if (ImGui::DragFloat("Default", &v.floatVal, 0.1f)) isDirty_ = true;
            } else if (v.typeName == "Int") {
                if (ImGui::DragInt("Default", &v.intVal)) isDirty_ = true;
            } else if (v.typeName == "Bool") {
                if (ImGui::Checkbox("Default", &v.boolVal)) isDirty_ = true;
            } else if (v.typeName == "Vector" || v.typeName == "Rotator") {
                if (ImGui::DragFloat3("Default", &v.vecVal.x, 0.1f)) isDirty_ = true;
            } else {
                char sbuf[128] = {};
                std::strncpy(sbuf, v.strVal.c_str(), sizeof(sbuf) - 1);
                if (ImGui::InputText("Default", sbuf, sizeof(sbuf))) { v.strVal = sbuf; isDirty_ = true; }
            }
            ImGui::Separator();
            ImGui::PopID();
        }
    }

    void DrawViewportTab() {
        ImGui::Checkbox("Floor", &showStudioFloor_);
        ImGui::SameLine();
        ImGui::Checkbox("Show Colliders", &showColliders_);
        ImGui::SameLine();
        ImGui::TextDisabled("| RMB+WASD: Fly | W/E/R: Gizmo | F: Focus | Ctrl+D / Del");

        SyncAssetToPreviewRegistry();

        entt::entity selectedEnt = entt::null;
        if (selectedComponentIndex_ >= 0 && selectedComponentIndex_ < static_cast<int>(previewEntities_.size())) {
            selectedEnt = previewEntities_[static_cast<size_t>(selectedComponentIndex_)];
        }

        previewViewport_.RenderEmbedded(&previewRegistry_, selectedEnt, "ConstructViewport");

        if (selectedEnt != entt::null && selectedEnt != studioFloorEntity_) {
            for (int i = 0; i < static_cast<int>(previewEntities_.size()); ++i) {
                if (previewEntities_[static_cast<size_t>(i)] == selectedEnt) {
                    selectedComponentIndex_ = i;
                    break;
                }
            }
        }

        if (selectedComponentIndex_ >= 0 && selectedComponentIndex_ < static_cast<int>(previewEntities_.size())) {
            entt::entity e = previewEntities_[static_cast<size_t>(selectedComponentIndex_)];
            if (previewRegistry_.valid(e) && previewRegistry_.all_of<TransformComponent>(e)) {
                const auto& tr = previewRegistry_.get<TransformComponent>(e);
                auto& c = asset_.components[static_cast<size_t>(selectedComponentIndex_)];
                const Vec3 newRot(RadToDeg(tr.rotation.x), RadToDeg(tr.rotation.y), RadToDeg(tr.rotation.z));
                if (c.localPosition.x != tr.position.x || c.localPosition.y != tr.position.y || c.localPosition.z != tr.position.z ||
                    c.localScale.x != tr.scale.x || c.localScale.y != tr.scale.y || c.localScale.z != tr.scale.z) {
                    isDirty_ = true;
                }
                c.localPosition = tr.position;
                c.localRotation = newRot;
                c.localScale    = tr.scale;
            }
        }

        Construct::ConstructViewportHost::Get().MarkActive(&previewViewport_, &previewRegistry_);
    }

    void DrawNodeCodeTab() {
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "Construct NodeCode Logic");
        ImGui::Separator();

        char pathBuf[260] = {};
        std::strncpy(pathBuf, asset_.nodeCodeGraphPath.c_str(), sizeof(pathBuf) - 1);
        if (ImGui::InputText("NodeCode Graph (.snc.json)", pathBuf, sizeof(pathBuf))) {
            asset_.nodeCodeGraphPath = pathBuf;
            isDirty_ = true;
        }

        if (ImGui::Button("Browse Graph...")) {
            std::string p = BrowseNodeCodeDialog();
            if (!p.empty()) { asset_.nodeCodeGraphPath = p; isDirty_ = true; }
        }
        ImGui::SameLine();
        if (ImGui::Button("Create New Graph")) {
            std::string dir = "E:/StrataEngine/Content/Constructs/Graphs";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            std::string newPath = dir + "/" + (asset_.constructName.empty() ? "Construct" : asset_.constructName) + ".snc.json";
            LogicGraph::BpGraphData g{};
            u32 ev = LogicGraph::CreateNode(g, LogicGraph::BpNodeKind::EventBeginPlay, ImVec2(40.0f, 60.0f));
            u32 pr = LogicGraph::CreateNode(g, LogicGraph::BpNodeKind::PrintString,    ImVec2(280.0f, 50.0f));
            if (auto* n = g.FindNode(pr)) n->strVal = asset_.constructName + " BeginPlay!";
            LogicGraph::ConnectNodes(g, ev, 0, pr, 0);
            if (LogicGraph::SaveLogicGraphToFile(g, newPath)) {
                asset_.nodeCodeGraphPath = newPath;
                isDirty_ = true;
                ConsolePanel::LogInfo("[Construct] Created NodeCode graph: " + newPath);
            }
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(asset_.nodeCodeGraphPath.empty());
        if (ImGui::Button("Open in NodeCode Editor")) {
            LogicGraph::ActiveGraphRequest::Get().pendingOpenPath = asset_.nodeCodeGraphPath;
            LogicGraph::ActiveGraphRequest::Get().openAsMission   = false;
        }
        ImGui::EndDisabled();
    }

    void DrawClassDefaultsTab() {
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "Construct Class Defaults");
        ImGui::Separator();

        char nameBuf[128] = {};
        std::strncpy(nameBuf, asset_.constructName.c_str(), sizeof(nameBuf) - 1);
        if (ImGui::InputText("Construct Name", nameBuf, sizeof(nameBuf))) { asset_.constructName = nameBuf; isDirty_ = true; }

        char typeBuf[64] = {};
        std::strncpy(typeBuf, asset_.baseType.c_str(), sizeof(typeBuf) - 1);
        if (ImGui::InputText("Base Type", typeBuf, sizeof(typeBuf))) { asset_.baseType = typeBuf; isDirty_ = true; }

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.35f, 1.0f), "Lifecycle");
        if (ImGui::DragFloat("Initial Life Span (s)", &asset_.lifecycle.initialLifeSpan, 0.1f, 0.0f, 3600.0f, "%.2f (0 = Infinite)")) isDirty_ = true;
        if (ImGui::Checkbox("Start with Tick Enabled", &asset_.lifecycle.startWithTickEnabled)) isDirty_ = true;
        if (ImGui::Checkbox("Auto Start NodeCode", &asset_.lifecycle.autoStartNodeCode)) isDirty_ = true;
    }

    void DrawDetailsPanel() {
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "Details");
        ImGui::Separator();

        if (selectedComponentIndex_ < 0 || selectedComponentIndex_ >= static_cast<int>(asset_.components.size())) {
            ImGui::TextDisabled("Select a component to edit its properties.");
            return;
        }

        auto& c = asset_.components[static_cast<size_t>(selectedComponentIndex_)];

        char cname[128] = {};
        std::strncpy(cname, c.name.c_str(), sizeof(cname) - 1);
        if (ImGui::InputText("Name", cname, sizeof(cname))) { c.name = cname; isDirty_ = true; }

        if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::DragFloat3("Location", &c.localPosition.x, 0.05f)) isDirty_ = true;
            if (ImGui::DragFloat3("Rotation", &c.localRotation.x, 0.5f))  isDirty_ = true;
            if (ImGui::DragFloat3("Scale",    &c.localScale.x,    0.05f)) isDirty_ = true;
        }

        if (c.type == ConstructComponentType::StaticMesh) {
            if (ImGui::CollapsingHeader("Mesh & Material", ImGuiTreeNodeFlags_DefaultOpen)) {
                char mPath[260] = {};
                std::strncpy(mPath, c.meshPath.c_str(), sizeof(mPath) - 1);
                if (ImGui::InputText("Mesh Asset", mPath, sizeof(mPath))) { c.meshPath = mPath; isDirty_ = true; }
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                        std::string dropped(static_cast<const char*>(payload->Data));
                        if (EndsWithCI(dropped, ".smesh.json")) {
                            PushLocalUndo();
                            c.meshPath = dropped;
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                char matPath[260] = {};
                std::strncpy(matPath, c.materialPath.c_str(), sizeof(matPath) - 1);
                if (ImGui::InputText("Material Asset", matPath, sizeof(matPath))) { c.materialPath = matPath; isDirty_ = true; }
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                        std::string dropped(static_cast<const char*>(payload->Data));
                        if (EndsWithCI(dropped, ".smat.json")) {
                            PushLocalUndo();
                            c.materialPath = dropped;
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                if (ImGui::ColorEdit3("Albedo", &c.albedo.x))             isDirty_ = true;
                if (StrataUI::SliderFloat("Metallic",  &c.metallic,  0.0f, 1.0f))  isDirty_ = true;
                if (StrataUI::SliderFloat("Roughness", &c.roughness, 0.05f, 1.0f)) isDirty_ = true;
                if (ImGui::Checkbox("Cast Shadow", &c.castShadow))        isDirty_ = true;
            }
        } else if (c.type == ConstructComponentType::Collider) {
            if (ImGui::CollapsingHeader("Collider Shape", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::Button("Fit Collider to Mesh")) {
                    FitColliderToFirstMesh(c);
                }

                const char* shapes[] = { "Box", "Sphere", "Capsule", "Mesh" };
                int sh = static_cast<int>(c.colliderShape);
                if (ImGui::Combo("Shape", &sh, shapes, 4)) { c.colliderShape = static_cast<ConstructColliderShape>(sh); isDirty_ = true; }

                if (c.colliderShape == ConstructColliderShape::Box) {
                    if (ImGui::DragFloat3("Box Size", &c.boxSize.x, 0.05f, 0.05f, 100.0f)) isDirty_ = true;
                } else if (c.colliderShape == ConstructColliderShape::Sphere) {
                    if (ImGui::DragFloat("Sphere Radius", &c.sphereRadius, 0.05f, 0.05f, 100.0f)) isDirty_ = true;
                } else if (c.colliderShape == ConstructColliderShape::Capsule) {
                    if (ImGui::DragFloat("Capsule Height", &c.capsuleHeight, 0.05f, 0.1f, 100.0f)) isDirty_ = true;
                    if (ImGui::DragFloat("Capsule Radius", &c.capsuleRadius, 0.05f, 0.05f, 100.0f)) isDirty_ = true;
                }
                if (ImGui::DragFloat3("Center Offset", &c.colliderCenter.x, 0.05f)) isDirty_ = true;
            }

            if (ImGui::CollapsingHeader("Physics", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::Checkbox("Simulate Physics", &c.simulatePhysics)) isDirty_ = true;
                if (ImGui::Checkbox("Is Static",        &c.isStatic))        isDirty_ = true;
                if (ImGui::Checkbox("Is Kinematic",     &c.isKinematic))     isDirty_ = true;
                if (ImGui::DragFloat("Mass",        &c.mass,        0.1f,  0.01f, 10000.0f)) isDirty_ = true;
                if (StrataUI::SliderFloat("Friction",  &c.friction,    0.0f,  1.0f))            isDirty_ = true;
                if (StrataUI::SliderFloat("Restitution", &c.restitution, 0.0f, 1.0f))           isDirty_ = true;
            }

            if (ImGui::CollapsingHeader("Collision", ImGuiTreeNodeFlags_DefaultOpen)) {
                const char* presets[] = {
                    "BlockAll", "BlockAllDynamic", "OverlapAllDynamic", "TriggerVolume",
                    "Pawn", "PhysicsProp", "Projectile", "NoCollision", "Custom"
                };
                int presetIdx = static_cast<int>(c.collision.preset);
                if (ImGui::Combo("Collision Preset", &presetIdx, presets, 9)) {
                    c.collision.ApplyPreset(static_cast<CollisionPreset>(presetIdx));
                    isDirty_ = true;
                }

                const char* channels[] = {
                    "WorldStatic", "WorldDynamic", "Pawn", "PhysicsBody",
                    "Trigger", "Projectile", "Visibility", "Interactable"
                };
                int chIdx = static_cast<int>(c.collision.objectChannel);
                if (ImGui::Combo("Object Channel", &chIdx, channels, 8)) {
                    c.collision.objectChannel = static_cast<CollisionChannel>(chIdx);
                    c.collision.preset = CollisionPreset::Custom;
                    isDirty_ = true;
                }

                if (ImGui::Checkbox("Generate Overlap Events", &c.collision.generateOverlapEvents)) isDirty_ = true;
                if (ImGui::Checkbox("Simulation Generates Hit Events", &c.collision.notifyRigidBodyCollision)) isDirty_ = true;

                ImGui::Separator();
                ImGui::TextDisabled("Collision Responses");
                if (ImGui::BeginTable("CollisionMatrix", 4, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg)) {
                    ImGui::TableSetupColumn("Channel", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("Ign",     ImGuiTableColumnFlags_WidthFixed, 28.0f);
                    ImGui::TableSetupColumn("Ovl",     ImGuiTableColumnFlags_WidthFixed, 28.0f);
                    ImGui::TableSetupColumn("Blk",     ImGuiTableColumnFlags_WidthFixed, 28.0f);
                    ImGui::TableHeadersRow();

                    for (size_t i = 0; i < kCollisionChannelCount; ++i) {
                        auto ch = static_cast<CollisionChannel>(i);
                        auto resp = c.collision.responses[i];
                        ImGui::TableNextRow();
                        ImGui::PushID(static_cast<int>(800 + i));

                        ImGui::TableSetColumnIndex(0);
                        ImGui::TextUnformatted(CollisionChannelName(ch));

                        ImGui::TableSetColumnIndex(1);
                        if (ImGui::RadioButton("##Ign", resp == CollisionResponse::Ignore)) {
                            c.collision.SetResponse(ch, CollisionResponse::Ignore);
                            isDirty_ = true;
                        }
                        ImGui::TableSetColumnIndex(2);
                        if (ImGui::RadioButton("##Ovl", resp == CollisionResponse::Overlap)) {
                            c.collision.SetResponse(ch, CollisionResponse::Overlap);
                            isDirty_ = true;
                        }
                        ImGui::TableSetColumnIndex(3);
                        if (ImGui::RadioButton("##Blk", resp == CollisionResponse::Block)) {
                            c.collision.SetResponse(ch, CollisionResponse::Block);
                            isDirty_ = true;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
            }
        } else if (IsConstructLightType(c.type)) {
            if (ImGui::CollapsingHeader("Light", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::ColorEdit3("Color", &c.lightColor.x))                         isDirty_ = true;
                if (ImGui::DragFloat("Intensity", &c.lightIntensity, 0.1f, 0.0f, 100.0f)) isDirty_ = true;
                if (c.type != ConstructComponentType::DirectionalLight) {
                    if (ImGui::DragFloat("Radius", &c.lightRadius, 0.2f, 0.5f, 200.0f))   isDirty_ = true;
                }
                if (c.type == ConstructComponentType::SpotLight) {
                    if (StrataUI::SliderFloat("Outer Cone Angle", &c.spotAngle, 5.0f, 120.0f))      isDirty_ = true;
                    if (StrataUI::SliderFloat("Inner Cone Angle", &c.spotInnerAngle, 1.0f, c.spotAngle)) isDirty_ = true;
                }
                if (ImGui::Checkbox("Cast Shadow", &c.lightCastShadow))                   isDirty_ = true;
            }
        } else if (c.type == ConstructComponentType::AudioSource) {
            if (ImGui::CollapsingHeader("Audio", ImGuiTreeNodeFlags_DefaultOpen)) {
                char aPath[260] = {};
                std::strncpy(aPath, c.audioClipPath.c_str(), sizeof(aPath) - 1);
                if (ImGui::InputText("Clip Path", aPath, sizeof(aPath))) { c.audioClipPath = aPath; isDirty_ = true; }
                if (StrataUI::SliderFloat("Volume", &c.audioVolume, 0.0f, 2.0f)) isDirty_ = true;
                if (ImGui::Checkbox("Loop", &c.audioLoop))                    isDirty_ = true;
                if (ImGui::Checkbox("Spatial 3D", &c.audioSpatial))           isDirty_ = true;
            }
        }
    }

    ConstructAsset              asset_{};
    std::string                 currentFilePath_;
    int                         selectedComponentIndex_ = -1;
    int                         renamingComponentIndex_ = -1;
    bool                        focusRenameInput_       = false;
    bool                        isDirty_                = false;
    char                        newVarBuf_[64]          = {};
    char                        renameCompBuf_[128]     = {};
    std::vector<ConstructAsset> undoStack_;
    std::vector<ConstructAsset> redoStack_;

    ViewportPanel               previewViewport_;
    entt::registry              previewRegistry_;
    std::vector<entt::entity>   previewEntities_;
    entt::entity                studioFloorEntity_ = entt::null;
    bool                        showStudioFloor_   = true;
    bool                        showColliders_     = false;
};

} // namespace StrataEngine
