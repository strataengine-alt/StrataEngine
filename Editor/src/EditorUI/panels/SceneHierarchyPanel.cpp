#include "EditorUI/panels/SceneHierarchyPanel.hpp"
#include "Assets/MaterialAssetManager.hpp"
#include "Core/ECS.hpp"
#include "Editor/EditorContext.hpp"

#include <algorithm>
#include <cctype>
#include <imgui.h>
#include <string>
#include <vector>

namespace StrataEngine {

namespace {

bool ContainsCaseInsensitive(const std::string& haystack, const char* needle) {
    if (!needle || needle[0] == '\0') return true;
    std::string h = haystack;
    std::string n = needle;
    std::transform(h.begin(), h.end(), h.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return h.find(n) != std::string::npos;
}

void SetVisibilityRecursive(entt::registry* reg, entt::entity entity, bool visible) {
    if (!reg || !reg->valid(entity)) return;
    reg->get_or_emplace<TagComponent>(entity).visible = visible;
    if (auto* ch = reg->try_get<ChildrenComponent>(entity)) {
        for (auto c : ch->children) {
            SetVisibilityRecursive(reg, c, visible);
        }
    }
}

entt::entity g_lastClickedEntity = entt::null;
std::vector<entt::entity> g_visibleOrder;

void DrawEntityNode(entt::registry* reg, entt::entity entity, const char* filter) {
    if (!reg->valid(entity)) return;

    auto& tag = reg->get_or_emplace<TagComponent>(entity);
    if (!ContainsCaseInsensitive(tag.name, filter) && !ContainsCaseInsensitive(tag.tag, filter)) {
        return;
    }

    g_visibleOrder.push_back(entity);
    ImGui::PushID(static_cast<int>(entity));

    // Botones rápidos de Visibilidad [V]/[H] (propaga a hijos si es grupo) y Bloqueo [U]/[L]
    if (ImGui::SmallButton(tag.visible ? "V" : "H")) {
        EditorContext::PushUndoSnapshot();
        SetVisibilityRecursive(reg, entity, !tag.visible);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(tag.locked ? "L" : "U")) {
        EditorContext::PushUndoSnapshot();
        tag.locked = !tag.locked;
    }
    ImGui::SameLine();

    auto* childrenComp = reg->try_get<ChildrenComponent>(entity);
    const bool hasChildren = childrenComp && !childrenComp->children.empty();
    const bool isGroup     = (tag.tag == "Group") || hasChildren;

    std::string label = tag.name;
    if (isGroup) {
        const size_t childCount = childrenComp ? childrenComp->children.size() : 0;
        label = "[G] " + tag.name + " (" + std::to_string(childCount) + ")";
    }

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (!hasChildren) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (EditorContext::IsEntitySelected(entity)) flags |= ImGuiTreeNodeFlags_Selected;

    bool opened = ImGui::TreeNodeEx(label.c_str(), flags);

    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.KeyShift && g_lastClickedEntity != entt::null) {
            auto itA = std::find(g_visibleOrder.begin(), g_visibleOrder.end(), g_lastClickedEntity);
            auto itB = std::find(g_visibleOrder.begin(), g_visibleOrder.end(), entity);
            if (itA != g_visibleOrder.end() && itB != g_visibleOrder.end()) {
                if (itA > itB) std::swap(itA, itB);
                if (!io.KeyCtrl) EditorContext::ClearSelection();
                for (auto it = itA; it <= itB; ++it) {
                    if (!EditorContext::IsEntitySelected(*it)) {
                        EditorContext::ToggleEntitySelection(*it);
                    }
                }
            } else {
                EditorContext::SetSelectedEntity(entity);
            }
        } else if (io.KeyCtrl) {
            EditorContext::ToggleEntitySelection(entity);
            g_lastClickedEntity = entity;
        } else {
            EditorContext::SetSelectedEntity(entity);
            g_lastClickedEntity = entity;
        }
    }

