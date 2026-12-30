#pragma once

#include "Assets/MaterialAssetManager.hpp"
#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Core/Types.hpp"
#include "Editor/EditorContext.hpp"
#include "Editor/EditorHistory.hpp"
#include "EditorUI/core/EditableWidgets.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "EditorUI/panels/material/MaterialGraphCompiler.hpp"
#include "EditorUI/panels/material/MaterialGraphTypes.hpp"
#include "EditorUI/panels/material/MaterialPreviewRenderer.hpp"
#include "EditorUI/panels/material/MaterialPsoCache.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <imgui.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace StrataEngine {

class MaterialGraphPanel {
public:
    MaterialGraphPanel() {
        BuildDefaultGraph();
        CreateInitialDoc();
    }

    void Render() noexcept {
        ProcessPendingRequests();

        if (ImGui::Begin("Shader Graph")) {
            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
                EditorHistoryRouter::Get().SetActivePanel(
                    "Shader Graph",
                    [this]() { PerformUndo(); },
                    [this]() { PerformRedo(); },
                    [this]() { return !undoStack_.empty(); },
                    [this]() { return !redoStack_.empty(); });
            }
            DrawDocumentTabs();
            DrawToolbar();
            ImGui::Separator();

            const MaterialComponent previewMat = MaterialGraph::GraphCompiler::EvaluateMaterial(graph_, static_cast<f32>(ImGui::GetTime()));
            MaterialGraph::MaterialPreviewRenderer::Get().UpdateMaterial(previewMat);

            const f32 propsWidth = 250.0f;
            const f32 availW = ImGui::GetContentRegionAvail().x;
            const f32 canvasW = std::max(240.0f, availW - propsWidth - (showHlslPreview_ ? 280.0f : 8.0f));

            if (ImGui::BeginChild("MatGraphCanvas", ImVec2(canvasW, 0.0f), true,
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoMove)) {
                DrawCanvas();
            }
            ImGui::EndChild();

            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
                    std::string dropped(static_cast<const char*>(payload->Data));
                    HandleDroppedAsset(dropped);
                }
                ImGui::EndDragDropTarget();
            }

            ImGui::SameLine();
            if (ImGui::BeginChild("MatGraphProperties", ImVec2(propsWidth, 0.0f), true)) {
                DrawPreview3DWidget();
                ImGui::Separator();
                DrawPropertiesPanel();
            }
            ImGui::EndChild();

            if (showHlslPreview_) {
                ImGui::SameLine();
                if (ImGui::BeginChild("MatGraphHlsl", ImVec2(0.0f, 0.0f), true)) {
                    ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "Generated Viewport HLSL");
                    ImGui::Separator();
                    ImGui::TextUnformatted(lastGeneratedHlsl_.c_str());
                }
                ImGui::EndChild();
            }

            DrawGroupPopup();

            // Change-driven Live Sync to the active document's bound material (or selected if unbound)
            const u64 curHash = MaterialGraph::HashGraph(graph_);
            const bool changed = (curHash != lastSyncHash_);
            if (changed && activeDocIdx_ < docs_.size()) {
                docs_[activeDocIdx_].dirty = true;
            }
            if (liveSyncToSelected_ && (changed || MaterialGraph::IsAnimatedGraph(graph_))) {
                ApplyGraphToBoundTarget(false);
                lastSyncHash_ = curHash;
            }
        }
        ImGui::End();
    }

private:
    using GraphData = MaterialGraph::GraphData;
    using MatNode   = MaterialGraph::MatNode;
    using MatLink   = MaterialGraph::MatLink;
    using NodeKind  = MaterialGraph::NodeKind;

    void DrawPreview3DWidget() {
        auto& prev = MaterialGraph::MaterialPreviewRenderer::Get();
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "3D Material Preview");
        ImGui::SameLine();
        if (ImGui::SmallButton(prev.shapeMode == 0 ? "Sphere" : "Cube")) {
            prev.shapeMode = 1 - prev.shapeMode;
        }
        ImGui::SameLine();
        ImGui::Checkbox("Rot", &prev.autoRotate);

        if (prev.IsReady()) {
            const f32 sz = std::min(ImGui::GetContentRegionAvail().x, 224.0f);
            ImGui::Image(static_cast<ImTextureID>(prev.GetSrv().gpuPtr), ImVec2(sz, sz));
            if (ImGui::IsItemHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                prev.autoRotate = false;
                prev.yawAngle += ImGui::GetIO().MouseDelta.x * 0.015f;
            }
        } else {
            ImGui::TextDisabled("Inicializando preview 3D...");
        }
    }

    static std::string ToLower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    void PushUndo() {
        undoStack_.push_back(graph_);
        if (undoStack_.size() > 40) undoStack_.erase(undoStack_.begin());
        redoStack_.clear();
    }

    void PerformUndo() {
        if (undoStack_.empty()) return;
        redoStack_.push_back(graph_);
        graph_ = std::move(undoStack_.back());
        undoStack_.pop_back();
        selectedNodes_.clear(); primarySelectedNode_ = 0;
        if (showHlslPreview_) RebuildHlslPreview();
    }

    void PerformRedo() {
        if (redoStack_.empty()) return;
        undoStack_.push_back(graph_);
        graph_ = std::move(redoStack_.back());
        redoStack_.pop_back();
        selectedNodes_.clear(); primarySelectedNode_ = 0;
        if (showHlslPreview_) RebuildHlslPreview();
    }

    ImVec2 GraphToScreen(ImVec2 origin, ImVec2 gp) const noexcept {
        return ImVec2(origin.x + pan_.x + gp.x * zoom_, origin.y + pan_.y + gp.y * zoom_);
    }

    ImVec2 ScreenToGraph(ImVec2 origin, ImVec2 sp) const noexcept {
        return ImVec2((sp.x - origin.x - pan_.x) / zoom_, (sp.y - origin.y - pan_.y) / zoom_);
    }

    void HandleDroppedAsset(const std::string& path) {
        std::string low = ToLower(path);
        if (low.size() >= 10 && low.substr(low.size() - 10) == ".smat.json") {
            OpenAssetDocument(path);
            ConsolePanel::LogInfo("Material Graph abierto por Drag & Drop: " + std::filesystem::path(path).filename().string());
            return;
        }
        std::string ext = ToLower(std::filesystem::path(path).extension().string());
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp") {
            PushUndo();
            ImVec2 dropPos = ScreenToGraph(lastCanvasOrigin_, ImGui::GetMousePos());
            u32 id = MaterialGraph::CreateNode(graph_, NodeKind::TextureSample, dropPos, std::filesystem::path(path).filename().string());
            if (auto* n = graph_.FindNode(id)) n->texPath = path;
            SelectSingleNode(id);
            if (showHlslPreview_) RebuildHlslPreview();
            ConsolePanel::LogInfo("TextureSample creado por Drag & Drop: " + std::filesystem::path(path).filename().string());
        }
    }

    struct MatGraphDoc {
        std::string             docKey;
        std::string             displayName;
        std::string             assetPath;
        entt::entity            boundEntity = entt::null;
        GraphData               graph;
        std::vector<GraphData>  undoStack;
        std::vector<GraphData>  redoStack;
        std::unordered_set<u32> selectedNodes;
        u32                     primarySelectedNode = 0;
        ImVec2                  pan                 = ImVec2(30.0f, 25.0f);
        f32                     zoom                = 1.0f;
        bool                    liveSync            = false;
        bool                    dirty               = false;
        u64                     lastSyncHash        = 0;
        std::string             lastGeneratedHlsl;
    };

    void CreateInitialDoc() {
        docs_.clear();
        MatGraphDoc doc{};
        doc.docKey       = "scratch_1";
        doc.displayName  = "Untitled Material";
        doc.graph        = graph_;
        doc.pan          = pan_;
        doc.zoom         = zoom_;
        doc.liveSync     = liveSyncToSelected_;
        doc.lastSyncHash = MaterialGraph::HashGraph(graph_);
        doc.lastGeneratedHlsl = lastGeneratedHlsl_;
        docs_.push_back(std::move(doc));
        activeDocIdx_ = 0;
        lastSyncHash_ = docs_[0].lastSyncHash;
    }

    void SaveActiveDocState() {
        if (activeDocIdx_ >= docs_.size()) return;
        auto& d = docs_[activeDocIdx_];
        d.graph               = graph_;
        d.undoStack           = undoStack_;
        d.redoStack           = redoStack_;
        d.selectedNodes       = selectedNodes_;
        d.primarySelectedNode = primarySelectedNode_;
        d.pan                 = pan_;
        d.zoom                = zoom_;
        d.liveSync            = liveSyncToSelected_;
        d.lastSyncHash        = lastSyncHash_;
        d.lastGeneratedHlsl   = lastGeneratedHlsl_;
    }

    void SwitchToDoc(size_t idx) {
        if (idx >= docs_.size()) return;
        if (idx != activeDocIdx_) {
            SaveActiveDocState();
            activeDocIdx_ = idx;
        }
        auto& d = docs_[activeDocIdx_];
        graph_               = d.graph;
        undoStack_           = d.undoStack;
        redoStack_           = d.redoStack;
        selectedNodes_       = d.selectedNodes;
        primarySelectedNode_ = d.primarySelectedNode;
        pan_                 = d.pan;
        zoom_                = d.zoom;
        liveSyncToSelected_  = d.liveSync;
        lastSyncHash_        = d.lastSyncHash;
        lastGeneratedHlsl_   = d.lastGeneratedHlsl;
        if (showHlslPreview_) RebuildHlslPreview();
    }

    void OpenNewBlankDoc() {
        SaveActiveDocState();
        MatGraphDoc doc{};
        doc.docKey      = "scratch_" + std::to_string(++scratchCounter_);
        doc.displayName = "Material " + std::to_string(scratchCounter_);
        doc.liveSync    = false;
        docs_.push_back(std::move(doc));
        activeDocIdx_ = docs_.size() - 1;
        BuildDefaultGraph();
        lastSyncHash_ = MaterialGraph::HashGraph(graph_);
        SaveActiveDocState();
    }

    void OpenAssetDocument(const std::string& path) {
        if (path.empty()) return;
        std::string normKey = "asset:" + ToLower(std::filesystem::path(path).lexically_normal().string());
        for (size_t i = 0; i < docs_.size(); ++i) {
            if (docs_[i].docKey == normKey) {
                SwitchToDoc(i);
                return;
            }
        }
        SaveActiveDocState();
        GraphData loadedGraph{};
        bool ok = MaterialGraph::LoadMaterialGraphFromFile(path, loadedGraph);
        if (!ok) {
            MaterialComponent mat{};
            if (Assets::MaterialAssetManager::LoadMaterialFromFile(path, mat)) {
                loadedGraph = MaterialGraph::BuildGraphFromMaterial(mat);
                ok = true;
            }
        }
        if (!ok) {
            ConsolePanel::LogWarning("No se pudo cargar el material: " + path);
            return;
        }
        MatGraphDoc doc{};
        doc.docKey       = normKey;
        doc.displayName  = std::filesystem::path(path).filename().string();
        doc.assetPath    = path;
        doc.graph        = std::move(loadedGraph);
        doc.pan          = ImVec2(25.0f, 20.0f);
        doc.zoom         = 0.85f;
        doc.liveSync     = true;
        doc.dirty        = false;
        doc.lastSyncHash = MaterialGraph::HashGraph(doc.graph);
        docs_.push_back(std::move(doc));
        SwitchToDoc(docs_.size() - 1);
        pendingSelectTabIdx_ = static_cast<int>(activeDocIdx_);
    }

    void OpenEntityDocument(entt::entity e) {
        auto* reg = EditorContext::GetRegistry();
        if (!reg || e == entt::null || !reg->valid(e)) return;
        auto& mat = reg->get_or_emplace<MaterialComponent>(e);
        if (!mat.materialAssetPath.empty()) {
            OpenAssetDocument(mat.materialAssetPath);
            return;
        }
        const std::string key = "entity:" + std::to_string(static_cast<u32>(e));
        for (size_t i = 0; i < docs_.size(); ++i) {
            if (docs_[i].docKey == key) {
                SwitchToDoc(i);
                return;
            }
        }
        SaveActiveDocState();
        GraphData g{};
        if (!MaterialGraph::LoadGraphFromJsonString(mat.editorGraphJson, g)) {
            g = MaterialGraph::BuildGraphFromMaterial(mat);
        }
        std::string label = "Entity #" + std::to_string(static_cast<u32>(e));
        if (const auto* tag = reg->try_get<TagComponent>(e); tag && !tag->name.empty()) {
            label = tag->name + " (Mat)";
        }
        MatGraphDoc doc{};
        doc.docKey       = key;
        doc.displayName  = label;
        doc.boundEntity  = e;
        doc.graph        = std::move(g);
        doc.pan          = ImVec2(25.0f, 20.0f);
        doc.zoom         = 0.85f;
        doc.liveSync     = true;
        doc.dirty        = false;
        doc.lastSyncHash = MaterialGraph::HashGraph(doc.graph);
        docs_.push_back(std::move(doc));
        SwitchToDoc(docs_.size() - 1);
        pendingSelectTabIdx_ = static_cast<int>(activeDocIdx_);
    }

    void ProcessPendingRequests() {
        auto& req = MaterialGraph::MaterialGraphRequest::Get();
        if (!req.hasPendingOpen) return;
        const std::string asset = req.pendingAssetPath;
        const entt::entity ent  = req.pendingEntity;
        req.pendingAssetPath.clear();
        req.pendingEntity  = entt::null;
        req.hasPendingOpen = false;
        if (!asset.empty()) OpenAssetDocument(asset);
        else if (ent != entt::null) OpenEntityDocument(ent);
    }

    void DrawDocumentTabs() {
        if (docs_.empty()) CreateInitialDoc();
        int closeIdx = -1;
        if (ImGui::BeginTabBar("MatGraphDocTabs", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_FittingPolicyScroll)) {
            for (size_t i = 0; i < docs_.size(); ++i) {
                bool open = true;
                std::string tabTitle = docs_[i].displayName;
                if (docs_[i].dirty) tabTitle += "*";
                tabTitle += "##MatDoc_" + docs_[i].docKey;

                ImGuiTabItemFlags flags = (static_cast<int>(i) == pendingSelectTabIdx_) ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
                bool* pOpen = (docs_.size() > 1) ? &open : nullptr;
                if (ImGui::BeginTabItem(tabTitle.c_str(), pOpen, flags)) {
                    if (i != activeDocIdx_) SwitchToDoc(i);
                    ImGui::EndTabItem();
                }
                if (pOpen && !open) closeIdx = static_cast<int>(i);
            }
            if (ImGui::TabItemButton("+", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip)) {
                OpenNewBlankDoc();
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Nuevo Material Graph");
            ImGui::EndTabBar();
        }
        pendingSelectTabIdx_ = -1;
        if (closeIdx >= 0 && docs_.size() > 1) {
            SaveActiveDocState();
            docs_.erase(docs_.begin() + closeIdx);
            if (activeDocIdx_ >= docs_.size()) activeDocIdx_ = docs_.size() - 1;
            const size_t nextIdx = activeDocIdx_;
            activeDocIdx_ = static_cast<size_t>(-1);
            SwitchToDoc(nextIdx);
            pendingSelectTabIdx_ = static_cast<int>(activeDocIdx_);
        }
    }

    void CopySelectedNodes() {
        clipboardNodes_.clear();
        clipboardLinks_.clear();
        pasteCount_ = 0;
        if (selectedNodes_.empty()) return;
        std::unordered_set<u32> copiedIds;
        for (const auto& n : graph_.nodes) {
            if (n.kind == NodeKind::PbrOutput) continue;
            if (selectedNodes_.count(n.id)) {
                clipboardNodes_.push_back(n);
                copiedIds.insert(n.id);
            }
        }
        for (const auto& l : graph_.links) {
            if (copiedIds.count(l.fromNode) && copiedIds.count(l.toNode)) {
                clipboardLinks_.push_back(l);
            }
        }
    }

    void PasteClipboard() {
        if (clipboardNodes_.empty()) return;
        PushUndo();
        pasteCount_++;
        const f32 offset = 36.0f * static_cast<f32>(pasteCount_);
        std::unordered_map<u32, u32> idMap;
        selectedNodes_.clear();
        primarySelectedNode_ = 0;

        for (const auto& src : clipboardNodes_) {
            MatNode copy = src;
            copy.id = graph_.nextNodeId++;
            copy.pos.x += offset;
            copy.pos.y += offset;
            idMap[src.id] = copy.id;
            selectedNodes_.insert(copy.id);
            primarySelectedNode_ = copy.id;
            graph_.nodes.push_back(std::move(copy));
        }
        for (const auto& srcLink : clipboardLinks_) {
            auto itF = idMap.find(srcLink.fromNode);
            auto itT = idMap.find(srcLink.toNode);
            if (itF != idMap.end() && itT != idMap.end()) {
                MaterialGraph::ConnectNodes(graph_, itF->second, srcLink.fromPin, itT->second, srcLink.toPin);
            }
        }
        if (showHlslPreview_) RebuildHlslPreview();
    }

    void DuplicateSelectedNodes() {
        CopySelectedNodes();
        PasteClipboard();
    }

    static std::string OpenTextureDialog() {
        char fileBuf[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize     = sizeof(OPENFILENAMEA);
        ofn.lpstrFilter     = "Images (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile       = fileBuf;
        ofn.nMaxFile        = MAX_PATH;
        const std::string initDir = (Core::PathResolver::GetContentDir() / "Textures").make_preferred().string();
        ofn.lpstrInitialDir = initDir.c_str();
        ofn.lpstrTitle      = "Select Texture2D";
        ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) return std::string(fileBuf);
        return {};
    }

    static std::string OpenSmatDialog() {
        char fileBuf[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize     = sizeof(OPENFILENAMEA);
        ofn.lpstrFilter     = "Strata Material (*.smat.json)\0*.smat.json\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile       = fileBuf;
        ofn.nMaxFile        = MAX_PATH;
        const std::string initDir = (Core::PathResolver::GetContentDir() / "Materials").make_preferred().string();
        ofn.lpstrInitialDir = initDir.c_str();
        ofn.lpstrTitle      = "Load Material Graph (.smat.json)";
        ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) return std::string(fileBuf);
        return {};
    }

    static std::string SaveSmatDialog() {
        char fileBuf[MAX_PATH] = "NodeMaterial.smat.json";
        OPENFILENAMEA ofn{};
        ofn.lStructSize     = sizeof(OPENFILENAMEA);
        ofn.lpstrFilter     = "Strata Material (*.smat.json)\0*.smat.json\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile       = fileBuf;
        ofn.nMaxFile        = MAX_PATH;
        const std::string initDir = (Core::PathResolver::GetContentDir() / "Materials").make_preferred().string();
        ofn.lpstrInitialDir = initDir.c_str();
        ofn.lpstrTitle      = "Save Material Graph (.smat.json)";
        ofn.lpstrDefExt     = "json";
        ofn.Flags           = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetSaveFileNameA(&ofn)) {
            std::string res(fileBuf);
            if (res.size() < 10 || res.substr(res.size() - 10) != ".smat.json") res += ".smat.json";
            return res;
        }
        return {};
    }

    void SelectSingleNode(u32 id) {
        selectedNodes_.clear();
        if (id != 0) selectedNodes_.insert(id);
        primarySelectedNode_ = id;
    }

    void ToggleNodeSelection(u32 id) {
        if (selectedNodes_.count(id)) {
            selectedNodes_.erase(id);
            primarySelectedNode_ = selectedNodes_.empty() ? 0 : *selectedNodes_.begin();
        } else {
            selectedNodes_.insert(id);
            primarySelectedNode_ = id;
        }
    }

    void DeleteSelectedNodes() {
        if (selectedNodes_.empty()) return;
        std::unordered_set<u32> toRemove;
        for (u32 id : selectedNodes_) {
            if (const auto* n = graph_.FindNode(id); n && n->kind != NodeKind::PbrOutput) toRemove.insert(id);
        }
        if (toRemove.empty()) return;
        PushUndo();
        graph_.links.erase(std::remove_if(graph_.links.begin(), graph_.links.end(),
            [&](const MatLink& l) { return toRemove.count(l.fromNode) || toRemove.count(l.toNode); }), graph_.links.end());
        graph_.nodes.erase(std::remove_if(graph_.nodes.begin(), graph_.nodes.end(),
            [&](const MatNode& n) { return toRemove.count(n.id) != 0; }), graph_.nodes.end());
        for (u32 id : toRemove) selectedNodes_.erase(id);
        primarySelectedNode_ = selectedNodes_.empty() ? 0 : *selectedNodes_.begin();
        if (showHlslPreview_) RebuildHlslPreview();
    }

    void CreateGroupFromSelection(const std::string& groupName) {
        if (selectedNodes_.empty()) return;
        ImVec2 minP(1e9f, 1e9f), maxP(-1e9f, -1e9f);
        bool any = false;
        for (u32 id : selectedNodes_) {
            if (const auto* n = graph_.FindNode(id); n && n->kind != NodeKind::Comment) {
                minP.x = std::min(minP.x, n->pos.x); minP.y = std::min(minP.y, n->pos.y);
                maxP.x = std::max(maxP.x, n->pos.x + n->size.x); maxP.y = std::max(maxP.y, n->pos.y + n->size.y);
                any = true;
            }
        }
        if (!any) return;
        PushUndo();
        const f32 pad = 24.0f, topPad = 40.0f;
        u32 gid = MaterialGraph::CreateNode(graph_, NodeKind::Comment, ImVec2(minP.x - pad, minP.y - topPad), groupName.empty() ? "Group" : groupName);
        if (auto* gNode = graph_.FindNode(gid)) gNode->size = ImVec2((maxP.x - minP.x) + pad * 2.0f, (maxP.y - minP.y) + topPad + pad);
        SelectSingleNode(gid);
    }

    void BuildDefaultGraph() {
        graph_ = GraphData{};
        undoStack_.clear(); redoStack_.clear();
        selectedNodes_.clear(); primarySelectedNode_ = 0;
        pan_ = ImVec2(30.0f, 25.0f); zoom_ = 1.0f;

        graph_.outputNodeId = MaterialGraph::CreateNode(graph_, NodeKind::PbrOutput, ImVec2(480.0f, 70.0f));
        u32 colId   = MaterialGraph::CreateNode(graph_, NodeKind::Constant3Vector, ImVec2(70.0f,  40.0f), "Base Color");
        u32 metId   = MaterialGraph::CreateNode(graph_, NodeKind::ScalarParameter, ImVec2(70.0f, 170.0f), "Metallic");
        u32 roughId = MaterialGraph::CreateNode(graph_, NodeKind::ScalarParameter, ImVec2(70.0f, 290.0f), "Roughness");

        if (auto* n = graph_.FindNode(colId))   n->vecVal = Vec4(0.32f, 0.62f, 0.92f, 1.0f);
        if (auto* n = graph_.FindNode(metId))   n->vecVal.x = 0.15f;
        if (auto* n = graph_.FindNode(roughId)) n->vecVal.x = 0.38f;

        MaterialGraph::ConnectNodes(graph_, colId,   0, graph_.outputNodeId, 0);
        MaterialGraph::ConnectNodes(graph_, metId,   0, graph_.outputNodeId, 1);
        MaterialGraph::ConnectNodes(graph_, roughId, 0, graph_.outputNodeId, 2);
        RebuildHlslPreview();
    }

    void BuildAttributesBlendPreset() {
        PushUndo();
        graph_ = GraphData{};
        selectedNodes_.clear(); primarySelectedNode_ = 0;
        pan_ = ImVec2(15.0f, 20.0f); zoom_ = 0.85f;

        graph_.outputNodeId = MaterialGraph::CreateNode(graph_, NodeKind::PbrOutput, ImVec2(880.0f, 70.0f));
        u32 stoneCol = MaterialGraph::CreateNode(graph_, NodeKind::Constant3Vector, ImVec2(20.0f,  20.0f), "Stone Color");
        u32 mossCol  = MaterialGraph::CreateNode(graph_, NodeKind::Constant3Vector, ImVec2(20.0f, 165.0f), "Moss Color");
        u32 noiseId  = MaterialGraph::CreateNode(graph_, NodeKind::Noise,           ImVec2(20.0f, 305.0f), "Blend Mask");
        u32 makeA    = MaterialGraph::CreateNode(graph_, NodeKind::MakeMaterialAttributes,  ImVec2(235.0f,  20.0f), "Stone Attrs");
        u32 makeB    = MaterialGraph::CreateNode(graph_, NodeKind::MakeMaterialAttributes,  ImVec2(235.0f, 175.0f), "Moss Attrs");
        u32 blendId  = MaterialGraph::CreateNode(graph_, NodeKind::BlendMaterialAttributes, ImVec2(465.0f, 110.0f));
        u32 breakId  = MaterialGraph::CreateNode(graph_, NodeKind::BreakMaterialAttributes, ImVec2(675.0f, 100.0f));

        if (auto* n = graph_.FindNode(stoneCol)) n->vecVal   = Vec4(0.42f, 0.44f, 0.48f, 1.0f);
        if (auto* n = graph_.FindNode(mossCol))  n->vecVal   = Vec4(0.18f, 0.45f, 0.16f, 1.0f);
        if (auto* n = graph_.FindNode(noiseId))  n->vecVal.x = 3.0f;

        MaterialGraph::ConnectNodes(graph_, stoneCol, 0, makeA, 0);
        MaterialGraph::ConnectNodes(graph_, mossCol,  0, makeB, 0);
        MaterialGraph::ConnectNodes(graph_, makeA,    0, blendId, 0);
        MaterialGraph::ConnectNodes(graph_, makeB,    0, blendId, 1);
        MaterialGraph::ConnectNodes(graph_, noiseId,  0, blendId, 2);
        MaterialGraph::ConnectNodes(graph_, blendId,  0, breakId, 0);
        MaterialGraph::ConnectNodes(graph_, breakId,  0, graph_.outputNodeId, 0);
        MaterialGraph::ConnectNodes(graph_, breakId,  1, graph_.outputNodeId, 1);
        MaterialGraph::ConnectNodes(graph_, breakId,  2, graph_.outputNodeId, 2);
        RebuildHlslPreview();
    }

    void BuildTexturedUvPreset() {
        PushUndo();
        graph_ = GraphData{};
        selectedNodes_.clear(); primarySelectedNode_ = 0;
        pan_ = ImVec2(25.0f, 20.0f); zoom_ = 0.95f;

        graph_.outputNodeId = MaterialGraph::CreateNode(graph_, NodeKind::PbrOutput, ImVec2(620.0f, 40.0f));
        u32 uvId    = MaterialGraph::CreateNode(graph_, NodeKind::TexCoord,                 ImVec2( 30.0f, 130.0f), "TexCoord (UV)");
        u32 texId   = MaterialGraph::CreateNode(graph_, NodeKind::TextureSampleParameter2D, ImVec2(265.0f,  55.0f), "Albedo Texture");
        u32 roughId = MaterialGraph::CreateNode(graph_, NodeKind::ScalarParameter,          ImVec2(265.0f, 255.0f), "Roughness");
        u32 metId   = MaterialGraph::CreateNode(graph_, NodeKind::ScalarParameter,          ImVec2(265.0f, 370.0f), "Metallic");

        if (auto* n = graph_.FindNode(uvId))    { n->vecVal = Vec4(2.0f, 2.0f, 0.0f, 0.0f); n->uvRotation = 0.0f; }
        if (auto* n = graph_.FindNode(roughId)) { n->vecVal.x = 0.45f; n->paramName = "Roughness"; }
        if (auto* n = graph_.FindNode(metId))   { n->vecVal.x = 0.05f; n->paramName = "Metallic"; }
        if (auto* n = graph_.FindNode(texId))   { n->paramName = "AlbedoTex"; }

        MaterialGraph::ConnectNodes(graph_, uvId,    0, texId,               0); // TexCoord -> TextureSampleParam2D.UVs
        MaterialGraph::ConnectNodes(graph_, texId,   0, graph_.outputNodeId, 0); // RGB -> Base Color
        MaterialGraph::ConnectNodes(graph_, texId,   5, graph_.outputNodeId, 5); // Tex -> Albedo Map
        MaterialGraph::ConnectNodes(graph_, metId,   0, graph_.outputNodeId, 1);
        MaterialGraph::ConnectNodes(graph_, roughId, 0, graph_.outputNodeId, 2);
        MaterialGraph::ConnectNodes(graph_, uvId,    0, graph_.outputNodeId, 13); // TexCoord -> PBR Output.UV
        SelectSingleNode(uvId);
        RebuildHlslPreview();
    }

    static void CopyEvaluatedFields(MaterialComponent& dst, const MaterialComponent& evaluated) noexcept {
        dst.albedo                   = evaluated.albedo;
        dst.metallic                 = evaluated.metallic;
        dst.roughness                = evaluated.roughness;
        dst.emissive                 = evaluated.emissive;
        dst.emissiveIntensity        = evaluated.emissiveIntensity;
        dst.lobeModel                = evaluated.lobeModel;
        dst.sheenColor               = evaluated.sheenColor;
        dst.secondaryRoughness       = evaluated.secondaryRoughness;
        dst.clearcoatWeight          = evaluated.clearcoatWeight;
        dst.clearcoatF0              = evaluated.clearcoatF0;
        dst.anisotropy               = evaluated.anisotropy;
        dst.anisotropyAngle          = evaluated.anisotropyAngle;
        dst.porosity                 = evaluated.porosity;
        dst.albedoMapPath            = evaluated.albedoMapPath;
        dst.normalMapPath            = evaluated.normalMapPath;
        dst.metallicRoughnessMapPath = evaluated.metallicRoughnessMapPath;
        dst.uvTiling                 = evaluated.uvTiling;
        dst.uvOffset                 = evaluated.uvOffset;
        dst.uvRotationDeg            = evaluated.uvRotationDeg;
        dst.specular                 = evaluated.specular;
        dst.ambientOcclusion         = evaluated.ambientOcclusion;
        dst.opacityMaskClip          = evaluated.opacityMaskClip;
        dst.opacity                  = evaluated.opacity;
        dst.ior                      = evaluated.ior;
        dst.blendMode                = evaluated.blendMode;
        dst.shadingModel             = evaluated.shadingModel;
        dst.twoSided                 = evaluated.twoSided;
        dst.colorHueShift            = evaluated.colorHueShift;
        dst.colorSaturation          = evaluated.colorSaturation;
        dst.colorBrightness          = evaluated.colorBrightness;
        dst.colorContrast            = evaluated.colorContrast;
        dst.colorGamma               = evaluated.colorGamma;
        dst.colorTemperature         = evaluated.colorTemperature;
        dst.colorTint                = evaluated.colorTint;
        dst.colorInvert              = evaluated.colorInvert;
    }

    void ApplyGraphToBoundTarget(bool logResult) {
        auto* reg = EditorContext::GetRegistry();
        if (!reg) return;
        const f32 timeSec = static_cast<f32>(ImGui::GetTime());
        const MaterialComponent evaluated = MaterialGraph::GraphCompiler::EvaluateMaterial(graph_, timeSec);

        if (activeDocIdx_ < docs_.size()) {
            auto& doc = docs_[activeDocIdx_];
            if (!doc.assetPath.empty()) {
                MaterialComponent synced = evaluated;
                synced.materialAssetPath = doc.assetPath;
                u32 count = Assets::MaterialAssetManager::SyncMaterialAcrossRegistry(reg, doc.assetPath, synced);
                if (logResult) ConsolePanel::LogInfo("Material '" + doc.displayName + "' sincronizado en " + std::to_string(count) + " entidad(es).");
                return;
            }
            if (doc.boundEntity != entt::null && reg->valid(doc.boundEntity)) {
                auto& mat = reg->get_or_emplace<MaterialComponent>(doc.boundEntity);
                CopyEvaluatedFields(mat, evaluated);
                mat.editorGraphJson = MaterialGraph::SerializeGraphToJson(graph_).dump();
                if (logResult) ConsolePanel::LogInfo("Material Graph aplicado a '" + doc.displayName + "'.");
                return;
            }
        }
        ApplyGraphToSelected(logResult);
    }

    void ApplyGraphToSelected(bool logResult) {
        auto* reg = EditorContext::GetRegistry();
        const auto& sel = EditorContext::GetSelectedEntities();
        if (!reg || sel.empty()) {
            if (logResult) ConsolePanel::LogWarning("Selecciona al menos una entidad para aplicar el Material Graph.");
            return;
        }
        const f32 timeSec = static_cast<f32>(ImGui::GetTime());
        const MaterialComponent evaluated = MaterialGraph::GraphCompiler::EvaluateMaterial(graph_, timeSec);
        const std::string graphDump = MaterialGraph::SerializeGraphToJson(graph_).dump();
        for (auto e : sel) {
            if (!reg->valid(e)) continue;
            auto& mat = reg->get_or_emplace<MaterialComponent>(e);
            const std::string existingAsset = mat.materialAssetPath;
            CopyEvaluatedFields(mat, evaluated);
            if (existingAsset.empty()) {
                mat.editorGraphJson = graphDump;
            } else {
                Assets::MaterialAssetManager::SyncMaterialAcrossRegistry(reg, existingAsset, mat);
            }
        }
        if (logResult) ConsolePanel::LogInfo("Material Graph aplicado a " + std::to_string(sel.size()) + " entidad(es).");
    }

    void RebuildHlslPreview() { lastGeneratedHlsl_ = MaterialGraph::GraphCompiler::GenerateHLSL(graph_); }

    void HotReloadGpuPso() {
        RebuildHlslPreview();
        std::string logMsg;
        if (MaterialGraph::MaterialPsoCache::Get().CompileAndHotReload(lastGeneratedHlsl_, logMsg)) ConsolePanel::LogInfo(logMsg);
        else ConsolePanel::LogError(logMsg);
    }

    void DrawAddNodeMenuContents(ImVec2 spawnPos) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(195.0f);
        ImGui::InputTextWithHint("##NodeSearch", "Buscar nodo...", nodeSearchBuf_, sizeof(nodeSearchBuf_));
        ImGui::Separator();

        auto matches = [&](const char* name) {
            if (nodeSearchBuf_[0] == '\0') return true;
            return ToLower(name).find(ToLower(nodeSearchBuf_)) != std::string::npos;
        };
        auto item = [&](const char* label, NodeKind k) {
            if (matches(label) && ImGui::MenuItem(label)) {
                PushUndo();
                u32 id = MaterialGraph::CreateNode(graph_, k, spawnPos);
                SelectSingleNode(id);
                if (showHlslPreview_) RebuildHlslPreview();
            }
        };

        if (nodeSearchBuf_[0] != '\0') {
            item("Constant (1)", NodeKind::Constant);
            item("Constant2Vector (2)", NodeKind::Constant2Vector);
            item("Constant3Vector (3)", NodeKind::Constant3Vector);
            item("Constant4Vector (4)", NodeKind::Constant4Vector);
            item("Time", NodeKind::Time);
            item("ScalarParameter (S)", NodeKind::ScalarParameter);
            item("VectorParameter (V)", NodeKind::VectorParameter);
            item("TextureSample (T)", NodeKind::TextureSample);
            item("Noise (3D)", NodeKind::Noise);
            item("TexCoord (U)", NodeKind::TexCoord);
            item("Panner (P)", NodeKind::Panner);
            item("Rotator", NodeKind::Rotator);
            item("Add (A)", NodeKind::Add);
            item("Subtract", NodeKind::Subtract);
            item("Multiply (M)", NodeKind::Multiply);
            item("Divide (D)", NodeKind::Divide);
            item("Lerp (L)", NodeKind::Lerp);
            item("OneMinus (O)", NodeKind::OneMinus);
            item("Power (E)", NodeKind::Power);
            item("Fresnel", NodeKind::Fresnel);
            item("Desaturation", NodeKind::Desaturation);
            item("HueShift", NodeKind::HueShift);
            item("HSV Adjust (Hue/Sat/Val)", NodeKind::HSVAdjust);
            item("Brightness / Contrast", NodeKind::BrightnessContrast);
            item("CheapContrast", NodeKind::CheapContrast);
            item("Color Balance (Temp/Tint/Gamma)", NodeKind::ColorBalance);
            item("Levels", NodeKind::Levels);
            item("Invert Color", NodeKind::InvertColor);
            item("MakeMaterialAttributes", NodeKind::MakeMaterialAttributes);
            item("BreakMaterialAttributes", NodeKind::BreakMaterialAttributes);
            item("BlendMaterialAttributes", NodeKind::BlendMaterialAttributes);
            item("Comment / Group (C)", NodeKind::Comment);
            return;
        }

        if (ImGui::BeginMenu("1. Constants")) {
            item("Constant (1+Click)", NodeKind::Constant);
            item("Constant2Vector (2+Click)", NodeKind::Constant2Vector);
            item("Constant3Vector (3+Click)", NodeKind::Constant3Vector);
            item("Constant4Vector (4+Click)", NodeKind::Constant4Vector);
            item("Time", NodeKind::Time);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("2. Parameters")) {
            item("ScalarParameter (S+Click)", NodeKind::ScalarParameter);
            item("VectorParameter (V+Click)", NodeKind::VectorParameter);
            item("TextureSampleParameter2D", NodeKind::TextureSampleParameter2D);
            item("StaticBoolParameter", NodeKind::StaticBoolParameter);
            item("StaticSwitchParameter", NodeKind::StaticSwitchParameter);
            item("CollectionParameter", NodeKind::CollectionParameter);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("3. Textures & Scene")) {
            item("TextureSample (T+Click)", NodeKind::TextureSample);
            item("TextureObject", NodeKind::TextureObject);
            item("Noise (3D Procedural)", NodeKind::Noise);
            item("SceneTexture", NodeKind::SceneTexture);
            item("SceneDepth", NodeKind::SceneDepth);
            item("PixelDepth", NodeKind::PixelDepth);
            item("DepthFade", NodeKind::DepthFade);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("4. Math")) {
            item("Add (A+Click)", NodeKind::Add);
            item("Subtract", NodeKind::Subtract);
            item("Multiply (M+Click)", NodeKind::Multiply);
            item("Divide (D+Click)", NodeKind::Divide);
            item("Lerp (L+Click)", NodeKind::Lerp);
            item("OneMinus (O+Click)", NodeKind::OneMinus);
            item("Power (E+Click)", NodeKind::Power);
            item("Clamp", NodeKind::Clamp);
            item("Saturate", NodeKind::Saturate);
            item("Abs", NodeKind::Abs);
            item("Floor", NodeKind::Floor);
            item("Ceil", NodeKind::Ceil);
            item("Frac", NodeKind::Frac);
            item("Min", NodeKind::Min);
            item("Max", NodeKind::Max);
            item("Sine", NodeKind::Sine);
            item("Cosine", NodeKind::Cosine);
            item("DotProduct", NodeKind::DotProduct);
            item("CrossProduct", NodeKind::CrossProduct);
            item("Normalize", NodeKind::Normalize);
            item("Fresnel", NodeKind::Fresnel);
            item("Desaturation", NodeKind::Desaturation);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("5. Coordinates & Normals")) {
            item("TexCoord (U+Click)", NodeKind::TexCoord);
            item("Panner (P+Click)", NodeKind::Panner);
            item("Rotator", NodeKind::Rotator);
            item("WorldPosition", NodeKind::WorldPosition);
            item("ObjectPosition", NodeKind::ObjectPosition);
            item("ScreenPosition", NodeKind::ScreenPosition);
            item("VertexNormalWS", NodeKind::VertexNormalWS);
            item("PixelNormalWS", NodeKind::PixelNormalWS);
            item("CameraVectorWS", NodeKind::CameraVectorWS);
            item("ReflectionVectorWS", NodeKind::ReflectionVectorWS);
            item("TransformVector", NodeKind::TransformVector);
            item("FlattenNormal", NodeKind::FlattenNormal);
            item("BlendAngleCorrectedNormals", NodeKind::BlendAngleCorrectedNormals);
            item("DeriveNormalZ", NodeKind::DeriveNormalZ);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("6. Utility & Attributes")) {
            item("If (Compare)", NodeKind::If);
            item("ComponentMask", NodeKind::ComponentMask);
            item("AppendVector", NodeKind::AppendVector);
            item("MakeMaterialAttributes", NodeKind::MakeMaterialAttributes);
            item("BreakMaterialAttributes", NodeKind::BreakMaterialAttributes);
            item("BlendMaterialAttributes", NodeKind::BlendMaterialAttributes);
            item("MaterialFunctionCall", NodeKind::MaterialFunctionCall);
            item("QualitySwitch", NodeKind::QualitySwitch);
            item("FeatureLevelSwitch", NodeKind::FeatureLevelSwitch);
            item("Custom HLSL", NodeKind::Custom);
            item("Reroute", NodeKind::Reroute);
            item("Comment / Group (C+Click)", NodeKind::Comment);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("7. Color Correction")) {
            item("Desaturation", NodeKind::Desaturation);
            item("HueShift", NodeKind::HueShift);
            item("HSV Adjust (Hue / Sat / Val)", NodeKind::HSVAdjust);
            item("Brightness / Contrast / EV", NodeKind::BrightnessContrast);
            item("CheapContrast (Strata)", NodeKind::CheapContrast);
            item("Color Balance (Temp / Tint / Gamma)", NodeKind::ColorBalance);
            item("Levels (Black / White / Gamma)", NodeKind::Levels);
            item("Invert Color", NodeKind::InvertColor);
            ImGui::EndMenu();
        }
    }

    void DrawToolbar() {
        if (ImGui::Button("+ Add")) { nodeSearchBuf_[0] = '\0'; ImGui::OpenPopup("MatAddNodePopup"); }
        if (ImGui::BeginPopup("MatAddNodePopup")) { DrawAddNodeMenuContents(ImVec2(140.0f, 100.0f)); ImGui::EndPopup(); }

        ImGui::SameLine();
        ImGui::BeginDisabled(undoStack_.empty());
        if (ImGui::Button("Undo")) PerformUndo();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(redoStack_.empty());
        if (ImGui::Button("Redo")) PerformRedo();
        ImGui::EndDisabled();

        ImGui::SameLine();
        if (ImGui::Button("Apply")) { ApplyGraphToBoundTarget(true); RebuildHlslPreview(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Aplicar al material vinculado de esta pestaÃ±a");
        ImGui::SameLine();
        if (ImGui::Button("Apply Sel")) { ApplyGraphToSelected(true); RebuildHlslPreview(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Aplicar a las entidades seleccionadas en el Viewport");
        ImGui::SameLine();
        ImGui::Checkbox("Live Sync", &liveSyncToSelected_);
        ImGui::SameLine();
        if (ImGui::Button("Hot-Reload GPU")) HotReloadGpuPso();
        ImGui::SameLine();
        bool psoEn = MaterialGraph::MaterialPsoCache::Get().GetEnabled();
        if (ImGui::Checkbox("Live PSO", &psoEn)) MaterialGraph::MaterialPsoCache::Get().SetEnabled(psoEn);

        ImGui::SameLine();
        if (ImGui::Button("Load")) {
            std::string path = OpenSmatDialog();
            if (!path.empty()) OpenAssetDocument(path);
        }
        ImGui::SameLine();
        if (ImGui::Button("Save")) {
            std::string path = (activeDocIdx_ < docs_.size()) ? docs_[activeDocIdx_].assetPath : std::string{};
            if (path.empty()) path = SaveSmatDialog();
            if (!path.empty()) {
                MaterialComponent mat = MaterialGraph::GraphCompiler::EvaluateMaterial(graph_, static_cast<f32>(ImGui::GetTime()));
                mat.materialAssetPath = path;
                if (MaterialGraph::SaveMaterialWithGraph(path, mat, graph_)) {
                    if (activeDocIdx_ < docs_.size()) {
                        auto& doc = docs_[activeDocIdx_];
                        doc.assetPath   = path;
                        doc.docKey      = "asset:" + ToLower(std::filesystem::path(path).lexically_normal().string());
                        doc.displayName = std::filesystem::path(path).filename().string();
                        doc.dirty       = false;
                        if (doc.boundEntity != entt::null) {
                            if (auto* reg = EditorContext::GetRegistry(); reg && reg->valid(doc.boundEntity)) {
                                auto& emat = reg->get_or_emplace<MaterialComponent>(doc.boundEntity);
                                CopyEvaluatedFields(emat, mat);
                                emat.materialAssetPath = path;
                                emat.editorGraphJson.clear();
                            }
                            doc.boundEntity = entt::null;
                        }
                        if (auto* reg = EditorContext::GetRegistry()) {
                            Assets::MaterialAssetManager::SyncMaterialAcrossRegistry(reg, path, mat);
                        }
                    }
                    ConsolePanel::LogInfo("Material guardado: " + std::filesystem::path(path).filename().string());
                }
            }
        }
        ImGui::SameLine();
        ImGui::Checkbox("HLSL", &showHlslPreview_);
        ImGui::SameLine();
        if (ImGui::Button("Presets")) ImGui::OpenPopup("MatPresetsPopup");
        if (ImGui::BeginPopup("MatPresetsPopup")) {
            if (ImGui::MenuItem("Default PBR"))                   BuildDefaultGraph();
            if (ImGui::MenuItem("Textured PBR + TexCoord (UV)"))  BuildTexturedUvPreset();
            if (ImGui::MenuItem("Attributes Blend (Moss+Stone)")) BuildAttributesBlendPreset();
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%.0f%%", zoom_ * 100.0f);
    }

    // Helper: Slider + Typed InputFloat side-by-side (edit by dragging slider OR typing exact number)
    static bool DrawSliderAndInput(const char* label, f32* val, f32 vMin, f32 vMax, const char* fmt = "%.3f") {
        bool changed = false;
        ImGui::PushID(label);
        ImGui::TextUnformatted(label);
        const f32 availW = ImGui::GetContentRegionAvail().x;
        const f32 inputW = std::min(72.0f, availW * 0.34f);
        const f32 slideW = std::max(40.0f, availW - inputW - 6.0f);
        ImGui::SetNextItemWidth(slideW);
        if (StrataUI::SliderFloat("##sld", val, vMin, vMax, fmt)) changed = true;
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::SetNextItemWidth(inputW);
        if (ImGui::InputFloat("##inp", val, 0.0f, 0.0f, fmt)) changed = true;
        ImGui::PopID();
        return changed;
    }

    bool DrawMaterialDetailsUI() {
        bool edited = false;
        auto& d = graph_.details;

        ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.65f, 1.0f), "Material Details (Strata)");
        const char* domains[]  = { "Surface", "Post Process", "Deferred Decal", "User Interface" };
        const char* blends[]   = { "Opaque", "Masked", "Translucent", "Additive" };
        const char* shadings[] = { "Default Lit (GGX)", "Unlit", "Clear Coat", "Cloth / Sheen", "Anisotropic", "Stylized Anime (CEDEC NPR)" };

        edited |= ImGui::Combo("Domain",  &d.domain,       domains,  4);
        if (ImGui::Combo("Blend", &d.blendMode, blends, 4)) {
            if (d.blendMode == 2 && d.opacity >= 0.99f) d.opacity = 0.22f;
            edited = true;
        }
        edited |= ImGui::Combo("Shading", &d.shadingModel, shadings, 6);
        edited |= ImGui::Checkbox("Two Sided", &d.twoSided);
        ImGui::SameLine();
        edited |= ImGui::Checkbox("Cast Shadow", &d.castShadow);
        if (d.blendMode == 1) {
            edited |= DrawSliderAndInput("Opacity Mask Clip", &d.opacityMaskClipValue, 0.0f, 1.0f);
        } else if (d.blendMode == 2 || d.blendMode == 3) {
            edited |= DrawSliderAndInput("Opacity", &d.opacity, 0.0f, 1.0f);
            if (d.blendMode == 2) {
                edited |= DrawSliderAndInput("IOR (Glass)", &d.ior, 1.0f, 2.4f);
            }
        }

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.40f, 0.88f, 0.78f, 1.0f), "UV Mapping (Slider + Escrito)");
        if (graph_.FindInputLink(graph_.outputNodeId, 13)) {
            ImGui::TextDisabled("(Controlado por nodo TexCoord conectado)");
        }
        edited |= ImGui::Checkbox("Lock U/V Tiling", &d.uvLockUniform);
        const f32 prevU = d.uvTiling.x;
        if (DrawSliderAndInput("U Tiling", &d.uvTiling.x, 0.05f, 32.0f, "%.2f")) {
            if (d.uvLockUniform && std::abs(d.uvTiling.x - prevU) > 1e-6f) d.uvTiling.y = d.uvTiling.x;
            edited = true;
        }
        const f32 prevV = d.uvTiling.y;
        if (DrawSliderAndInput("V Tiling", &d.uvTiling.y, 0.05f, 32.0f, "%.2f")) {
            if (d.uvLockUniform && std::abs(d.uvTiling.y - prevV) > 1e-6f) d.uvTiling.x = d.uvTiling.y;
            edited = true;
        }
        edited |= DrawSliderAndInput("U Offset", &d.uvOffset.x, -4.0f, 4.0f, "%.3f");
        edited |= DrawSliderAndInput("V Offset", &d.uvOffset.y, -4.0f, 4.0f, "%.3f");
        edited |= DrawSliderAndInput("UV Rotation (deg)", &d.uvRotationDeg, -180.0f, 180.0f, "%.1f");
        if (ImGui::SmallButton("Reset UV")) {
            d.uvTiling = Vec2(1.0f, 1.0f);
            d.uvOffset = Vec2(0.0f, 0.0f);
            d.uvRotationDeg = 0.0f;
            edited = true;
        }

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.45f, 1.0f), "PBR Surface");
        edited |= DrawSliderAndInput("Specular",          &d.specular,         0.0f, 1.0f);
        edited |= DrawSliderAndInput("Ambient Occlusion", &d.ambientOcclusion, 0.0f, 1.0f);
        edited |= DrawSliderAndInput("Porosity",          &d.porosity,         0.0f, 1.0f);
        if (d.shadingModel == 2) {
            edited |= DrawSliderAndInput("Clear Coat",       &d.clearCoatWeight,    0.0f, 1.0f);
            edited |= DrawSliderAndInput("Clear Coat Rough", &d.clearCoatRoughness, 0.02f, 1.0f);
            edited |= DrawSliderAndInput("Clear Coat F0",    &d.clearCoatF0,        0.01f, 0.25f);
        } else if (d.shadingModel == 3) {
            edited |= ImGui::ColorEdit3("Sheen Color", &d.sheenColor.x);
            edited |= DrawSliderAndInput("Sheen Roughness", &d.clearCoatRoughness, 0.05f, 1.0f);
        } else if (d.shadingModel == 4) {
            edited |= DrawSliderAndInput("Anisotropy", &d.anisotropy, -0.95f, 0.95f);
            edited |= DrawSliderAndInput("Aniso Angle (rad)", &d.anisotropyAngle, -3.1416f, 3.1416f);
        }
        return edited;
    }

    void DrawPropertiesPanel() {
        ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.35f, 1.0f), "Details / Node Properties");
        if (selectedNodes_.size() > 1) {
            ImGui::Text("Seleccionados: %zu", selectedNodes_.size());
            if (ImGui::SmallButton("Group (Ctrl+G)")) { std::strncpy(groupNameBuf_, "Custom Group", sizeof(groupNameBuf_) - 1); openGroupPopup_ = true; }
            ImGui::SameLine();
            if (ImGui::SmallButton("Delete")) DeleteSelectedNodes();
        }

        MatNode* n = graph_.FindNode(primarySelectedNode_);
        if (!n || n->kind == NodeKind::PbrOutput) {
            if (DrawMaterialDetailsUI() && showHlslPreview_) RebuildHlslPreview();
            return;
        }

        bool edited = false;
        char titleBuf[128] = {};
        std::strncpy(titleBuf, n->title.c_str(), sizeof(titleBuf) - 1);
        if (ImGui::InputText("Name", titleBuf, sizeof(titleBuf))) { n->title = titleBuf; edited = true; }

        const bool isParamNode = (n->kind == NodeKind::ScalarParameter || n->kind == NodeKind::VectorParameter ||
                                  n->kind == NodeKind::TextureSampleParameter2D || n->kind == NodeKind::StaticBoolParameter ||
                                  n->kind == NodeKind::StaticSwitchParameter);
        if (isParamNode) {
            char pNameBuf[128] = {};
            std::strncpy(pNameBuf, n->paramName.c_str(), sizeof(pNameBuf) - 1);
            if (ImGui::InputText("Param Name", pNameBuf, sizeof(pNameBuf))) { n->paramName = pNameBuf; edited = true; }
            char pGrpBuf[128] = {};
            std::strncpy(pGrpBuf, n->paramGroup.c_str(), sizeof(pGrpBuf) - 1);
            if (ImGui::InputText("Group", pGrpBuf, sizeof(pGrpBuf))) { n->paramGroup = pGrpBuf; edited = true; }
        }

        if (n->kind == NodeKind::Constant || n->kind == NodeKind::ScalarParameter) {
            const f32 sMin = (n->clampMax > n->clampMin) ? n->clampMin : 0.0f;
            const f32 sMax = (n->clampMax > n->clampMin) ? n->clampMax : 1.0f;
            edited |= DrawSliderAndInput("Value", &n->vecVal.x, sMin, sMax, "%.3f");
            edited |= StrataUI::DragFloat("Slider Min", &n->clampMin, 0.05f, -1000.0f, 1000.0f, "%.2f");
            edited |= StrataUI::DragFloat("Slider Max", &n->clampMax, 0.05f, -1000.0f, 1000.0f, "%.2f");
        } else if (n->kind == NodeKind::TexCoord) {
            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.40f, 0.88f, 0.78f, 1.0f), "TextureCoordinate (Strata)");
            edited |= StrataUI::SliderInt("Coordinate Index", &n->coordIndex, 0, 3);
            edited |= ImGui::Checkbox("Lock U/V Tiling", &n->lockUniformUV);
            const f32 prevU = n->vecVal.x;
            if (DrawSliderAndInput("U Tiling", &n->vecVal.x, 0.05f, 32.0f, "%.2f")) {
                if (n->lockUniformUV && std::abs(n->vecVal.x - prevU) > 1e-6f) n->vecVal.y = n->vecVal.x;
                edited = true;
            }
            const f32 prevV = n->vecVal.y;
            if (DrawSliderAndInput("V Tiling", &n->vecVal.y, 0.05f, 32.0f, "%.2f")) {
                if (n->lockUniformUV && std::abs(n->vecVal.y - prevV) > 1e-6f) n->vecVal.x = n->vecVal.y;
                edited = true;
            }
            edited |= DrawSliderAndInput("U Offset", &n->vecVal.z, -4.0f, 4.0f, "%.3f");
            edited |= DrawSliderAndInput("V Offset", &n->vecVal.w, -4.0f, 4.0f, "%.3f");
            edited |= DrawSliderAndInput("Rotation (deg)", &n->uvRotation, -180.0f, 180.0f, "%.1f");
            edited |= ImGui::Checkbox("UnMirror U", &n->unMirrorU);
            ImGui::SameLine();
            edited |= ImGui::Checkbox("UnMirror V", &n->unMirrorV);
            if (ImGui::SmallButton("Reset UV")) {
                n->vecVal = Vec4(1.0f, 1.0f, 0.0f, 0.0f);
                n->uvRotation = 0.0f;
                n->unMirrorU = false;
                n->unMirrorV = false;
                edited = true;
            }
        } else if (n->kind == NodeKind::Constant2Vector) {
            edited |= DrawSliderAndInput("X / U", &n->vecVal.x, -10.0f, 10.0f, "%.3f");
            edited |= DrawSliderAndInput("Y / V", &n->vecVal.y, -10.0f, 10.0f, "%.3f");
        } else if (n->kind == NodeKind::Panner) {
            edited |= DrawSliderAndInput("Speed X", &n->vecVal.x, -5.0f, 5.0f, "%.3f");
            edited |= DrawSliderAndInput("Speed Y", &n->vecVal.y, -5.0f, 5.0f, "%.3f");
        } else if (n->kind == NodeKind::Rotator) {
            edited |= DrawSliderAndInput("Center X", &n->vecVal.x, 0.0f, 1.0f, "%.3f");
            edited |= DrawSliderAndInput("Center Y", &n->vecVal.y, 0.0f, 1.0f, "%.3f");
            edited |= DrawSliderAndInput("Speed",    &n->vecVal.z, -10.0f, 10.0f, "%.3f");
        } else if (n->kind == NodeKind::Constant3Vector) {
            edited |= ImGui::ColorEdit3("Color RGB", &n->vecVal.x);
        } else if (n->kind == NodeKind::Constant4Vector || n->kind == NodeKind::VectorParameter) {
            edited |= ImGui::ColorEdit4("Color RGBA", &n->vecVal.x);
        } else if (n->kind == NodeKind::TextureSampleParameter2D || n->kind == NodeKind::TextureObject || n->kind == NodeKind::TextureSample) {
            ImGui::TextWrapped("Tex: %s", n->texPath.empty() ? "<None>" : std::filesystem::path(n->texPath).filename().string().c_str());
            if (ImGui::Button("Browse...")) {
                std::string c = OpenTextureDialog();
                if (!c.empty()) { PushUndo(); n->texPath = c; edited = true; }
            }
            if (!n->texPath.empty()) {
                ImGui::SameLine();
                if (ImGui::Button("Clear")) { PushUndo(); n->texPath.clear(); edited = true; }
            }
            if (n->kind != NodeKind::TextureObject) {
                const char* samplerTypes[]   = { "Color (sRGB)", "Linear Color", "Normal", "Masks (ORM)", "Grayscale" };
                const char* samplerSources[] = { "From Texture (Wrap)", "Shared: Clamp", "Shared: Mirror" };
                const char* mipModes[]       = { "None (Auto)", "MipLevel", "MipBias" };
                edited |= ImGui::Combo("Sampler Type",   &n->samplerType,   samplerTypes,   5);
                edited |= ImGui::Combo("Sampler Source", &n->samplerSource, samplerSources, 3);
                edited |= ImGui::Combo("MipValueMode",   &n->mipValueMode,  mipModes,       3);
                if (n->mipValueMode > 0) {
                    edited |= DrawSliderAndInput("Mip Value", &n->mipValue, -4.0f, 12.0f, "%.2f");
                }
                if (!graph_.FindInputLink(n->id, 0)) {
                    if (ImGui::Button("+ Connect TexCoord (UV)")) {
                        PushUndo();
                        u32 uvId = MaterialGraph::CreateNode(graph_, NodeKind::TexCoord, ImVec2(n->pos.x - 235.0f, n->pos.y));
                        MaterialGraph::ConnectNodes(graph_, uvId, 0, n->id, 0);
                        SelectSingleNode(uvId);
                        edited = true;
                    }
                }
            }
        } else if (n->kind == NodeKind::Noise) {
            edited |= DrawSliderAndInput("Scale", &n->vecVal.x, 0.1f, 64.0f, "%.2f");
        } else if (n->kind == NodeKind::Clamp) {
            edited |= DrawSliderAndInput("Min", &n->clampMin, -10.0f, 10.0f, "%.3f");
            edited |= DrawSliderAndInput("Max", &n->clampMax, -10.0f, 10.0f, "%.3f");
        } else if (n->kind == NodeKind::Fresnel) {
            edited |= DrawSliderAndInput("ExponentIn",          &n->vecVal.x, 0.1f, 16.0f, "%.2f");
            edited |= DrawSliderAndInput("BaseReflectFraction", &n->vecVal.y, 0.0f,  1.0f, "%.3f");
        } else if (n->kind == NodeKind::DepthFade) {
            edited |= DrawSliderAndInput("Opacity",       &n->vecVal.x, 0.0f,  1.0f, "%.3f");
            edited |= DrawSliderAndInput("Fade Distance", &n->vecVal.y, 0.05f, 50.0f, "%.2f");
        } else if (n->kind == NodeKind::FlattenNormal) {
            edited |= DrawSliderAndInput("Flatness", &n->vecVal.x, 0.0f, 1.0f, "%.3f");
        } else if (n->kind == NodeKind::Desaturation) {
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.78f, 1.0f), "Color Correction");
            edited |= DrawSliderAndInput("Fraction", &n->vecVal.x, 0.0f, 1.0f, "%.3f");
            if (ImGui::SmallButton("Reset")) { n->vecVal.x = 0.0f; edited = true; }
        } else if (n->kind == NodeKind::HueShift) {
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.78f, 1.0f), "Color Correction (Strata HueShift)");
            edited |= DrawSliderAndInput("Hue Shift (-1..1)", &n->vecVal.x, -1.0f, 1.0f, "%.3f");
            if (ImGui::SmallButton("Reset")) { n->vecVal.x = 0.0f; edited = true; }
        } else if (n->kind == NodeKind::HSVAdjust) {
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.78f, 1.0f), "Color Correction (HSV)");
            edited |= DrawSliderAndInput("Hue (-0.5..0.5)", &n->vecVal.x, -0.5f, 0.5f, "%.3f");
            edited |= DrawSliderAndInput("Saturation",      &n->vecVal.y,  0.0f, 2.5f, "%.3f");
            edited |= DrawSliderAndInput("Value / Gain",    &n->vecVal.z,  0.0f, 3.0f, "%.3f");
            if (ImGui::SmallButton("Reset")) { n->vecVal = Vec4(0.0f, 1.0f, 1.0f, 1.0f); edited = true; }
        } else if (n->kind == NodeKind::BrightnessContrast) {
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.78f, 1.0f), "Color Correction (Brightness/Contrast)");
            edited |= DrawSliderAndInput("Brightness",    &n->vecVal.x, -1.0f, 1.0f, "%.3f");
            edited |= DrawSliderAndInput("Contrast",      &n->vecVal.y,  0.0f, 3.0f, "%.3f");
            edited |= DrawSliderAndInput("Exposure (EV)", &n->vecVal.z, -3.0f, 3.0f, "%.2f");
            if (ImGui::SmallButton("Reset")) { n->vecVal = Vec4(0.0f, 1.0f, 0.0f, 1.0f); edited = true; }
        } else if (n->kind == NodeKind::CheapContrast) {
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.78f, 1.0f), "Color Correction (Strata CheapContrast)");
            edited |= DrawSliderAndInput("Contrast", &n->vecVal.x, -0.5f, 2.0f, "%.3f");
            if (ImGui::SmallButton("Reset")) { n->vecVal.x = 0.0f; edited = true; }
        } else if (n->kind == NodeKind::ColorBalance) {
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.78f, 1.0f), "Color Correction (Color Balance)");
            edited |= DrawSliderAndInput("Temperature", &n->vecVal.x, -1.0f, 1.0f, "%.3f");
            edited |= DrawSliderAndInput("Tint",        &n->vecVal.y, -1.0f, 1.0f, "%.3f");
            edited |= DrawSliderAndInput("Gamma",       &n->vecVal.z,  0.2f, 3.0f, "%.3f");
            edited |= DrawSliderAndInput("Gain",        &n->vecVal.w,  0.0f, 3.0f, "%.3f");
            if (ImGui::SmallButton("Reset")) { n->vecVal = Vec4(0.0f, 0.0f, 1.0f, 1.0f); edited = true; }
        } else if (n->kind == NodeKind::Levels) {
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.78f, 1.0f), "Color Correction (Levels)");
            edited |= DrawSliderAndInput("Black Point (InMin)", &n->vecVal.x, 0.0f, 0.95f, "%.3f");
            edited |= DrawSliderAndInput("White Point (InMax)", &n->vecVal.y, 0.05f, 1.0f, "%.3f");
            edited |= DrawSliderAndInput("Midtones (Gamma)",    &n->vecVal.z, 0.2f, 3.0f,  "%.3f");
            if (ImGui::SmallButton("Reset")) { n->vecVal = Vec4(0.0f, 1.0f, 1.0f, 0.0f); edited = true; }
        } else if (n->kind == NodeKind::InvertColor) {
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.78f, 1.0f), "Color Correction (Invert)");
            edited |= DrawSliderAndInput("Factor", &n->vecVal.x, 0.0f, 1.0f, "%.3f");
            if (ImGui::SmallButton("Reset")) { n->vecVal.x = 1.0f; edited = true; }
        } else if (n->kind == NodeKind::ComponentMask) {
            bool r = (n->maskFlags & 1u) != 0, g = (n->maskFlags & 2u) != 0, b = (n->maskFlags & 4u) != 0, a = (n->maskFlags & 8u) != 0;
            if (ImGui::Checkbox("R", &r)) { n->maskFlags = (n->maskFlags & ~1u) | (r ? 1u : 0u); edited = true; }
            ImGui::SameLine();
            if (ImGui::Checkbox("G", &g)) { n->maskFlags = (n->maskFlags & ~2u) | (g ? 2u : 0u); edited = true; }
            ImGui::SameLine();
            if (ImGui::Checkbox("B", &b)) { n->maskFlags = (n->maskFlags & ~4u) | (b ? 4u : 0u); edited = true; }
            ImGui::SameLine();
            if (ImGui::Checkbox("A", &a)) { n->maskFlags = (n->maskFlags & ~8u) | (a ? 8u : 0u); edited = true; }
        } else if (n->kind == NodeKind::StaticBoolParameter || n->kind == NodeKind::StaticSwitchParameter) {
            edited |= ImGui::Checkbox("Default Value", &n->boolVal);
        } else if (n->kind == NodeKind::CollectionParameter) {
            const char* colParams[] = { "GlobalTint (RGBA)", "GlobalWetness", "GlobalWindSpeed", "GlobalEmission" };
            edited |= ImGui::Combo("Parameter", &n->modeIndex, colParams, 4);
        } else if (n->kind == NodeKind::MaterialFunctionCall) {
            const char* funcs[] = { "MF_EdgeWear", "MF_PulseGlow", "MF_TriplanarMask" };
            edited |= ImGui::Combo("Function", &n->modeIndex, funcs, 3);
        } else if (n->kind == NodeKind::Custom) {
            char codeBuf[512] = {};
            std::strncpy(codeBuf, n->customCode.c_str(), sizeof(codeBuf) - 1);
            if (ImGui::InputTextMultiline("HLSL Code", codeBuf, sizeof(codeBuf), ImVec2(-1.0f, 95.0f))) {
                n->customCode = codeBuf;
                edited = true;
            }
        } else if (n->kind == NodeKind::Comment) {
            edited |= DrawSliderAndInput("Width",  &n->size.x, 120.0f, 1200.0f, "%.0f");
            edited |= DrawSliderAndInput("Height", &n->size.y,  80.0f,  900.0f, "%.0f");
        }
        if (edited && showHlslPreview_) RebuildHlslPreview();
    }

    void DrawGroupPopup() {
        if (openGroupPopup_) { ImGui::OpenPopup("Create Node Group"); openGroupPopup_ = false; }
        if (ImGui::BeginPopupModal("Create Node Group", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            bool enterPressed = ImGui::InputText("Nombre del Grupo", groupNameBuf_, sizeof(groupNameBuf_), ImGuiInputTextFlags_EnterReturnsTrue);
            if (ImGui::Button("Crear Grupo", ImVec2(110, 0)) || enterPressed) { CreateGroupFromSelection(groupNameBuf_); ImGui::CloseCurrentPopup(); }
            ImGui::SameLine();
            if (ImGui::Button("Cancelar", ImVec2(100, 0))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    void DrawMinimap(ImDrawList* dl, ImVec2 origin, ImVec2 avail) const {
        if (graph_.nodes.empty() || avail.x < 260.0f || avail.y < 180.0f) return;
        const ImVec2 mmSize(150.0f, 100.0f);
        const ImVec2 mmMin(origin.x + avail.x - mmSize.x - 10.0f, origin.y + avail.y - mmSize.y - 10.0f);
        const ImVec2 mmMax(mmMin.x + mmSize.x, mmMin.y + mmSize.y);
        dl->AddRectFilled(mmMin, mmMax, IM_COL32(16, 18, 24, 200), 4.0f);
        dl->AddRect(mmMin, mmMax, IM_COL32(95, 105, 125, 190), 4.0f);

        ImVec2 bMin(1e9f, 1e9f), bMax(-1e9f, -1e9f);
        for (const auto& n : graph_.nodes) {
            bMin.x = std::min(bMin.x, n.pos.x); bMin.y = std::min(bMin.y, n.pos.y);
            bMax.x = std::max(bMax.x, n.pos.x + n.size.x); bMax.y = std::max(bMax.y, n.pos.y + n.size.y);
        }
        const f32 pad = 120.0f;
        bMin.x -= pad; bMin.y -= pad; bMax.x += pad; bMax.y += pad;
        const f32 sc = std::min((mmSize.x - 8.0f) / std::max(bMax.x - bMin.x, 1.0f), (mmSize.y - 8.0f) / std::max(bMax.y - bMin.y, 1.0f));
        auto toMM = [&](ImVec2 gp) { return ImVec2(mmMin.x + 4.0f + (gp.x - bMin.x) * sc, mmMin.y + 4.0f + (gp.y - bMin.y) * sc); };

        for (const auto& n : graph_.nodes) {
            dl->AddRectFilled(toMM(n.pos), toMM(ImVec2(n.pos.x + n.size.x, n.pos.y + n.size.y)),
                (n.kind == NodeKind::Comment) ? IM_COL32(90, 100, 120, 90) : MaterialGraph::HeaderColor(n.kind), 2.0f);
        }
        ImVec2 viewA = toMM(ScreenToGraph(origin, origin));
        ImVec2 viewB = toMM(ScreenToGraph(origin, ImVec2(origin.x + avail.x, origin.y + avail.y)));
        viewA.x = std::clamp(viewA.x, mmMin.x, mmMax.x); viewA.y = std::clamp(viewA.y, mmMin.y, mmMax.y);
        viewB.x = std::clamp(viewB.x, mmMin.x, mmMax.x); viewB.y = std::clamp(viewB.y, mmMin.y, mmMax.y);
        dl->AddRect(viewA, viewB, IM_COL32(255, 220, 110, 210), 1.0f);
    }

    void HandleShortcuts(ImVec2 origin) {
        if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) || ImGui::GetIO().WantTextInput) return;
        const bool ctrl = ImGui::GetIO().KeyCtrl;
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) { PerformUndo(); return; }
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) { PerformRedo(); return; }
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) { CopySelectedNodes(); return; }
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) { PasteClipboard(); return; }
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) { DuplicateSelectedNodes(); return; }
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) { DeleteSelectedNodes(); return; }
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_G, false) && !selectedNodes_.empty()) {
            std::strncpy(groupNameBuf_, "Custom Group", sizeof(groupNameBuf_) - 1);
            openGroupPopup_ = true;
            return;
        }
        if (ctrl || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;
        ImVec2 spawnPos = ScreenToGraph(origin, ImGui::GetMousePos());
        auto tryKey = [&](ImGuiKey key, NodeKind k) -> bool {
            if (ImGui::IsKeyDown(key)) { PushUndo(); u32 id = MaterialGraph::CreateNode(graph_, k, spawnPos); SelectSingleNode(id); if (showHlslPreview_) RebuildHlslPreview(); return true; }
            return false;
        };
        if (tryKey(ImGuiKey_1, NodeKind::Constant)) return;
        if (tryKey(ImGuiKey_2, NodeKind::Constant2Vector)) return;
        if (tryKey(ImGuiKey_3, NodeKind::Constant3Vector)) return;
        if (tryKey(ImGuiKey_4, NodeKind::Constant4Vector)) return;
        if (tryKey(ImGuiKey_S, NodeKind::ScalarParameter)) return;
        if (tryKey(ImGuiKey_V, NodeKind::VectorParameter)) return;
        if (tryKey(ImGuiKey_T, NodeKind::TextureSample)) return;
        if (tryKey(ImGuiKey_U, NodeKind::TexCoord)) return;
        if (tryKey(ImGuiKey_P, NodeKind::Panner)) return;
        if (tryKey(ImGuiKey_A, NodeKind::Add)) return;
        if (tryKey(ImGuiKey_M, NodeKind::Multiply)) return;
        if (tryKey(ImGuiKey_L, NodeKind::Lerp)) return;
        if (tryKey(ImGuiKey_C, NodeKind::Comment)) return;
    }

    void DrawCanvas() {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 avail  = ImGui::GetContentRegionAvail();
        lastCanvasOrigin_ = origin;

        dl->AddRectFilled(origin, ImVec2(origin.x + avail.x, origin.y + avail.y), IM_COL32(24, 26, 32, 255));
        const f32 gridStep = 32.0f * zoom_;
        for (f32 x = std::fmod(pan_.x, gridStep); x < avail.x; x += gridStep) dl->AddLine(ImVec2(origin.x + x, origin.y), ImVec2(origin.x + x, origin.y + avail.y), IM_COL32(40, 44, 52, 180));
        for (f32 y = std::fmod(pan_.y, gridStep); y < avail.y; y += gridStep) dl->AddLine(ImVec2(origin.x, origin.y + y), ImVec2(origin.x + avail.x, origin.y + y), IM_COL32(40, 44, 52, 180));

        if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0.0f) {
            const ImVec2 m = ImGui::GetMousePos();
            const ImVec2 before = ScreenToGraph(origin, m);
            zoom_ = std::clamp(zoom_ + ImGui::GetIO().MouseWheel * 0.1f, 0.4f, 2.0f);
            pan_.x = (m.x - origin.x) - before.x * zoom_;
            pan_.y = (m.y - origin.y) - before.y * zoom_;
        }
        if (ImGui::IsWindowHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
            ImVec2 d = ImGui::GetIO().MouseDelta;
            pan_.x += d.x; pan_.y += d.y;
        }

        HandleShortcuts(origin);

        if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            contextSpawnPos_ = ScreenToGraph(origin, ImGui::GetMousePos());
            nodeSearchBuf_[0] = '\0';
            ImGui::OpenPopup("CanvasContextMenu");
        }
        if (ImGui::BeginPopup("CanvasContextMenu")) { DrawAddNodeMenuContents(contextSpawnPos_); ImGui::EndPopup(); }

        if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyAlt) {
            boxSelecting_ = true;
            boxStart_ = ImGui::GetMousePos();
            if (!ImGui::GetIO().KeyCtrl) { selectedNodes_.clear(); primarySelectedNode_ = 0; }
        }

        for (auto& n : graph_.nodes) {
            if (n.kind != NodeKind::Comment) continue;
            ImGui::PushID(static_cast<int>(n.id));
            const ImVec2 nMin = GraphToScreen(origin, n.pos);
            const ImVec2 nMax = GraphToScreen(origin, ImVec2(n.pos.x + n.size.x, n.pos.y + n.size.y));
            const bool isSel = selectedNodes_.count(n.id) != 0;
            dl->AddRectFilled(nMin, nMax, IM_COL32(55, 62, 74, 85), 6.0f);
            dl->AddRectFilled(nMin, ImVec2(nMax.x, nMin.y + 24.0f * zoom_), MaterialGraph::HeaderColor(n.kind), 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(nMin, nMax, isSel ? IM_COL32(255, 195, 70, 255) : IM_COL32(120, 130, 150, 160), 6.0f, 0, isSel ? 2.0f : 1.5f);
            dl->AddText(ImVec2(nMin.x + 8.0f, nMin.y + 4.0f), IM_COL32(240, 240, 245, 255), n.title.c_str());

            ImGui::SetCursorScreenPos(nMin);
            ImGui::InvisibleButton("##CommentDrag", ImVec2(std::max(10.0f, (nMax.x - nMin.x) - 22.0f), 24.0f * zoom_));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) { if (ImGui::GetIO().KeyCtrl) ToggleNodeSelection(n.id); else SelectSingleNode(n.id); }
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                ImVec2 d = ImGui::GetIO().MouseDelta; d.x /= zoom_; d.y /= zoom_;
                const ImVec2 oldMin = n.pos, oldMax(n.pos.x + n.size.x, n.pos.y + n.size.y);
                n.pos.x += d.x; n.pos.y += d.y;
                for (auto& child : graph_.nodes) {
                    if (child.id == n.id || child.kind == NodeKind::Comment) continue;
                    if (child.pos.x >= oldMin.x && child.pos.y >= oldMin.y && child.pos.x <= oldMax.x && child.pos.y <= oldMax.y) { child.pos.x += d.x; child.pos.y += d.y; }
                }
            }
            ImGui::PopID();
        }

        std::unordered_map<u64, ImVec2> inputPinPos, outputPinPos;
        auto pinKey = [](u32 nodeId, u32 pinIdx) -> u64 { return (static_cast<u64>(nodeId) << 32) | static_cast<u64>(pinIdx); };

        for (const auto& n : graph_.nodes) {
            if (n.kind == NodeKind::Comment) continue;
            const auto inPins  = MaterialGraph::GetInputPins(n.kind);
            const auto outPins = MaterialGraph::GetOutputPins(n.kind);
            for (u32 i = 0; i < inPins.size(); ++i)  inputPinPos[pinKey(n.id, i)]  = GraphToScreen(origin, ImVec2(n.pos.x, n.pos.y + 34.0f + static_cast<f32>(i) * 22.0f));
            for (u32 i = 0; i < outPins.size(); ++i) outputPinPos[pinKey(n.id, i)] = GraphToScreen(origin, ImVec2(n.pos.x + n.size.x, n.pos.y + 34.0f + static_cast<f32>(i) * 22.0f));
        }

        for (const auto& l : graph_.links) {
            auto itA = outputPinPos.find(pinKey(l.fromNode, l.fromPin));
            auto itB = inputPinPos.find(pinKey(l.toNode, l.toPin));
            if (itA == outputPinPos.end() || itB == inputPinPos.end()) continue;
            dl->AddBezierCubic(itA->second, ImVec2(itA->second.x + 55.0f * zoom_, itA->second.y),
                               ImVec2(itB->second.x - 55.0f * zoom_, itB->second.y), itB->second,
                               IM_COL32(235, 200, 110, 230), 2.5f * zoom_);
        }
        if (draggingLink_) {
            auto itA = outputPinPos.find(pinKey(dragFromNode_, dragFromPin_));
            if (itA != outputPinPos.end()) {
                ImVec2 p2 = ImGui::GetMousePos();
                dl->AddBezierCubic(itA->second, ImVec2(itA->second.x + 55.0f * zoom_, itA->second.y),
                                   ImVec2(p2.x - 55.0f * zoom_, p2.y), p2, IM_COL32(130, 220, 255, 255), 2.5f);
            }
        }

        bool graphEdited = false;
        const bool altHeld = ImGui::GetIO().KeyAlt;

        for (auto& n : graph_.nodes) {
            if (n.kind == NodeKind::Comment) continue;
            ImGui::PushID(static_cast<int>(n.id));
            const ImVec2 nMin = GraphToScreen(origin, n.pos);
            const ImVec2 nMax = GraphToScreen(origin, ImVec2(n.pos.x + n.size.x, n.pos.y + n.size.y));
            const bool isSel = selectedNodes_.count(n.id) != 0;

            dl->AddRectFilled(nMin, nMax, IM_COL32(36, 40, 48, 245), 6.0f);
            dl->AddRectFilled(nMin, ImVec2(nMax.x, nMin.y + 24.0f * zoom_), MaterialGraph::HeaderColor(n.kind), 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(nMin, nMax, isSel ? IM_COL32(255, 195, 70, 255) : IM_COL32(85, 92, 108, 220), 6.0f, 0, isSel ? 2.2f : 1.5f);
            dl->AddText(ImVec2(nMin.x + 8.0f, nMin.y + 4.0f), IM_COL32(245, 245, 250, 255), n.title.c_str());

            ImGui::SetCursorScreenPos(nMin);
            ImGui::InvisibleButton("##HeaderDrag", ImVec2(std::max(10.0f, (nMax.x - nMin.x) - 22.0f), 24.0f * zoom_));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                if (altHeld) {
                    PushUndo();
                    graph_.links.erase(std::remove_if(graph_.links.begin(), graph_.links.end(),
                        [&](const MatLink& l) { return l.fromNode == n.id || l.toNode == n.id; }), graph_.links.end());
                    graphEdited = true;
                } else if (ImGui::GetIO().KeyCtrl) ToggleNodeSelection(n.id);
                else if (!isSel) SelectSingleNode(n.id);
            }
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && !altHeld) {
                ImVec2 d = ImGui::GetIO().MouseDelta; d.x /= zoom_; d.y /= zoom_;
                for (u32 sid : selectedNodes_) { if (auto* sn = graph_.FindNode(sid)) { sn->pos.x += d.x; sn->pos.y += d.y; } }
            }

            const auto inPins = MaterialGraph::GetInputPins(n.kind);
            for (u32 i = 0; i < inPins.size(); ++i) {
                const ImVec2 p = inputPinPos[pinKey(n.id, i)];
                dl->AddCircleFilled(p, 5.5f * zoom_, MaterialGraph::PinColor(inPins[i].type));
                if (zoom_ >= 0.65f) dl->AddText(ImVec2(p.x + 9.0f, p.y - 7.0f), IM_COL32(215, 220, 230, 255), inPins[i].name);
                ImGui::SetCursorScreenPos(ImVec2(p.x - 8.0f, p.y - 8.0f));
                ImGui::PushID(static_cast<int>(100 + i));
                ImGui::InvisibleButton("##InPin", ImVec2(16.0f, 16.0f));
                if ((altHeld && ImGui::IsItemClicked(ImGuiMouseButton_Left)) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    PushUndo();
                    graph_.links.erase(std::remove_if(graph_.links.begin(), graph_.links.end(),
                        [&](const MatLink& l) { return l.toNode == n.id && l.toPin == i; }), graph_.links.end());
                    graphEdited = true;
                } else if (draggingLink_ && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                           ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                    PushUndo(); MaterialGraph::ConnectNodes(graph_, dragFromNode_, dragFromPin_, n.id, i); draggingLink_ = false; graphEdited = true;
                }
                ImGui::PopID();
            }

            const auto outPins = MaterialGraph::GetOutputPins(n.kind);
            for (u32 i = 0; i < outPins.size(); ++i) {
                const ImVec2 p = outputPinPos[pinKey(n.id, i)];
                dl->AddCircleFilled(p, 5.5f * zoom_, MaterialGraph::PinColor(outPins[i].type));
                if (zoom_ >= 0.65f) {
                    ImVec2 ts = ImGui::CalcTextSize(outPins[i].name);
                    dl->AddText(ImVec2(p.x - ts.x - 9.0f, p.y - 7.0f), IM_COL32(215, 220, 230, 255), outPins[i].name);
                }
                ImGui::SetCursorScreenPos(ImVec2(p.x - 8.0f, p.y - 8.0f));
                ImGui::PushID(static_cast<int>(200 + i));
                ImGui::InvisibleButton("##OutPin", ImVec2(16.0f, 16.0f));
                if (altHeld && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    PushUndo();
                    graph_.links.erase(std::remove_if(graph_.links.begin(), graph_.links.end(),
                        [&](const MatLink& l) { return l.fromNode == n.id && l.fromPin == i; }), graph_.links.end());
                    graphEdited = true;
                } else if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    draggingLink_ = true; dragFromNode_ = n.id; dragFromPin_ = i;
                }
                ImGui::PopID();
            }
            ImGui::PopID();
        }

        if (boxSelecting_) {
            ImVec2 cur = ImGui::GetMousePos();
            ImVec2 rMin(std::min(boxStart_.x, cur.x), std::min(boxStart_.y, cur.y));
            ImVec2 rMax(std::max(boxStart_.x, cur.x), std::max(boxStart_.y, cur.y));
            dl->AddRectFilled(rMin, rMax, IM_COL32(85, 165, 255, 45));
            dl->AddRect(rMin, rMax, IM_COL32(110, 190, 255, 210));
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                boxSelecting_ = false;
                for (const auto& n : graph_.nodes) {
                    ImVec2 a = GraphToScreen(origin, n.pos);
                    ImVec2 b = GraphToScreen(origin, ImVec2(n.pos.x + n.size.x, n.pos.y + n.size.y));
                    if (a.x <= rMax.x && b.x >= rMin.x && a.y <= rMax.y && b.y >= rMin.y) { selectedNodes_.insert(n.id); primarySelectedNode_ = n.id; }
                }
            }
        }

        if (draggingLink_ && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) draggingLink_ = false;
        DrawMinimap(dl, origin, avail);
        if (graphEdited && showHlslPreview_) RebuildHlslPreview();
    }

    GraphData               graph_;
    std::vector<GraphData>  undoStack_;
    std::vector<GraphData>  redoStack_;
    std::unordered_set<u32> selectedNodes_;
    u32                     primarySelectedNode_ = 0;

    ImVec2 pan_              = ImVec2(30.0f, 25.0f);
    f32    zoom_             = 1.0f;
    ImVec2 lastCanvasOrigin_ = ImVec2(0.0f, 0.0f);
    ImVec2 contextSpawnPos_  = ImVec2(120.0f, 100.0f);
    bool   boxSelecting_     = false;
    ImVec2 boxStart_         = ImVec2(0.0f, 0.0f);
    bool   draggingLink_     = false;
    u32    dragFromNode_     = 0;
    u32    dragFromPin_      = 0;

    bool   openGroupPopup_  = false;
    char   groupNameBuf_[96] = "Custom Group";
    char   nodeSearchBuf_[64] = {};
    bool   liveSyncToSelected_ = false;
    bool   showHlslPreview_    = false;
    u64    lastSyncHash_       = 0;
    std::string lastGeneratedHlsl_;

    std::vector<MatGraphDoc> docs_;
    size_t                   activeDocIdx_        = 0;
    int                      pendingSelectTabIdx_ = -1;
    u32                      scratchCounter_ = 1;
    std::vector<MatNode>     clipboardNodes_;
    std::vector<MatLink>     clipboardLinks_;
    u32                      pasteCount_     = 0;
};

} // namespace StrataEngine