    // Drag & Drop: arrastrar entidad o selección múltiple hacia un grupo
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
        ImGui::SetDragDropPayload("STRATA_ENTITY", &entity, sizeof(entt::entity));
        const size_t selCount = EditorContext::IsEntitySelected(entity) ? EditorContext::GetSelectedEntities().size() : 1;
        if (selCount > 1) {
            ImGui::Text("Mover %zu entidades...", selCount);
        } else {
            ImGui::Text("Mover: %s", tag.name.c_str());
        }
        ImGui::EndDragDropSource();
    }

    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ENTITY")) {
            entt::entity dragged = *static_cast<const entt::entity*>(payload->Data);
            EditorContext::PushUndoSnapshot();
            if (EditorContext::IsEntitySelected(dragged) && EditorContext::GetSelectedEntities().size() > 1) {
                auto selCopy = EditorContext::GetSelectedEntities();
                for (auto e : selCopy) {
                    if (e != entity) EditorContext::SetParent(e, entity);
                }
            } else if (dragged != entity) {
                EditorContext::SetParent(dragged, entity);
            }
        }
        if (const ImGuiPayload* assetPayload = ImGui::AcceptDragDropPayload("STRATA_ASSET_PATH")) {
            std::string dropped(static_cast<const char*>(assetPayload->Data));
            std::string low = dropped;
            for (auto& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (low.size() >= 10 && low.compare(low.size() - 10, 10, ".smat.json") == 0) {
                MaterialComponent loaded{};
                if (Assets::MaterialAssetManager::LoadMaterialFromFile(dropped, loaded)) {
                    if (loaded.albedoMapPath.empty() && loaded.normalMapPath.empty() && loaded.metallicRoughnessMapPath.empty()) {
                        Assets::MaterialAssetManager::AutoAssignTexturesFromFolder(loaded, dropped);
                    }
                    EditorContext::PushUndoSnapshot();
                    reg->get_or_emplace<MaterialComponent>(entity) = loaded;
                }
            }
        }
        ImGui::EndDragDropTarget();
    }

    if (ImGui::BeginPopupContextItem()) {
        if (EditorContext::GetSelectedEntities().size() > 1) {
            if (ImGui::MenuItem("Group Selected (Ctrl+G)")) {
                EditorContext::GroupSelectedEntities("Group");
            }
            ImGui::Separator();
        }
        if (ImGui::MenuItem("Create Child")) {
            EditorContext::CreateEntity("Child Entity", entity);
        }
        if (hasChildren) {
            const bool isEditingThis = (EditorContext::GetEditingGroup() == entity);
            if (ImGui::MenuItem(isEditingThis ? "Exit Group Editing" : "Edit Group (Select Parts)")) {
                if (isEditingThis) EditorContext::ExitEditingGroup();
                else EditorContext::SetEditingGroup(entity);
            }
            if (ImGui::MenuItem("Ungroup")) {
                EditorContext::UngroupEntity(entity);
            }
        }
        if (reg->all_of<ParentComponent>(entity)) {
            if (ImGui::MenuItem("Unparent")) {
                EditorContext::PushUndoSnapshot();
                EditorContext::SetParent(entity, entt::null);
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Duplicate")) {
            if (!EditorContext::IsEntitySelected(entity)) EditorContext::SetSelectedEntity(entity);
            EditorContext::DuplicateSelectedEntities();
        }
        if (ImGui::MenuItem("Delete")) {
            if (!EditorContext::IsEntitySelected(entity)) EditorContext::SetSelectedEntity(entity);
            EditorContext::DeleteSelectedEntities();
        }
        ImGui::EndPopup();
    }

    if (opened && hasChildren) {
        auto childrenCopy = childrenComp->children;
        for (auto child : childrenCopy) {
            DrawEntityNode(reg, child, filter);
        }
        ImGui::TreePop();
    }

    ImGui::PopID();
}

} // namespace

void SceneHierarchyPanel::Render() noexcept {
    if (ImGui::Begin("Scene Tree")) {
        if (ImGui::Button("+ Create")) {
            ImGui::OpenPopup("CreateEntityPopup");
        }
        if (ImGui::BeginPopup("CreateEntityPopup")) {
            if (ImGui::MenuItem("Group"))        EditorContext::CreateGroup("New Group");
            if (EditorContext::GetSelectedEntities().size() > 1) {
                if (ImGui::MenuItem("Group Selected")) EditorContext::GroupSelectedEntities("Group");
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Empty Entity")) EditorContext::CreateEntity("Empty Entity");
            if (ImGui::MenuItem("Cube"))         EditorContext::CreatePrimitive("Cube");
            if (ImGui::MenuItem("Plane"))        EditorContext::CreatePrimitive("Plane");
            if (ImGui::MenuItem("Physics Cube")) EditorContext::CreatePrimitive("Physics Cube");
            if (ImGui::MenuItem("Light"))        EditorContext::CreatePrimitive("Light");
            if (ImGui::MenuItem("Camera"))       EditorContext::CreatePrimitive("Camera");
            ImGui::EndPopup();
        }

        ImGui::SameLine();
        if (ImGui::Button("Import")) {
            EditorContext::ImportModelInteractive();
        }

        if (EditorContext::GetSelectedEntities().size() > 1) {
            ImGui::SameLine();
            if (ImGui::Button("Group")) {
                EditorContext::GroupSelectedEntities("Group");
            }
        }

        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##SearchHierarchy", "Buscar entidad...", searchBuffer_, sizeof(searchBuffer_));
        ImGui::Separator();

        g_visibleOrder.clear();
        if (auto* reg = EditorContext::GetRegistry()) {
            for (auto entity : reg->view<TransformComponent>()) {
                if (searchBuffer_[0] == '\0' && reg->all_of<ParentComponent>(entity)) {
                    continue; // Se dibuja debajo de su grupo/padre
                }
                DrawEntityNode(reg, entity, searchBuffer_);
            }
        }

        // Zona vacía al final para soltar entidades y sacarlas a la raíz (Unparent)
        ImVec2 avail = ImGui::GetContentRegionAvail();
        if (avail.y < 32.0f) avail.y = 32.0f;
        ImGui::InvisibleButton("##HierarchyDropRoot", ImVec2(std::max(avail.x, 1.0f), avail.y));
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("STRATA_ENTITY")) {
                entt::entity dragged = *static_cast<const entt::entity*>(payload->Data);
                EditorContext::PushUndoSnapshot();
                if (EditorContext::IsEntitySelected(dragged) && EditorContext::GetSelectedEntities().size() > 1) {
                    for (auto e : EditorContext::GetSelectedEntities()) {
                        EditorContext::SetParent(e, entt::null);
                    }
                } else {
                    EditorContext::SetParent(dragged, entt::null);
                }
            }
            ImGui::EndDragDropTarget();
        }
    }
    ImGui::End();
}

} // namespace StrataEngine
