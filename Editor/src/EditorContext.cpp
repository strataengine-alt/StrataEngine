#include "Editor/EditorContext.hpp"
#include "Editor/EditorHistory.hpp"
#include "Assets/AssetMeta.hpp"
#include "Assets/GltfImporter.hpp"
#include "Assets/MaterialAssetManager.hpp"
#include "Assets/AssetRegistry.hpp"
#include "Assets/SkeletalAnimPlayer.hpp"
#include "Core/InputContextStack.hpp"
#include "Core/Subsystems.hpp"
#include "Gameplay/AnimationRuntimeSystem.hpp"
#include "Procedural/StrataOceanSystem.hpp"
#include "Assets/StaticMeshCache.hpp"
#include "Assets/StrataPackager.hpp"
#include "Assets/StrataWebExporter.hpp"
#include "Core/ConstructAsset.hpp"
#include "Core/PathResolver.hpp"
#include "Gameplay/NodeCodeCompiler.hpp"
#include "EditorUI/core/PanelRegistry.hpp"
#include "EditorUI/core/ProjectManager.hpp"
#include "EditorUI/core/SceneFileDialog.hpp"
#include "EditorUI/core/SceneJsonCodec.hpp"
#include "EditorUI/panels/Anim3DGraphPanel.hpp"
#include "EditorUI/panels/AnimIKPanel.hpp"
#include "EditorUI/panels/GeoGraphPanel.hpp"
#include "EditorUI/panels/PluginsManagerPanel.hpp"
#include "EditorUI/panels/VfxStudioPanel.hpp"
#include "EditorUI/panels/AssetBrowserPanel.hpp"
#include "EditorUI/panels/AudioMixerPanel.hpp"
#include "EditorUI/panels/CineCameraPanel.hpp"
#include "EditorUI/panels/ConsolePanel.hpp"
#include "EditorUI/panels/InspectorPanel.hpp"
#include "Core/SpriteAsset.hpp"
#include "Gameplay/EnemyAISystem.hpp"
#include "Gameplay/GameplayFramework.hpp"
#include "Gameplay/S2DAnimRuntime.hpp"
#include "EditorUI/panels/AIGraphPanel.hpp"
#include "EditorUI/panels/MaterialGraphPanel.hpp"
#include "EditorUI/panels/S2DAnimEditorPanel.hpp"
#include "EditorUI/panels/SpriteEditorPanel.hpp"
#include "EditorUI/panels/UIEditorPanel.hpp"
#include "EditorUI/panels/NodeCodeGraphPanel.hpp"
#include "EditorUI/panels/OcclusionPanel.hpp"
#include "EditorUI/panels/OpenWorldPanel.hpp"
#include "EditorUI/panels/PostProcessPanel.hpp"
#include "EditorUI/panels/ProceduralPanel.hpp"
#include "EditorUI/panels/ProfilerPanel.hpp"
#include "EditorUI/panels/SceneHierarchyPanel.hpp"
#include "EditorUI/panels/StrataBakePanel.hpp"
#include "EditorUI/panels/StrataGraphPanel.hpp"
#include "EditorUI/panels/TimelinePanel.hpp"
#include "EditorUI/panels/ViewportPanel.hpp"
#include "EditorUI/panels/construct/ConstructEditorPanel.hpp"
#include "EditorUI/panels/construct/ConstructPreviewRenderer.hpp"
#include "EditorUI/panels/nodecode/NodeCodeTypes.hpp"
#include "EditorUI/panels/nodecode/NodeCodeVM.hpp"
#include "Physics/JoltPhysicsBackend.hpp"
#include "Renderer/SceneSettingsCodec.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <imgui.h>
#include <nlohmann/json.hpp>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace StrataEngine {

namespace {
std::string GetScenesDirectory() {
    return Core::PathResolver::GetScenesDir().generic_string();
}
std::string GetModelsDirectory() {
    return Core::PathResolver::GetModelsDir().make_preferred().string();
}
std::string GetRuntimeScenePath() {
    return (Core::PathResolver::GetScenesDir() / "runtime_launch.strata.json").generic_string();
}

struct EntityScriptInstance {
    std::string            loadedPath;
    LogicGraph::BpGraphData graph;
    LogicGraph::NodeCodeVM  vm;
    bool                   started = false;
};

std::unordered_map<std::string, std::string> BuildMergedOverrides(entt::registry* reg, entt::entity entity, const NodeCodeComponent& nc) {
    std::unordered_map<std::string, std::string> merged;

    // 1. Base defaults from ConstructAsset (.scon.json) if this entity is a Construct instance
    if (reg && reg->valid(entity)) {
        if (const auto* ci = reg->try_get<ConstructInstanceComponent>(entity); ci && !ci->constructPath.empty()) {
            ConstructAsset cAsset{};
            if (LoadConstructFromFile(ci->constructPath, cAsset)) {
                for (const auto& v : cAsset.variables) {
                    if (v.typeName == "Float") {
                        merged[v.name] = std::to_string(v.floatVal);
                    } else if (v.typeName == "Int") {
                        merged[v.name] = std::to_string(v.intVal);
                    } else if (v.typeName == "Bool") {
                        merged[v.name] = v.boolVal ? "true" : "false";
                    } else if (v.typeName == "Vector" || v.typeName == "Rotator") {
                        char buf[96];
                        std::snprintf(buf, sizeof(buf), "%.4f,%.4f,%.4f", v.vecVal.x, v.vecVal.y, v.vecVal.z);
                        merged[v.name] = buf;
                    } else {
                        merged[v.name] = v.strVal;
                    }
                }
            }
        }
    }

    // 2. Per-instance overrides from InspectorPanel win over defaults
    for (const auto& [k, v] : nc.varOverrides) {
        merged[k] = v;
    }
    return merged;
}

class NodeCodeRuntimeManager {
public:
    void Tick(entt::registry* reg, bool activeSession, bool paused, f32 dt) {
        if (!reg) return;

        if (!activeSession) {
            if (wasActive_) {
                for (auto& [entity, inst] : instances_) {
                    if (inst.started) inst.vm.TriggerEvent(inst.graph, LogicGraph::BpNodeKind::EventEndPlay, dt);
                }
                if (missionInstance_.started) {
                    missionInstance_.vm.TriggerEvent(missionInstance_.graph, LogicGraph::BpNodeKind::EventEndPlay, dt);
                }
                instances_.clear();
                missionInstance_ = EntityScriptInstance{};
                LogicGraph::SignalBus::Get().Clear();
                if (auto* phys = Physics::JoltPhysicsBackend::GetActive()) {
                    (void)phys->ConsumeContactEvents();
                }
                wasActive_ = false;
            }
            return;
        }

        wasActive_ = true;
        std::unordered_set<entt::entity> activeEntities;

        // 1. Object Graphs per entity
        for (auto [entity, nc] : reg->view<NodeCodeComponent>().each()) {
            if (!nc.enabled || nc.graphPath.empty()) continue;
            activeEntities.insert(entity);

            auto& inst = instances_[entity];
            if (inst.loadedPath != nc.graphPath) {
                inst.loadedPath = nc.graphPath;
                inst.started = false;
                inst.vm.Reset(false);
                inst.vm.boundEntity = entity;
                if (!LogicGraph::LoadLogicGraphFromFile(nc.graphPath, inst.graph)) {
                    inst.graph = LogicGraph::BpGraphData{};
                    continue;
                }
            }

            inst.vm.boundEntity = entity;
            if (!inst.started && nc.autoStart) {
                inst.started = true;
                inst.vm.SetVariableOverrides(BuildMergedOverrides(reg, entity, nc));
                inst.vm.TriggerEvent(inst.graph, LogicGraph::BpNodeKind::EventBeginPlay, dt);
            }

            if (!paused && inst.started) {
                inst.vm.UpdateTimers(dt);
                inst.vm.TickLatentActions(inst.graph, dt);
                inst.vm.TriggerEvent(inst.graph, LogicGraph::BpNodeKind::EventTick, dt);
            }
        }

        // 2. Mission Graph for current scene
        const std::string& missionPath = EditorDetail::CurrentMissionGraphPath();
        if (!missionPath.empty()) {
            if (missionInstance_.loadedPath != missionPath) {
                missionInstance_.loadedPath = missionPath;
                missionInstance_.started = false;
                missionInstance_.vm.Reset(false);
                missionInstance_.vm.boundEntity = entt::null;
                if (!LogicGraph::LoadLogicGraphFromFile(missionPath, missionInstance_.graph)) {
                    missionInstance_.graph = LogicGraph::BpGraphData{};
                }
            }
            if (!missionInstance_.started && !missionInstance_.graph.nodes.empty()) {
                missionInstance_.started = true;
                missionInstance_.vm.TriggerEvent(missionInstance_.graph, LogicGraph::BpNodeKind::EventBeginPlay, dt);
            }
            if (!paused && missionInstance_.started) {
                missionInstance_.vm.UpdateTimers(dt);
                missionInstance_.vm.TickLatentActions(missionInstance_.graph, dt);
                missionInstance_.vm.TriggerEvent(missionInstance_.graph, LogicGraph::BpNodeKind::EventTick, dt);
            }
        }

        // 3. Dispatch Jolt Physics events (Hit / BeginOverlap / EndOverlap)
        if (!paused) {
            if (auto* phys = Physics::JoltPhysicsBackend::GetActive()) {
                auto contacts = phys->ConsumeContactEvents();
                for (const auto& ev : contacts) {
                    LogicGraph::BpNodeKind kind = LogicGraph::BpNodeKind::EventHit;
                    if (ev.type == Physics::ContactEventType::BeginOverlap) {
                        kind = LogicGraph::BpNodeKind::EventActorBeginOverlap;
                    } else if (ev.type == Physics::ContactEventType::EndOverlap) {
                        kind = LogicGraph::BpNodeKind::EventActorEndOverlap;
                    }

                    if (auto itA = instances_.find(ev.entityA); itA != instances_.end() && itA->second.started) {
                        itA->second.vm.TriggerPhysicsEvent(itA->second.graph, kind, ev.entityB, ev.hitPosition, dt);
                    }
                    if (auto itB = instances_.find(ev.entityB); itB != instances_.end() && itB->second.started) {
                        itB->second.vm.TriggerPhysicsEvent(itB->second.graph, kind, ev.entityA, ev.hitPosition, dt);
                    }
                }
            }
        }

        // 4. Dispatch SignalBus (Object Graph <-> Mission Graph)
        if (!paused) {
            auto signals = LogicGraph::SignalBus::Get().ConsumeAll();
            for (const auto& sig : signals) {
                if (missionInstance_.started) {
                    missionInstance_.vm.TriggerSignal(missionInstance_.graph, sig, dt);
                }
                for (auto& [entity, inst] : instances_) {
                    if (inst.started) inst.vm.TriggerSignal(inst.graph, sig, dt);
                }
            }
        }

        for (auto it = instances_.begin(); it != instances_.end(); ) {
            if (!reg->valid(it->first) || activeEntities.find(it->first) == activeEntities.end()) {
                if (it->second.started) {
                    it->second.vm.TriggerEvent(it->second.graph, LogicGraph::BpNodeKind::EventEndPlay, dt);
                }
                it = instances_.erase(it);
            } else {
                ++it;
            }
        }
    }

    void Clear() {
        instances_.clear();
        missionInstance_ = EntityScriptInstance{};
        LogicGraph::SignalBus::Get().Clear();
        wasActive_ = false;
    }

private:
    std::unordered_map<entt::entity, EntityScriptInstance> instances_;
    EntityScriptInstance missionInstance_;
    bool wasActive_ = false;
};

bool IsDescendantOf(const entt::registry* reg, entt::entity candidate, entt::entity ancestor) noexcept {
    if (!reg || candidate == entt::null || ancestor == entt::null) return false;
    entt::entity cur = candidate;
    int guard = 0;
    while (guard++ < 64 && reg->valid(cur) && reg->all_of<ParentComponent>(cur)) {
        cur = reg->get<ParentComponent>(cur).parent;
        if (cur == ancestor) return true;
    }
    return false;
}

void CollectSubtree(const entt::registry* reg, entt::entity root, std::vector<entt::entity>& out, std::unordered_set<entt::entity>& visited) {
    if (!reg || !reg->valid(root) || !visited.insert(root).second) return;
    if (const auto* ch = reg->try_get<ChildrenComponent>(root)) {
        for (auto c : ch->children) {
            CollectSubtree(reg, c, out, visited);
        }
    }
    out.push_back(root);
}
} // namespace

struct EditorContext::Impl {
    struct HandlerEntry {
        SubscriptionId id = 0;
        EventCallback callback;
    };

    std::unique_ptr<SceneHierarchyPanel> sceneHierarchyPanel;
    std::unique_ptr<InspectorPanel>      inspectorPanel;
    std::unique_ptr<ViewportPanel>       viewportPanel;
    std::unique_ptr<AssetBrowserPanel>   assetBrowserPanel;
    std::unique_ptr<ConsolePanel>        consolePanel;
    std::unique_ptr<ProfilerPanel>       profilerPanel;
    std::unique_ptr<TimelinePanel>       timelinePanel;

    EditorDetail::PanelRegistry toolPanels;
    NodeCodeRuntimeManager      entityScriptRuntime;

    entt::registry* registry = nullptr;
    std::vector<entt::entity> selectedEntities;
    std::string currentScenePath;

    std::vector<std::string> undoStack;
    std::vector<std::string> redoStack;
    std::string playSnapshot;
    std::unordered_map<entt::entity, TransformComponent> playTransforms;
    SnapSettings snapSettings;
    RenderStats renderStats;

    bool isPlaying = false;
    bool isPaused  = false;
    bool stepFrameRequested   = false;
    bool stopRestoreRequested = false;
    bool resetSceneRequested  = false;

    SubscriptionId nextSubscriptionId = 1;
    std::unordered_map<EventType, std::vector<HandlerEntry>> eventHandlers;
};

std::unique_ptr<EditorContext::Impl> EditorContext::s_impl;
void* EditorContext::s_hwnd = nullptr;

void EditorContext::Initialize(void* hwnd) {
    s_impl = std::make_unique<Impl>();
    s_hwnd = hwnd;

    s_impl->sceneHierarchyPanel = std::make_unique<SceneHierarchyPanel>();
    s_impl->inspectorPanel      = std::make_unique<InspectorPanel>();
    s_impl->viewportPanel       = std::make_unique<ViewportPanel>();
    s_impl->assetBrowserPanel   = std::make_unique<AssetBrowserPanel>();
    s_impl->consolePanel        = std::make_unique<ConsolePanel>();
    s_impl->profilerPanel       = std::make_unique<ProfilerPanel>();
    s_impl->timelinePanel       = std::make_unique<TimelinePanel>();

    // Register Core Panels for global Minimize / Maximize / Close controls
    s_impl->toolPanels.RegisterCore("Viewport",         "Viewport",         []() { if (s_impl && s_impl->viewportPanel)       s_impl->viewportPanel->Render(); },       true);
    s_impl->toolPanels.RegisterCore("Scene Tree",       "Scene Tree",       []() { if (s_impl && s_impl->sceneHierarchyPanel) s_impl->sceneHierarchyPanel->Render(); }, true);
    s_impl->toolPanels.RegisterCore("Inspector",        "Inspector",        []() { if (s_impl && s_impl->inspectorPanel)      s_impl->inspectorPanel->Render(); },      true);
    s_impl->toolPanels.RegisterCore("Asset Explorer",   "Asset Explorer",   []() { if (s_impl && s_impl->assetBrowserPanel)   s_impl->assetBrowserPanel->Render(); },   true);
    s_impl->toolPanels.RegisterCore("Console",          "Console",          []() { if (s_impl && s_impl->consolePanel)        s_impl->consolePanel->Render(); },        true);
    s_impl->toolPanels.RegisterCore("Profiler & Stats", "Profiler & Stats", []() { if (s_impl && s_impl->profilerPanel)       s_impl->profilerPanel->Render(); },       true);
    s_impl->toolPanels.RegisterCore("Timeline",         "Timeline",         []() { if (s_impl && s_impl->timelinePanel)       s_impl->timelinePanel->Render(); },       true);

    // Register Tool Panels (Phase 1 Clean Level Editor: Asset Editors open on-demand!)
    s_impl->toolPanels.Register<ConstructEditorPanel>("Construct Editor", false);
    s_impl->toolPanels.Register<NodeCodeGraphPanel>("Logic Graph", false);
    s_impl->toolPanels.Register<StrataGraphPanel>("Script VM Debugger", false);
    s_impl->toolPanels.Register<MaterialGraphPanel>("Shader Graph", false);
    s_impl->toolPanels.Register<SpriteEditorPanel>("2D Sprite Studio", false);
    s_impl->toolPanels.Register<S2DAnimEditorPanel>("2D Anim Studio (S2D)", false);
    s_impl->toolPanels.Register<AIGraphPanel>("AI & NavMesh", false);
    s_impl->toolPanels.Register<UIEditorPanel>("UI & HUD Designer", false);
    s_impl->toolPanels.Register<Anim3DGraphPanel>("3D Anim Studio", false);
    s_impl->toolPanels.Register<AnimIKPanel>("3D Rig & IK", false);
    s_impl->toolPanels.Register<GeoGraphPanel>("Geo Graph", false);
    s_impl->toolPanels.Register<VfxStudioPanel>("StrataFX (VFX Studio)", false);
    s_impl->toolPanels.Register<PluginsManagerPanel>("Plugins Manager", false);
    s_impl->toolPanels.Register<ProceduralPanel>("Terrain & Scatter", false);
    s_impl->toolPanels.Register<PostProcessPanel>("Post-FX & Grading", false);
    s_impl->toolPanels.Register<AudioMixerPanel>("Audio Mixer", false);
    s_impl->toolPanels.Register<CineCameraPanel>("Camera Optics", false);
    s_impl->toolPanels.Register<OcclusionPanel>("Occlusion & Visibility", false);
    s_impl->toolPanels.Register<StrataBakePanel>("StrataBake (GI Baker)", false);
    s_impl->toolPanels.Register<OpenWorldPanel>("Sky & Streaming", true);

    // Phase 2: Index Content/ directory into GUID AssetRegistry at startup
    Assets::AssetRegistry::Get().ScanDirectory(Core::PathResolver::GetContentDir());
    // Phase 4: Initialize Enhanced Input Context Stack in Editor mode
    Core::InputContextStack::Get().ResetToDefaults();
}

void EditorContext::Shutdown() noexcept {
    Core::SubsystemManager::Get().ShutdownAll();
    Gameplay::AnimationRuntimeSystem::Get().ClearAll(s_impl ? s_impl->registry : nullptr);
    Assets::StaticMeshCache::Get().Clear();
    Construct::ConstructPreviewRenderer::Get().Shutdown();
    s_impl.reset();
    s_hwnd = nullptr;
}

void EditorContext::SetRegistry(entt::registry* registry) noexcept {
    if (s_impl) {
        s_impl->registry = registry;
        s_impl->selectedEntities.clear();
        s_impl->playTransforms.clear();
        s_impl->entityScriptRuntime.Clear();
    }
}

entt::registry* EditorContext::GetRegistry() noexcept {
    return s_impl ? s_impl->registry : nullptr;
}

void EditorContext::SetSelectedEntity(entt::entity entity) noexcept {
    if (!s_impl) return;
    s_impl->selectedEntities.clear();
    if (entity != entt::null) {
        s_impl->selectedEntities.push_back(entity);
    }
}

entt::entity EditorContext::GetSelectedEntity() noexcept {
    if (!s_impl || s_impl->selectedEntities.empty()) return entt::null;
    return s_impl->selectedEntities.back();
}

void EditorContext::ToggleEntitySelection(entt::entity entity) noexcept {
    if (!s_impl || entity == entt::null) return;
    auto& sel = s_impl->selectedEntities;
    auto it = std::find(sel.begin(), sel.end(), entity);
    if (it != sel.end()) {
        sel.erase(it);
    } else {
        sel.push_back(entity);
    }
}

bool EditorContext::IsEntitySelected(entt::entity entity) noexcept {
    if (!s_impl || entity == entt::null) return false;
    const auto& sel = s_impl->selectedEntities;
    return std::find(sel.begin(), sel.end(), entity) != sel.end();
}

void EditorContext::ClearSelection() noexcept {
    if (s_impl) s_impl->selectedEntities.clear();
}

void EditorContext::SelectAllEntities() noexcept {
    if (!s_impl || !s_impl->registry) return;
    s_impl->selectedEntities.clear();
    for (auto entity : s_impl->registry->view<TransformComponent>()) {
        s_impl->selectedEntities.push_back(entity);
    }
}

void EditorContext::InvertSelection() noexcept {
    if (!s_impl || !s_impl->registry) return;
    std::vector<entt::entity> next;
    for (auto entity : s_impl->registry->view<TransformComponent>()) {
        if (!IsEntitySelected(entity)) {
            next.push_back(entity);
        }
    }
    s_impl->selectedEntities = std::move(next);
}

const std::vector<entt::entity>& EditorContext::GetSelectedEntities() noexcept {
    static const std::vector<entt::entity> empty;
    return s_impl ? s_impl->selectedEntities : empty;
}

entt::entity EditorContext::CreateEntity(const std::string& name, entt::entity parent) {
    if (!s_impl || !s_impl->registry) return entt::null;
    PushUndoSnapshot();

    auto entity = s_impl->registry->create();
    auto& tag = s_impl->registry->emplace<TagComponent>(entity);
    tag.name = name;
    s_impl->registry->emplace<TransformComponent>(entity);

    if (parent != entt::null && s_impl->registry->valid(parent)) {
        SetParent(entity, parent);
    }

    SetSelectedEntity(entity);
    ConsolePanel::LogInfo("Entity created: " + name);
    return entity;
}

entt::entity EditorContext::CreateGroup(const std::string& name) {
    if (!s_impl || !s_impl->registry) return entt::null;
    PushUndoSnapshot();

    auto group = s_impl->registry->create();
    auto& tag = s_impl->registry->emplace<TagComponent>(group);
    tag.name = name.empty() ? "Group" : name;
    tag.tag  = "Group";
    s_impl->registry->emplace<TransformComponent>(group);
    s_impl->registry->emplace<ChildrenComponent>(group);

    SetSelectedEntity(group);
    ConsolePanel::LogInfo("Group created: " + tag.name);
    return group;
}

entt::entity EditorContext::GroupSelectedEntities(const std::string& name) {
    if (!s_impl || !s_impl->registry || s_impl->selectedEntities.empty()) return entt::null;
    auto* reg = s_impl->registry;

    std::vector<entt::entity> roots;
    for (auto e : s_impl->selectedEntities) {
        if (!reg->valid(e) || !reg->all_of<TransformComponent>(e)) continue;
        bool hasSelectedAncestor = false;
        for (auto other : s_impl->selectedEntities) {
            if (other != e && IsDescendantOf(reg, e, other)) {
                hasSelectedAncestor = true;
                break;
            }
        }
        if (!hasSelectedAncestor) roots.push_back(e);
    }
    if (roots.empty()) return entt::null;

    PushUndoSnapshot();

    Vec3 centroid = Vec3::Zero();
    for (auto e : roots) {
        Mat4 w = ComputeEntityWorldMatrix(*reg, e);
        centroid += Vec3(w.m[12], w.m[13], w.m[14]);
    }
    centroid = centroid * (1.0f / static_cast<f32>(roots.size()));

    auto group = reg->create();
    auto& tag = reg->emplace<TagComponent>(group);
    tag.name = name.empty() ? "Group" : name;
    tag.tag  = "Group";
    auto& gtr = reg->emplace<TransformComponent>(group);
    gtr.position = centroid;
    reg->emplace<ChildrenComponent>(group);

    for (auto e : roots) {
        if (!reg->all_of<ParentComponent>(e)) {
            auto& tr = reg->get<TransformComponent>(e);
            tr.position -= centroid;
            tr.shadowCacheDirty = true;
        }
        SetParent(e, group);
    }

    SetSelectedEntity(group);
    ConsolePanel::LogInfo("Grouped " + std::to_string(roots.size()) + " entity(ies) into '" + tag.name + "'.");
    return group;
}

static entt::entity s_editingGroup = entt::null;

entt::entity EditorContext::GetEditingGroup() noexcept {
    if (!s_impl || !s_impl->registry || s_editingGroup == entt::null || !s_impl->registry->valid(s_editingGroup)) {
        s_editingGroup = entt::null;
    }
    return s_editingGroup;
}

void EditorContext::SetEditingGroup(entt::entity group) noexcept {
    if (!s_impl || !s_impl->registry || group == entt::null || !s_impl->registry->valid(group)) {
        s_editingGroup = entt::null;
        return;
    }
    s_editingGroup = group;
}

void EditorContext::ExitEditingGroup() noexcept {
    s_editingGroup = entt::null;
}

entt::entity EditorContext::FindEnclosingGroup(entt::entity entity) noexcept {
    if (!s_impl || !s_impl->registry || entity == entt::null || !s_impl->registry->valid(entity)) return entt::null;
    auto* reg = s_impl->registry;
    entt::entity outermostGroup = entt::null;
    entt::entity cur = entity;
    for (int depth = 0; depth < 32 && cur != entt::null && reg->valid(cur); ++depth) {
        if (const auto* tag = reg->try_get<TagComponent>(cur); tag && tag->tag == "Group") {
            outermostGroup = cur;
        } else if (cur != entity && reg->all_of<ChildrenComponent>(cur) &&
                   !reg->all_of<MeshComponent>(cur) && !reg->all_of<LightComponent>(cur) && !reg->all_of<CameraComponent>(cur)) {
            outermostGroup = cur;
        }
        const auto* par = reg->try_get<ParentComponent>(cur);
        cur = par ? par->parent : entt::null;
    }
    return outermostGroup;
}

void EditorContext::UngroupEntity(entt::entity group) {
    if (!s_impl || !s_impl->registry || !s_impl->registry->valid(group)) return;
    auto* reg = s_impl->registry;
    auto* ch = reg->try_get<ChildrenComponent>(group);
    if (!ch || ch->children.empty()) return;

    PushUndoSnapshot();

    entt::entity grandParent = entt::null;
    if (auto* p = reg->try_get<ParentComponent>(group)) {
        grandParent = p->parent;
    }

    TransformComponent groupTr{};
    if (auto* tr = reg->try_get<TransformComponent>(group)) {
        groupTr = *tr;
    }

    auto childrenCopy = ch->children;
    s_impl->selectedEntities.clear();

    const Mat4 groupRot = Mat4::RotationEuler(groupTr.rotation);
    auto rotateVec = [&](const Vec3& v) noexcept -> Vec3 {
        return Vec3(
            groupRot.m[0] * v.x + groupRot.m[4] * v.y + groupRot.m[8]  * v.z,
            groupRot.m[1] * v.x + groupRot.m[5] * v.y + groupRot.m[9]  * v.z,
            groupRot.m[2] * v.x + groupRot.m[6] * v.y + groupRot.m[10] * v.z
        );
    };

    for (auto child : childrenCopy) {
        if (!reg->valid(child)) continue;
        if (auto* ctr = reg->try_get<TransformComponent>(child)) {
            const Vec3 scaledOffset(
                ctr->position.x * groupTr.scale.x,
                ctr->position.y * groupTr.scale.y,
                ctr->position.z * groupTr.scale.z
            );
            ctr->position = groupTr.position + rotateVec(scaledOffset);
            ctr->rotation += groupTr.rotation;
            ctr->scale = Vec3(
                ctr->scale.x * groupTr.scale.x,
                ctr->scale.y * groupTr.scale.y,
                ctr->scale.z * groupTr.scale.z
            );
            ctr->shadowCacheDirty = true;
        }
        SetParent(child, grandParent);
        s_impl->selectedEntities.push_back(child);
    }

    const bool isPureGroup =
        !reg->all_of<MeshComponent>(group) &&
        !reg->all_of<LightComponent>(group) &&
        !reg->all_of<CameraComponent>(group) &&
        !reg->all_of<AudioSourceComponent>(group) &&
        !reg->all_of<ParticleEmitterComponent>(group);

    if (isPureGroup) {
        SetParent(group, entt::null);
        reg->destroy(group);
    }
    ConsolePanel::LogInfo("Ungrouped " + std::to_string(childrenCopy.size()) + " entity(ies).");
}

entt::entity EditorContext::CreatePrimitive(const std::string& type) {
    auto entity = CreateEntity(type);
    if (entity == entt::null || !s_impl || !s_impl->registry) return entt::null;

    auto& tr = s_impl->registry->get<TransformComponent>(entity);
    if (type == "Cube") {
        tr.position = Vec3(0.0f, 1.0f, 0.0f);
        s_impl->registry->emplace<MaterialComponent>(entity);
    } else if (type == "Plane") {
        tr.position = Vec3(0.0f, 0.0f, 0.0f);
        tr.scale    = Vec3(8.0f, 0.1f, 8.0f);
        auto& mat = s_impl->registry->emplace<MaterialComponent>(entity);
        mat.albedo = Vec3(0.45f, 0.48f, 0.52f);
    } else if (type == "Physics Cube") {
        tr.position = Vec3(0.0f, 4.0f, 0.0f);
        auto& mat = s_impl->registry->emplace<MaterialComponent>(entity);
        mat.albedo = Vec3(0.28f, 0.65f, 0.95f);
        auto& rb = s_impl->registry->emplace<RigidBodyComponent>(entity);
        rb.mass = 1.0f;
        rb.restitution = 0.35f;
        auto& col = s_impl->registry->emplace<ColliderComponent>(entity);
        col.boxSize = Vec3(1.0f, 1.0f, 1.0f);
    } else if (type == "Light") {
        tr.position = Vec3(0.0f, 4.0f, 0.0f);
        tr.scale    = Vec3(0.25f, 0.25f, 0.25f);
        s_impl->registry->emplace<LightComponent>(entity);
    } else if (type == "Camera") {
        tr.position = Vec3(0.0f, 2.0f, 5.0f);
        tr.scale    = Vec3(0.3f, 0.3f, 0.5f);
        s_impl->registry->emplace<CameraComponent>(entity);
    } else if (type == "Audio Source") {
        tr.position = Vec3(0.0f, 1.0f, 0.0f);
        tr.scale    = Vec3(0.35f, 0.35f, 0.35f);
        auto& mat = s_impl->registry->emplace<MaterialComponent>(entity);
        mat.albedo = Vec3(0.20f, 0.85f, 0.45f);
        s_impl->registry->emplace<AudioSourceComponent>(entity);
    } else if (type == "Particle Emitter") {
        tr.position = Vec3(0.0f, 0.5f, 0.0f);
        tr.scale    = Vec3(0.25f, 0.25f, 0.25f);
        auto& mat = s_impl->registry->emplace<MaterialComponent>(entity);
        mat.albedo = Vec3(1.0f, 0.55f, 0.15f);
        mat.emissive = Vec3(1.0f, 0.55f, 0.15f);
        mat.emissiveIntensity = 0.6f;
        s_impl->registry->emplace<ParticleEmitterComponent>(entity);
    }
    return entity;
}

void EditorContext::DuplicateSelectedEntities() {
    if (!s_impl || !s_impl->registry || s_impl->selectedEntities.empty()) return;
    PushUndoSnapshot();

    auto* reg = s_impl->registry;
    auto toDuplicate = s_impl->selectedEntities;
    s_impl->selectedEntities.clear();

    for (auto src : toDuplicate) {
        if (!reg->valid(src)) continue;
        auto dst = reg->create();

        if (auto* t = reg->try_get<TagComponent>(src)) {
            auto copy = *t;
            copy.name += " (Copy)";
            reg->emplace<TagComponent>(dst, copy);
        }
        if (auto* tr = reg->try_get<TransformComponent>(src)) {
            auto copy = *tr;
            copy.position.x += 1.0f;
            copy.shadowCacheDirty = true;
            reg->emplace<TransformComponent>(dst, copy);
        }
        if (auto* mt = reg->try_get<MaterialComponent>(src))           reg->emplace<MaterialComponent>(dst, *mt);
        if (auto* mc = reg->try_get<MeshComponent>(src))               reg->emplace<MeshComponent>(dst, *mc);
        if (auto* rb = reg->try_get<RigidBodyComponent>(src))          reg->emplace<RigidBodyComponent>(dst, *rb);
        if (auto* cl = reg->try_get<ColliderComponent>(src))           reg->emplace<ColliderComponent>(dst, *cl);
        if (auto* lt = reg->try_get<LightComponent>(src))              reg->emplace<LightComponent>(dst, *lt);
        if (auto* cm = reg->try_get<CameraComponent>(src))             reg->emplace<CameraComponent>(dst, *cm);
        if (auto* au = reg->try_get<AudioSourceComponent>(src))        reg->emplace<AudioSourceComponent>(dst, *au);
        if (auto* nc = reg->try_get<NodeCodeComponent>(src))           reg->emplace<NodeCodeComponent>(dst, *nc);
        if (auto* ci = reg->try_get<ConstructInstanceComponent>(src))  reg->emplace<ConstructInstanceComponent>(dst, *ci);
        if (auto* pe = reg->try_get<ParticleEmitterComponent>(src)) {
            auto copy = *pe;
            copy.particles.clear();
            reg->emplace<ParticleEmitterComponent>(dst, std::move(copy));
        }
        if (auto* an = reg->try_get<AnimationComponent>(src))          reg->emplace<AnimationComponent>(dst, *an);

        s_impl->selectedEntities.push_back(dst);
    }
    ConsolePanel::LogInfo("Duplicated " + std::to_string(s_impl->selectedEntities.size()) + " entity(ies).");
}

void EditorContext::DeleteSelectedEntities() {
    if (!s_impl || !s_impl->registry || s_impl->selectedEntities.empty()) return;
    PushUndoSnapshot();

    auto* reg = s_impl->registry;
    std::vector<entt::entity> toDelete;
    std::unordered_set<entt::entity> visited;
    for (auto entity : s_impl->selectedEntities) {
        CollectSubtree(reg, entity, toDelete, visited);
    }

    size_t count = 0;
    for (auto entity : toDelete) {
        if (!reg->valid(entity)) continue;
        if (auto* tag = reg->try_get<TagComponent>(entity)) {
            if (tag->locked) continue;
        }
        SetParent(entity, entt::null);
        reg->destroy(entity);
        count++;
    }
    s_impl->selectedEntities.clear();
    if (count > 0) {
        ConsolePanel::LogInfo("Deleted " + std::to_string(count) + " entity(ies).");
    }
}

void EditorContext::SetParent(entt::entity child, entt::entity parent) {
    if (!s_impl || !s_impl->registry || !s_impl->registry->valid(child) || child == parent) return;
    auto* reg = s_impl->registry;

    if (parent != entt::null && IsDescendantOf(reg, parent, child)) {
        return;
    }

    if (auto* oldParentComp = reg->try_get<ParentComponent>(child)) {
        entt::entity oldParent = oldParentComp->parent;
        if (reg->valid(oldParent)) {
            if (auto* ch = reg->try_get<ChildrenComponent>(oldParent)) {
                auto& vec = ch->children;
                vec.erase(std::remove(vec.begin(), vec.end(), child), vec.end());
            }
        }
        reg->remove<ParentComponent>(child);
    }

    if (parent != entt::null && reg->valid(parent)) {
        reg->emplace_or_replace<ParentComponent>(child, ParentComponent{ parent });
        auto& ch = reg->get_or_emplace<ChildrenComponent>(parent);
        if (std::find(ch.children.begin(), ch.children.end(), child) == ch.children.end()) {
            ch.children.push_back(child);
        }
    }
}

bool EditorContext::SaveEntityAsPrefab(entt::entity entity, const std::string& path) {
    if (!s_impl || !s_impl->registry || !s_impl->registry->valid(entity)) return false;
    namespace fs = std::filesystem;
    fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path());

    std::ofstream out(path);
    if (!out.is_open()) {
        ConsolePanel::LogError("Failed to save prefab: " + path);
        return false;
    }
    out << EditorDetail::SerializeEntityToJson(s_impl->registry, entity).dump(2);
    ConsolePanel::LogInfo("Prefab saved: " + p.filename().string());
    return true;
}

entt::entity EditorContext::SpawnPrefab(const std::string& path) {
    if (!s_impl || !s_impl->registry) return entt::null;
    std::ifstream in(path);
    if (!in.is_open()) {
        ConsolePanel::LogError("Failed to open prefab: " + path);
        return entt::null;
    }
    try {
        nlohmann::json j;
        in >> j;
        PushUndoSnapshot();
        auto entity = EditorDetail::DeserializeEntityFromJson(s_impl->registry, j);
        SetSelectedEntity(entity);
        ConsolePanel::LogInfo("Prefab spawned: " + std::filesystem::path(path).filename().string());
        return entity;
    } catch (...) {
        ConsolePanel::LogError("Error parsing prefab JSON: " + path);
        return entt::null;
    }
}

entt::entity EditorContext::SpawnConstruct(const std::string& path) {
    if (!s_impl || !s_impl->registry) return entt::null;
    ConstructAsset asset{};
    if (!LoadConstructFromFile(path, asset)) {
        ConsolePanel::LogError("[Construct] Failed to load: " + path);
        return entt::null;
    }

    PushUndoSnapshot();
    auto* reg = s_impl->registry;
    auto root = reg->create();

    auto& tag = reg->emplace<TagComponent>(root);
    tag.name = asset.constructName.empty() ? std::filesystem::path(path).stem().string() : asset.constructName;
    tag.tag  = asset.tags.empty() ? "Construct" : asset.tags.front();

    auto& tr = reg->emplace<TransformComponent>(root);
    tr.position = Vec3(0.0f, 1.5f, 0.0f);
    tr.shadowCacheDirty = true;

    reg->emplace<ChildrenComponent>(root);
    reg->emplace<ConstructInstanceComponent>(root, ConstructInstanceComponent{ path });

    if (!asset.nodeCodeGraphPath.empty()) {
        auto& nc = reg->emplace<NodeCodeComponent>(root);
        nc.graphPath = asset.nodeCodeGraphPath;
        nc.enabled   = true;
        nc.autoStart = asset.lifecycle.autoStartNodeCode;
    }

    for (const auto& c : asset.components) {
        auto child = reg->create();
        auto& cTag = reg->emplace<TagComponent>(child);
        cTag.name = c.name;

        auto& cTr = reg->emplace<TransformComponent>(child);
        cTr.position = c.localPosition;
        cTr.rotation = Vec3(DegToRad(c.localRotation.x), DegToRad(c.localRotation.y), DegToRad(c.localRotation.z));
        cTr.scale    = c.localScale;
        cTr.shadowCacheDirty = true;

        if (c.type == ConstructComponentType::StaticMesh) {
            auto& mat = reg->emplace<MaterialComponent>(child);
            mat.albedo            = c.albedo;
            mat.metallic          = c.metallic;
            mat.roughness         = c.roughness;
            mat.materialAssetPath = c.materialPath;

            if (!c.meshPath.empty()) {
                Assets::ResolvedStaticMesh resolved{};
                if (Assets::StaticMeshCache::Get().Resolve(c.meshPath, resolved)) {
                    auto& mc = reg->emplace<MeshComponent>(child);
                    mc.mesh        = resolved.vertexBuffer;
                    mc.indexBuffer = resolved.indexBuffer;
                    mc.vertexCount = resolved.vertexCount;
                    mc.indexCount  = resolved.indexCount;
                    mc.boundsMin   = resolved.boundsMin;
                    mc.boundsMax   = resolved.boundsMax;
                    mc.hasBounds   = true;
                    mc.castShadow  = c.castShadow;
                    mc.sourcePath  = c.meshPath;
                    mc.meshIndex   = resolved.meshIndex;
                }
            }
        } else if (c.type == ConstructComponentType::Collider) {
            auto& col = reg->emplace<ColliderComponent>(child);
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
                auto& rb = reg->emplace<RigidBodyComponent>(child);
                rb.mass        = c.mass;
                rb.friction    = c.friction;
                rb.restitution = c.restitution;
                rb.isStatic    = c.isStatic;
                rb.isKinematic = c.isKinematic || !c.simulatePhysics;
            }
        } else if (IsConstructLightType(c.type)) {
            auto& l = reg->emplace<LightComponent>(child);
            if (c.type == ConstructComponentType::SpotLight)             l.type = LightComponent::Type::Spot;
            else if (c.type == ConstructComponentType::DirectionalLight) l.type = LightComponent::Type::Directional;
            else                                                         l.type = LightComponent::Type::Point;
            l.color      = c.lightColor;
            l.intensity  = c.lightIntensity;
            l.radius     = c.lightRadius;
            l.castShadow = c.lightCastShadow;
        } else if (c.type == ConstructComponentType::AudioSource) {
            auto& a = reg->emplace<AudioSourceComponent>(child);
            a.clipPath  = c.audioClipPath;
            a.volume    = c.audioVolume;
            a.loop      = c.audioLoop;
            a.spatial3D = c.audioSpatial;
        }

        SetParent(child, root);
    }

    SetSelectedEntity(root);
    ConsolePanel::LogInfo("[Construct] Spawned '" + tag.name + "' (" +
                          std::to_string(asset.components.size()) + " component(s)) from " +
                          std::filesystem::path(path).filename().string());
    return root;
}

entt::entity EditorContext::SpawnStaticMesh(const std::string& smeshPath) {
    if (!s_impl || !s_impl->registry || smeshPath.empty()) return entt::null;

    Assets::ResolvedStaticMesh resolved{};
    std::string err;
    if (!Assets::StaticMeshCache::Get().Resolve(smeshPath, resolved, &err)) {
        ConsolePanel::LogError("[StaticMesh] Failed to spawn '" + std::filesystem::path(smeshPath).filename().string() + "': " + err);
        return entt::null;
    }

    PushUndoSnapshot();
    auto* reg = s_impl->registry;
    auto entity = reg->create();

    auto& tag = reg->emplace<TagComponent>(entity);
    tag.name = resolved.name.empty() ? std::filesystem::path(smeshPath).stem().string() : resolved.name;

    auto& tr = reg->emplace<TransformComponent>(entity);
    tr.position = Vec3(0.0f, 1.0f, 0.0f);
    tr.shadowCacheDirty = true;

    auto& mc = reg->emplace<MeshComponent>(entity);
    mc.mesh        = resolved.vertexBuffer;
    mc.indexBuffer = resolved.indexBuffer;
    mc.vertexCount = resolved.vertexCount;
    mc.indexCount  = resolved.indexCount;
    mc.boundsMin   = resolved.boundsMin;
    mc.boundsMax   = resolved.boundsMax;
    mc.hasBounds   = true;
    mc.sourcePath  = smeshPath;
    mc.meshIndex   = resolved.meshIndex;

    MaterialComponent mat{};
    if (!resolved.defaultMaterialPath.empty()) {
        Assets::MaterialAssetManager::LoadMaterialFromFile(resolved.defaultMaterialPath, mat);
        mat.materialAssetPath = resolved.defaultMaterialPath;
    }
    reg->emplace<MaterialComponent>(entity, mat);

    SetSelectedEntity(entity);
    ConsolePanel::LogInfo("[StaticMesh] Spawned: " + tag.name);
    return entity;
}

bool EditorContext::ImportGltfAsStaticMeshes(const std::string& glbPath, const std::string& targetDir) {
    if (glbPath.empty()) return false;
    namespace fs = std::filesystem;

    std::string outDir = targetDir;
    if (outDir.empty()) {
        const std::string stem = fs::path(glbPath).stem().string();
        outDir = (Core::PathResolver::GetModelsDir() / (stem.empty() ? "ImportedModel" : stem)).string();
    }

    std::vector<std::string> created;
    std::string err;
    if (!Assets::StaticMeshCache::Get().DecomposeGltfToStaticMeshes(glbPath, outDir, created, &err)) {
        ConsolePanel::LogError("[StaticMesh] Decompose failed: " + err);
        return false;
    }

    ConsolePanel::LogInfo("[StaticMesh] Decomposed '" + fs::path(glbPath).filename().string() +
                          "' into " + std::to_string(created.size()) + " Static Mesh asset(s) in " + outDir);
    return true;
}

bool EditorContext::SpawnGltfModel(const std::string& path) {
    if (!s_impl || !s_impl->registry) return false;
    std::string errorMsg;
    const Assets::SceneAsset* sceneAsset = Assets::StaticMeshCache::Get().GetOrLoadScene(path, &errorMsg);
    if (!sceneAsset) {
        ConsolePanel::LogError("Failed to spawn model " + std::filesystem::path(path).filename().string() + " -> " + errorMsg);
        return false;
    }

    PushUndoSnapshot();

    auto* reg = s_impl->registry;
    const std::string fileStem = std::filesystem::path(path).stem().string();

    auto groupEntity = reg->create();
    auto& gtag = reg->emplace<TagComponent>(groupEntity);
    gtag.name = fileStem.empty() ? "Imported_Model" : fileStem;
    gtag.tag  = "Group";
    auto& gtr = reg->emplace<TransformComponent>(groupEntity);
    gtr.position = Vec3(0.0f, 1.0f, 0.0f);
    reg->emplace<ChildrenComponent>(groupEntity);

    u32 spawnedMeshes = 0;
    for (const auto& node : sceneAsset->nodes) {
        if (node.meshIndex < 0 || static_cast<size_t>(node.meshIndex) >= sceneAsset->meshes.size()) continue;
        const auto& meshAsset = sceneAsset->meshes[static_cast<size_t>(node.meshIndex)];
        if (!meshAsset.vertexBuffer.Valid() || !meshAsset.indexBuffer.Valid()) continue;

        auto entity = reg->create();
        auto& tag = reg->emplace<TagComponent>(entity);
        tag.name = node.name.empty() ? ("Mesh_" + std::to_string(spawnedMeshes)) : node.name;
        auto& tr = reg->emplace<TransformComponent>(entity);
        tr.position = Vec3(0.0f, 0.0f, 0.0f);
        auto& mat = reg->emplace<MaterialComponent>(entity);
        if (node.materialIndex >= 0 && static_cast<size_t>(node.materialIndex) < sceneAsset->materials.size()) {
            const auto& srcMat = sceneAsset->materials[static_cast<size_t>(node.materialIndex)];
            mat.albedo    = Vec3(srcMat.albedoColor.x, srcMat.albedoColor.y, srcMat.albedoColor.z);
            mat.metallic  = srcMat.metallic;
            mat.roughness = srcMat.roughness;
            mat.emissive  = Vec3(srcMat.emissiveColor.x, srcMat.emissiveColor.y, srcMat.emissiveColor.z);
            mat.albedoMapPath            = srcMat.albedoMap;
            mat.normalMapPath            = srcMat.normalMap;
            mat.metallicRoughnessMapPath = !srcMat.metallicMap.empty() ? srcMat.metallicMap : srcMat.roughnessMap;
        }

        auto& mc = reg->emplace<MeshComponent>(entity);
        mc.mesh        = meshAsset.vertexBuffer;
        mc.indexBuffer = meshAsset.indexBuffer;
        mc.vertexCount = meshAsset.vertexCount;
        mc.indexCount  = meshAsset.indexCount;
        mc.boundsMin   = meshAsset.bounds.min;
        mc.boundsMax   = meshAsset.bounds.max;
        mc.hasBounds   = true;
        mc.sourcePath  = path;
        mc.meshIndex   = node.meshIndex;
        mc.cpuVertices.reserve(meshAsset.vertices.size());
        mc.cpuUVs.reserve(meshAsset.vertices.size());
        for (const auto& vtx : meshAsset.vertices) {
            mc.cpuVertices.push_back(vtx.position);
            mc.cpuUVs.push_back(vtx.texCoord);
        }
        mc.cpuIndices  = meshAsset.indices;

        {
            std::string extLow = std::filesystem::path(path).extension().string();
            for (char& ch : extLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (extLow == ".fbx") {
                auto& sk = reg->emplace<SkeletalAnimationComponent>(entity);
                sk.animFilePath = path;
                sk.enabled      = true;
                sk.playing      = true;
                sk.loop         = true;
            }
        }

        SetParent(entity, groupEntity);
        spawnedMeshes++;
    }

    if (spawnedMeshes == 0) {
        reg->destroy(groupEntity);
        ConsolePanel::LogWarning("Model contained no valid meshes: " + std::filesystem::path(path).filename().string());
        return false;
    }

    SetSelectedEntity(groupEntity);
    ConsolePanel::LogInfo("Model imported into group '" + gtag.name + "' (" + std::to_string(spawnedMeshes) + " meshes).");
    return true;
}

bool EditorContext::ImportModelInteractive(const std::string& targetDir) {
    char fileBuf[MAX_PATH] = {};
    OPENFILENAMEA ofn{};
    ofn.lStructSize     = sizeof(OPENFILENAMEA);
    ofn.hwndOwner       = s_hwnd ? static_cast<HWND>(s_hwnd) : GetActiveWindow();
    ofn.lpstrFilter     =
        "3D Models (*.fbx;*.glb;*.gltf;*.vrm;*.obj)\0*.fbx;*.glb;*.gltf;*.vrm;*.obj\0"
        "All Supported Assets (*.fbx;*.glb;*.gltf;*.vrm;*.obj;*.hdr;*.png;*.jpg;*.jpeg;*.bmp;*.wav;*.ogg;*.mp3)\0*.fbx;*.glb;*.gltf;*.vrm;*.obj;*.hdr;*.png;*.jpg;*.jpeg;*.bmp;*.wav;*.ogg;*.mp3\0"
        "All Files (*.*)\0*.*\0";
    ofn.lpstrFile       = fileBuf;
    ofn.nMaxFile        = MAX_PATH;
    const std::string modelsDir = GetModelsDirectory();
    ofn.lpstrInitialDir = modelsDir.c_str();
    ofn.lpstrTitle      = "Import 3D Model / Asset into StrataEngine";
    ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetOpenFileNameA(&ofn)) return false;

    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path src(fileBuf);
    fs::path destDir = targetDir.empty() ? Core::PathResolver::GetModelsDir() : fs::path(targetDir);
    fs::create_directories(destDir, ec);
    fs::path dst = destDir / src.filename();

    if (fs::weakly_canonical(src, ec) != fs::weakly_canonical(dst, ec)) {
        fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            ConsolePanel::LogWarning("[Import] Could not copy into Content, importing from source: " + src.string());
            dst = src;
        }
    }

    std::string ext = dst.extension().string();
    for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

    if (ext == ".glb" || ext == ".gltf" || ext == ".vrm" || ext == ".obj" || ext == ".fbx") {
        Assets::AssetMeta::LoadOrCreate(dst, dst.filename().string());
        const fs::path outDir = dst.parent_path() / dst.stem();
        const bool decomposed = ImportGltfAsStaticMeshes(dst.string(), outDir.string());

        // Export materials (.smat.json) into <Model>/Materials/ so they appear in Asset Explorer
        if (const Assets::SceneAsset* scn = Assets::StaticMeshCache::Get().GetOrLoadScene(dst.string())) {
            if (!scn->materials.empty()) {
                const fs::path matDir = outDir / "Materials";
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

        const bool spawned = SpawnGltfModel(dst.string());
        return decomposed || spawned;
    }

    ConsolePanel::LogInfo("[Import] Copied asset to: " + dst.string());
    return true;
}

void EditorContext::PushUndoSnapshot() {
    if (!s_impl || !s_impl->registry) return;
    std::string snapshot = EditorDetail::SerializeRegistryToJson(s_impl->registry, false).dump();
    if (!s_impl->undoStack.empty() && s_impl->undoStack.back() == snapshot) return;

    s_impl->undoStack.push_back(std::move(snapshot));
    if (s_impl->undoStack.size() > 50) {
        s_impl->undoStack.erase(s_impl->undoStack.begin());
    }
    s_impl->redoStack.clear();
}

void EditorContext::Undo() {
    if (!CanUndo() || !s_impl->registry) return;
    s_impl->redoStack.push_back(EditorDetail::SerializeRegistryToJson(s_impl->registry, false).dump());
    std::string prev = std::move(s_impl->undoStack.back());
    s_impl->undoStack.pop_back();

    EditorDetail::DeserializeJsonToRegistry(s_impl->registry, nlohmann::json::parse(prev), false);
    RHI::TextureLoader::Get().EvictFailed();
    Sprites::UpdateSprite2DAnimations(s_impl->registry, 0.0f);
    s_impl->selectedEntities.clear();
    ConsolePanel::LogInfo("Undo applied.");
}

void EditorContext::Redo() {
    if (!CanRedo() || !s_impl->registry) return;
    s_impl->undoStack.push_back(EditorDetail::SerializeRegistryToJson(s_impl->registry, false).dump());
    std::string next = std::move(s_impl->redoStack.back());
    s_impl->redoStack.pop_back();

    EditorDetail::DeserializeJsonToRegistry(s_impl->registry, nlohmann::json::parse(next), false);
    RHI::TextureLoader::Get().EvictFailed();
    Sprites::UpdateSprite2DAnimations(s_impl->registry, 0.0f);
    s_impl->selectedEntities.clear();
    ConsolePanel::LogInfo("Redo applied.");
}

bool EditorContext::CanUndo() noexcept { return s_impl && !s_impl->undoStack.empty(); }
bool EditorContext::CanRedo() noexcept { return s_impl && !s_impl->redoStack.empty(); }

SnapSettings& EditorContext::GetSnapSettings() noexcept {
    static SnapSettings fallback;
    return s_impl ? s_impl->snapSettings : fallback;
}

f32 EditorContext::ApplySnap(f32 value, f32 step) noexcept {
    if (!s_impl || !s_impl->snapSettings.enabled || step <= 0.0001f) return value;
    return std::round(value / step) * step;
}

RenderStats& EditorContext::GetRenderStats() noexcept {
    static RenderStats fallback;
    return s_impl ? s_impl->renderStats : fallback;
}

bool EditorContext::SaveScene(const std::string& path) {
    if (!s_impl || !s_impl->registry || path.empty()) return false;
    namespace fs = std::filesystem;
    fs::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(path);
    if (!out.is_open()) {
        ConsolePanel::LogError("Failed to save scene: " + path);
        return false;
    }

    // 1. Entities + Core menu settings (PostProcess, CineCamera, Environment, Occlusion, AudioMixer)
    nlohmann::json root = EditorDetail::SerializeRegistryToJson(s_impl->registry, true);
    auto& settings = root["sceneSettings"];

    // 2. Renderer, OpenWorld Atmosphere, WorldPartition, StrataBake (+ companion .sbake) & GI/Light popups
    ViewportPanel* vp = s_impl->viewportPanel.get();
    Renderer::SerializeRendererSceneSettings(settings, vp ? &vp->GetSceneRenderer() : nullptr, path);

    // 3. Editor, Viewport, Camera, Gizmo, Snap, Culling, Play & Procedural PCG menu settings
    nlohmann::json ed = nlohmann::json::object();
    if (vp) {
        const auto& cam = vp->GetCamera();
        const auto& gz  = vp->GetGizmo();
        ed["viewport"] = {
            {"cameraPosition",   { cam.position.x, cam.position.y, cam.position.z }},
            {"cameraYaw",        cam.yaw},
            {"cameraPitch",      cam.pitch},
            {"cameraSpeed",      cam.speed},
            {"viewMode",         static_cast<u32>(vp->GetViewMode())},
            {"resPreset",        static_cast<u32>(vp->GetResolutionPreset())},
            {"customResWidth",   vp->GetCustomResWidth()},
            {"customResHeight",  vp->GetCustomResHeight()},
            {"screenPercentage", vp->GetScreenPercentage()},
            {"gizmoMode",        static_cast<u32>(gz.mode)},
            {"gizmoLocalSpace",  gz.localSpace}
        };
    }
    ed["snap"] = {
        {"enabled",       s_impl->snapSettings.enabled},
        {"moveStep",      s_impl->snapSettings.moveStep},
        {"rotateStepDeg", s_impl->snapSettings.rotateStepDeg},
        {"scaleStep",     s_impl->snapSettings.scaleStep}
    };
    ed["frustumCullingEnabled"] = s_impl->renderStats.frustumCullingEnabled;
    ed["runNodeCodeEvents"]     = LogicGraph::PlaySessionConfig::Get().runNodeCodeEvents;

    {
        const auto& tCfg = GetGlobalTerrainConfig();
        const auto& pCfg = GetGlobalPCGConfig();
        ed["procedural"] = {
            {"terrain", {
                {"gridResolution", tCfg.gridResolution},
                {"worldSize",      tCfg.worldSize},
                {"heightScale",    tCfg.heightScale},
                {"noiseFrequency", tCfg.noiseFrequency},
                {"seed",           tCfg.seed}
            }},
            {"pcg", {
                {"candidateSamples", pCfg.candidateSamples},
                {"minSpacing",       pCfg.minSpacing},
                {"minAltitude",      pCfg.minAltitude},
                {"maxAltitude",      pCfg.maxAltitude},
                {"maxSlopeDeg",      pCfg.maxSlopeDeg},
                {"seed",             pCfg.seed}
            }}
        };
    }
    settings["editor"] = std::move(ed);

    out << root.dump(2);
    if (path != GetRuntimeScenePath()) {
        s_impl->currentScenePath = path;
        ProjectManager::Get().AddRecentScene(path);
    }
    ConsolePanel::LogInfo("Scene saved (entities + all menu settings): " + path);
    return true;
}

bool EditorContext::LoadScene(const std::string& path) {
    if (!s_impl || !s_impl->registry || path.empty()) return false;
    std::ifstream in(path);
    if (!in.is_open()) {
        ConsolePanel::LogWarning("Scene file not found: " + path);
        return false;
    }
    try {
        nlohmann::json root;
        in >> root;
        // Isolate undo/redo strictly to the newly loaded scene so Ctrl+Z never jumps back to a previous scene
        s_impl->undoStack.clear();
        s_impl->redoStack.clear();

        // 1. Restore entities (including smart legacy glTF mesh index recovery) + Core menu settings
        EditorDetail::DeserializeJsonToRegistry(s_impl->registry, root, true);

        ViewportPanel* vp = s_impl->viewportPanel.get();
        if (root.contains("sceneSettings") && root["sceneSettings"].is_object()) {
            const auto& settings = root["sceneSettings"];

            // 2. Restore Atmosphere, WorldPartition, StrataBake (+ companion .sbake) & GI/Light popups
            Renderer::DeserializeRendererSceneSettings(settings, vp ? &vp->GetSceneRenderer() : nullptr, path);

            // 3. Restore Editor, Viewport, Camera, Gizmo, Snap, Culling, Play & Procedural PCG menu settings
            if (settings.contains("editor") && settings["editor"].is_object()) {
                const auto& ed = settings["editor"];
                if (vp && ed.contains("viewport") && ed["viewport"].is_object()) {
                    const auto& vj = ed["viewport"];
                    auto& cam = vp->GetCamera();
                    auto& gz  = vp->GetGizmo();
                    if (vj.contains("cameraPosition") && vj["cameraPosition"].size() == 3) {
                        cam.position = Vec3(vj["cameraPosition"][0], vj["cameraPosition"][1], vj["cameraPosition"][2]);
                    }
                    cam.yaw   = vj.value("cameraYaw",   cam.yaw);
                    cam.pitch = vj.value("cameraPitch", cam.pitch);
                    cam.speed = vj.value("cameraSpeed", cam.speed);
                    vp->SetViewMode(static_cast<ViewportPanel::ViewMode>(vj.value("viewMode", static_cast<u32>(vp->GetViewMode()))));
                    vp->SetResolutionPreset(static_cast<ViewportPanel::ResolutionPreset>(vj.value("resPreset", static_cast<u32>(vp->GetResolutionPreset()))));
                    vp->SetCustomResolution(
                        vj.value("customResWidth",  vp->GetCustomResWidth()),
                        vj.value("customResHeight", vp->GetCustomResHeight()));
                    vp->SetScreenPercentage(vj.value("screenPercentage", vp->GetScreenPercentage()));
                    gz.mode       = static_cast<ViewportPanel::GizmoMode>(vj.value("gizmoMode", static_cast<u32>(gz.mode)));
                    gz.localSpace = vj.value("gizmoLocalSpace", gz.localSpace);
                }
                if (ed.contains("snap") && ed["snap"].is_object()) {
                    const auto& sj = ed["snap"];
                    s_impl->snapSettings.enabled       = sj.value("enabled",       s_impl->snapSettings.enabled);
                    s_impl->snapSettings.moveStep      = sj.value("moveStep",      s_impl->snapSettings.moveStep);
                    s_impl->snapSettings.rotateStepDeg = sj.value("rotateStepDeg", s_impl->snapSettings.rotateStepDeg);
                    s_impl->snapSettings.scaleStep     = sj.value("scaleStep",     s_impl->snapSettings.scaleStep);
                }
                s_impl->renderStats.frustumCullingEnabled = ed.value("frustumCullingEnabled", s_impl->renderStats.frustumCullingEnabled);
                LogicGraph::PlaySessionConfig::Get().runNodeCodeEvents = ed.value("runNodeCodeEvents", LogicGraph::PlaySessionConfig::Get().runNodeCodeEvents);

                if (ed.contains("procedural") && ed["procedural"].is_object()) {
                    const auto& pj = ed["procedural"];
                    if (pj.contains("terrain") && pj["terrain"].is_object()) {
                        const auto& tj = pj["terrain"];
                        auto& tCfg = GetGlobalTerrainConfig();
                        tCfg.gridResolution = tj.value("gridResolution", tCfg.gridResolution);
                        tCfg.worldSize      = tj.value("worldSize",      tCfg.worldSize);
                        tCfg.heightScale    = tj.value("heightScale",    tCfg.heightScale);
                        tCfg.noiseFrequency = tj.value("noiseFrequency", tCfg.noiseFrequency);
                        tCfg.seed           = tj.value("seed",           tCfg.seed);
                    }
                    if (pj.contains("pcg") && pj["pcg"].is_object()) {
                        const auto& cj = pj["pcg"];
                        auto& pCfg = GetGlobalPCGConfig();
                        pCfg.candidateSamples = cj.value("candidateSamples", pCfg.candidateSamples);
                        pCfg.minSpacing       = cj.value("minSpacing",       pCfg.minSpacing);
                        pCfg.minAltitude      = cj.value("minAltitude",      pCfg.minAltitude);
                        pCfg.maxAltitude      = cj.value("maxAltitude",      pCfg.maxAltitude);
                        pCfg.maxSlopeDeg      = cj.value("maxSlopeDeg",      pCfg.maxSlopeDeg);
                        pCfg.seed             = cj.value("seed",             pCfg.seed);
                    }
                }
            }
        } else if (vp) {
            vp->InvalidateStaticShadowCache();
        }

        // Log mesh resolution summary so missing assets are immediately visible in Console
        if (path != GetRuntimeScenePath()) {
            ProjectManager::Get().AddRecentScene(path);
        }
        u32 resolvedMeshes = 0;
        u32 missingMeshes  = 0;
        for (auto [e, mc] : s_impl->registry->view<MeshComponent>().each()) {
            if (mc.mesh.Valid() && mc.indexBuffer.Valid() && mc.indexCount > 0) {
                resolvedMeshes++;
            } else if (!mc.sourcePath.empty()) {
                missingMeshes++;
            }
        }

        s_impl->selectedEntities.clear();
        s_impl->currentScenePath = path;
        ConsolePanel::LogInfo("Scene loaded: " + path + " (" + std::to_string(resolvedMeshes) + " meshes resolved)");
        if (missingMeshes > 0) {
            ConsolePanel::LogWarning("[SceneLoad] " + std::to_string(missingMeshes) + " mesh(es) could not resolve their source file.");
        }
        return true;
    } catch (...) {
        ConsolePanel::LogError("Error parsing scene JSON: " + path);
        return false;
    }
}

void EditorContext::NewEmptyScene() {
    if (!s_impl || !s_impl->registry) return;
    s_impl->undoStack.clear();
    s_impl->redoStack.clear();
    s_impl->registry->clear();
    s_impl->selectedEntities.clear();
    s_impl->currentScenePath.clear();
    EditorDetail::CurrentMissionGraphPath().clear();
    ConsolePanel::LogInfo("New empty scene created.");
}

void EditorContext::LaunchRuntime() {
    const std::string runtimeScenePath = GetRuntimeScenePath();
    SaveScene(runtimeScenePath);
    const std::string runtimeExe = Core::PathResolver::GetRuntimeExecutable().make_preferred().string();
    const std::string workDir    = std::filesystem::path(Core::PathResolver::GetProjectRoot()).make_preferred().string();
    if (!std::filesystem::exists(runtimeExe)) {
        ConsolePanel::LogError("StrataRuntime.exe not found at: " + runtimeExe);
        return;
    }
    HINSTANCE res = ShellExecuteA(nullptr, "open", runtimeExe.c_str(), runtimeScenePath.c_str(), workDir.c_str(), SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(res) <= 32) {
        ConsolePanel::LogError("Failed to launch StrataRuntime.exe.");
    } else {
        ConsolePanel::LogInfo("StrataRuntime.exe launched with scene: " + runtimeScenePath);
    }
}

bool EditorContext::IsPlaying() noexcept { return s_impl ? s_impl->isPlaying : false; }
bool EditorContext::IsPaused() noexcept  { return s_impl ? s_impl->isPaused  : false; }

void EditorContext::SetPlaying(bool playing) noexcept {
    if (!s_impl) return;
    if (playing && !s_impl->isPlaying && s_impl->registry) {
        UI::RuntimeUIState::Get().ResetRun();
        s_impl->playTransforms.clear();
        for (auto [entity, tr] : s_impl->registry->view<TransformComponent>().each()) {
            s_impl->playTransforms[entity] = tr;
        }
        s_impl->playSnapshot = EditorDetail::SerializeRegistryToJson(s_impl->registry, false).dump();
    }
    s_impl->isPlaying = playing;
    if (playing) {
        auto& ics = Core::InputContextStack::Get();
        ics.SetContextActive("Editor",   false);
        ics.SetContextActive("Gameplay", true);
        ics.SetContextActive("UIMenu",   false);
    } else {
        s_impl->isPaused = false;
        Core::SubsystemManager::Get().ShutdownLifetime(Core::SubsystemLifetime::PlaySession);
        Gameplay::AnimationRuntimeSystem::Get().ClearAll(s_impl->registry);
        Core::InputContextStack::Get().ResetToDefaults();
    }
}

bool EditorContext::ConsumeStepFrameRequest() noexcept {
    if (!s_impl || !s_impl->stepFrameRequested) return false;
    s_impl->stepFrameRequested = false;
    return true;
}

bool EditorContext::ConsumeStopRestoreRequest() noexcept {
    if (!s_impl || !s_impl->stopRestoreRequested) return false;
    s_impl->stopRestoreRequested = false;
    return true;
}

bool EditorContext::ConsumeResetSceneRequest() noexcept {
    if (!s_impl || !s_impl->resetSceneRequested) return false;
    s_impl->resetSceneRequested = false;
    return true;
}

void EditorContext::RestorePlaySnapshot() {
    if (!s_impl || !s_impl->registry) return;

    auto* reg = s_impl->registry;
    if (!s_impl->playSnapshot.empty()) {
        try {
            EditorDetail::DeserializeJsonToRegistry(reg, nlohmann::json::parse(s_impl->playSnapshot), false);
            s_impl->selectedEntities.clear();
            s_impl->playTransforms.clear();
            s_impl->playSnapshot.clear();
            ConsolePanel::LogInfo("Simulation stopped: full pre-Play scene snapshot restored.");
            return;
        } catch (const std::exception& ex) {
            ConsolePanel::LogWarning(std::string("Play snapshot JSON restore failed, falling back to transform restore: ") + ex.what());
        }
    }

    if (!s_impl->playTransforms.empty()) {
        for (const auto& [entity, savedTr] : s_impl->playTransforms) {
            if (reg->valid(entity) && reg->all_of<TransformComponent>(entity)) {
                auto& tr = reg->get<TransformComponent>(entity);
                tr = savedTr;
                tr.shadowCacheDirty = true;
            }
            if (reg->valid(entity)) {
                if (auto* rb = reg->try_get<RigidBodyComponent>(entity)) {
                    rb->velocity = Vec3::Zero();
                    rb->angularVelocity = Vec3::Zero();
                }
                if (auto* pe = reg->try_get<ParticleEmitterComponent>(entity)) {
                    pe->particles.clear();
                    pe->spawnAccumulator = 0.0f;
                }
            }
        }
        s_impl->playTransforms.clear();
        s_impl->playSnapshot.clear();
        ConsolePanel::LogInfo("Simulation stopped: transforms & physics restored.");
    }
}

SceneHierarchyPanel* EditorContext::GetSceneHierarchyPanel() noexcept { return s_impl ? s_impl->sceneHierarchyPanel.get() : nullptr; }
InspectorPanel*      EditorContext::GetInspectorPanel() noexcept      { return s_impl ? s_impl->inspectorPanel.get() : nullptr; }
ViewportPanel*       EditorContext::GetViewportPanel() noexcept       { return s_impl ? s_impl->viewportPanel.get() : nullptr; }
AssetBrowserPanel*   EditorContext::GetAssetBrowserPanel() noexcept   { return s_impl ? s_impl->assetBrowserPanel.get() : nullptr; }
ConsolePanel*        EditorContext::GetConsolePanel() noexcept        { return s_impl ? s_impl->consolePanel.get() : nullptr; }
ProfilerPanel*       EditorContext::GetProfilerPanel() noexcept       { return s_impl ? s_impl->profilerPanel.get() : nullptr; }
TimelinePanel*       EditorContext::GetTimelinePanel() noexcept       { return s_impl ? s_impl->timelinePanel.get() : nullptr; }

EditorContext::SubscriptionId EditorContext::Subscribe(EventType type, EventCallback callback) {
    if (!s_impl || !callback) return 0;
    SubscriptionId id = s_impl->nextSubscriptionId++;
    s_impl->eventHandlers[type].push_back(Impl::HandlerEntry{ id, std::move(callback) });
    return id;
}

void EditorContext::Unsubscribe(EventType type, SubscriptionId id) noexcept {
    if (!s_impl || id == 0) return;
    auto it = s_impl->eventHandlers.find(type);
    if (it == s_impl->eventHandlers.end()) return;
    auto& handlers = it->second;
    handlers.erase(
        std::remove_if(handlers.begin(), handlers.end(),
            [id](const Impl::HandlerEntry& h) { return h.id == id; }),
        handlers.end()
    );
}

void EditorContext::Publish(EventType type, const EventData& data) {
    if (!s_impl) return;
    auto it = s_impl->eventHandlers.find(type);
    if (it == s_impl->eventHandlers.end()) return;

    auto snapshot = it->second;
    for (const auto& entry : snapshot) {
        if (entry.callback) entry.callback(data);
    }
}

void EditorContext::Render() noexcept {
    if (!s_impl) return;

    const f32 dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.1f);
    // Phase 4: Sync UIMenu / Gameplay Enhanced Input routing + tick Subsystems
    if (s_impl->isPlaying) {
        const bool uiBlocking = s_impl->isPaused || UI::RuntimeUIState::Get().isPaused || UI::RuntimeUIState::Get().isGameOver;
        Core::InputContextStack::Get().SetContextActive("UIMenu", uiBlocking);
        Core::SubsystemManager::Get().TickLifetime(Core::SubsystemLifetime::PlaySession, dt);
    }
    Core::SubsystemManager::Get().TickLifetime(Core::SubsystemLifetime::World, dt);
    Core::SubsystemManager::Get().TickLifetime(Core::SubsystemLifetime::Editor, dt);

    const bool activeNodeCodeSession = s_impl->isPlaying && LogicGraph::PlaySessionConfig::Get().runNodeCodeEvents;
    if (s_impl->isPlaying && !s_impl->isPaused && !UI::RuntimeUIState::Get().isPaused && !UI::RuntimeUIState::Get().isGameOver) {
        auto sigCb = [&](const std::string& sig) {
            ConsolePanel::LogInfo("[Gameplay Signal] " + sig);
        };
        Gameplay::GameplayFramework::Step(s_impl->registry, dt, sigCb);
        Gameplay::EnemyAISystem::Step(s_impl->registry, dt, sigCb);
    }
    s_impl->entityScriptRuntime.Tick(s_impl->registry, activeNodeCodeSession, s_impl->isPaused, dt);

    auto openSceneInteractive = []() {
        const std::string scenesDir = GetScenesDirectory();
        std::string chosen = EditorDetail::OpenSceneDialog(s_hwnd, scenesDir.c_str());
        if (!chosen.empty()) {
            LoadScene(chosen);
        }
    };

    auto saveSceneAsInteractive = []() {
        std::string defaultName = "new_scene.strata.json";
        if (!s_impl->currentScenePath.empty()) {
            defaultName = std::filesystem::path(s_impl->currentScenePath).filename().string();
        }
        const std::string scenesDir = GetScenesDirectory();
        std::string chosen = EditorDetail::SaveSceneDialog(s_hwnd, scenesDir.c_str(), defaultName);
        if (!chosen.empty()) {
            SaveScene(chosen);
        }
    };

    auto saveSceneInteractive = [&]() {
        if (!s_impl->currentScenePath.empty()) {
            SaveScene(s_impl->currentScenePath);
        } else {
            saveSceneAsInteractive();
        }
    };

    auto dispatchUndo = []() {
        if (!EditorHistoryRouter::Get().TryUndo()) {
            Undo();
        }
    };
    auto dispatchRedo = []() {
        if (!EditorHistoryRouter::Get().TryRedo()) {
            Redo();
        }
    };

    static bool s_openQuickPalette = false;
    ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput) {
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            dispatchRedo();
        } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            dispatchUndo();
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) dispatchRedo();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) DuplicateSelectedEntities();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_G, false)) GroupSelectedEntities("Group");
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) openSceneInteractive();
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            saveSceneAsInteractive();
        } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            saveSceneInteractive();
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P, false)) {
            s_openQuickPalette = true;
        }
        // Ctrl + Space: Toggle Content Drawer (Asset Explorer / Timeline / Console / Profiler)
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
            const bool drawerOpen = s_impl->toolPanels.IsPanelOpen("Asset Explorer");
            const char* drawerPanels[4] = { "Asset Explorer", "Timeline", "Console", "Profiler & Stats" };
            for (const char* pid : drawerPanels) {
                if (drawerOpen) s_impl->toolPanels.ClosePanel(pid);
                else            s_impl->toolPanels.RestorePanel(pid);
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
            Renderer::SceneRenderer::RequestForceShaderReload();
            ConsolePanel::LogInfo("[ShaderHotReload] Reloading HLSL shaders from Shaders/ (F5)...");
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) DeleteSelectedEntities();
    }

#ifdef IMGUI_HAS_DOCK
#if IMGUI_VERSION_NUM >= 19090
    ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());
#else
    ImGui::DockSpaceOverViewport(ImGui::GetMainViewport());
#endif
#endif

    static bool s_showLauncher = true;
    if (s_showLauncher) {
        ProjectManager::Get().RenderLauncherOverlay(
            s_showLauncher,
            [&](const std::string& projectFile) {
                std::string startupScene;
                if (ProjectManager::Get().OpenProjectFile(projectFile, startupScene)) {
                    s_impl->assetBrowserPanel = std::make_unique<AssetBrowserPanel>();
                    Assets::AssetRegistry::Get().ScanDirectory(Core::PathResolver::GetContentDir());
                    if (!startupScene.empty() && std::filesystem::exists(startupScene)) {
                        LoadScene(startupScene);
                    }
                    ConsolePanel::LogInfo("Proyecto abierto: " + ProjectManager::Get().GetActiveProject().name);
                }
            },
            [&]() {
                Core::PathResolver::ClearActiveProjectRoot();
                s_impl->assetBrowserPanel = std::make_unique<AssetBrowserPanel>();
            });
        return;
    }

    bool openPackageGamePopup = false;
    bool openWebGpuExportPopup = false;

    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("New Scene"))                           NewEmptyScene();
            if (ImGui::MenuItem("Open Scene...", "Ctrl+O"))             openSceneInteractive();
            if (ImGui::BeginMenu("Open Recent")) {
                const auto& recents = ProjectManager::Get().GetRecentScenes();
                if (recents.empty()) {
                    ImGui::MenuItem("(No recent scenes)", nullptr, false, false);
                } else {
                    for (const auto& rp : recents) {
                        const std::string lbl = std::filesystem::path(rp).filename().string() + "  (" + rp + ")";
                        if (ImGui::MenuItem(lbl.c_str())) {
                            LoadScene(rp);
                        }
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Clear Recent List")) {
                        ProjectManager::Get().ClearRecentScenes();
                    }
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Save Scene", "Ctrl+S"))                saveSceneInteractive();
            if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S"))    saveSceneAsInteractive();
            ImGui::Separator();
            if (ImGui::MenuItem("Switch Project..."))                   s_showLauncher = true;
            ImGui::Separator();
            if (ImGui::MenuItem("Import Model (.glb / .gltf)..."))      ImportModelInteractive();
            if (ImGui::MenuItem("Package Game (.exe)..."))              openPackageGamePopup = true;
            if (ImGui::MenuItem("Export to Web (WebGPU)..."))           openWebGpuExportPopup = true;
            ImGui::Separator();
            if (ImGui::MenuItem("Reset Default Scene"))                 s_impl->resetSceneRequested = true;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            auto& hr = EditorHistoryRouter::Get();
            const std::string ctx = hr.GetActiveContextName();
            const bool canU = hr.IsCustomPanelActive() ? hr.CanUndo() : CanUndo();
            const bool canR = hr.IsCustomPanelActive() ? hr.CanRedo() : CanRedo();
            const std::string undoLbl = "Undo (" + ctx + ")";
            const std::string redoLbl = "Redo (" + ctx + ")";
            if (ImGui::MenuItem(undoLbl.c_str(), "Ctrl+Z", false, canU)) dispatchUndo();
            if (ImGui::MenuItem(redoLbl.c_str(), "Ctrl+Y", false, canR)) dispatchRedo();
            ImGui::Separator();
            if (ImGui::MenuItem("Group Selected", "Ctrl+G", false, !s_impl->selectedEntities.empty())) GroupSelectedEntities("Group");
            if (ImGui::MenuItem("Ungroup", nullptr, false, s_impl->selectedEntities.size() == 1))      UngroupEntity(s_impl->selectedEntities.front());
            ImGui::Separator();
            if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, !s_impl->selectedEntities.empty())) DuplicateSelectedEntities();
            if (ImGui::MenuItem("Delete", "Del", false, !s_impl->selectedEntities.empty()))       DeleteSelectedEntities();
            ImGui::Separator();
            if (ImGui::MenuItem("Select All"))       SelectAllEntities();
            if (ImGui::MenuItem("Invert Selection")) InvertSelection();
            if (ImGui::MenuItem("Deselect All"))     ClearSelection();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Create")) {
            if (ImGui::MenuItem("Group"))            CreateGroup("New Group");
            if (ImGui::MenuItem("Empty Entity"))     CreateEntity("Empty Entity");
            ImGui::Separator();
            if (ImGui::MenuItem("Cube"))             CreatePrimitive("Cube");
            if (ImGui::MenuItem("Plane"))            CreatePrimitive("Plane");
            if (ImGui::MenuItem("Physics Cube"))     CreatePrimitive("Physics Cube");
            if (ImGui::MenuItem("Light"))            CreatePrimitive("Light");
            if (ImGui::MenuItem("Camera"))           CreatePrimitive("Camera");
            if (ImGui::MenuItem("Audio Source"))     CreatePrimitive("Audio Source");
            if (ImGui::MenuItem("Particle Emitter")) CreatePrimitive("Particle Emitter");
            if (ImGui::MenuItem("Sprite 2D (HD-2D)")) {
                PushUndoSnapshot();
                auto e = s_impl->registry->create();
                auto& t = s_impl->registry->emplace<TagComponent>(e);
                t.name = "Sprite2D";
                t.tag  = "Sprite2D";
                s_impl->registry->emplace<TransformComponent>(e);
                s_impl->registry->emplace<Sprite2DComponent>(e);
                SetSelectedEntity(e);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Player Character (3D / HD-2D)")) {
                PushUndoSnapshot();
                auto e = s_impl->registry->create();
                auto& t = s_impl->registry->emplace<TagComponent>(e);
                t.name = "Player";
                t.tag  = "Player";
                auto& tr = s_impl->registry->emplace<TransformComponent>(e);
                tr.position = Vec3(0.0f, 0.0f, 0.0f);
                s_impl->registry->emplace<CharacterControllerComponent>(e);
                s_impl->registry->emplace<HealthComponent>(e);
                auto& mat = s_impl->registry->emplace<MaterialComponent>(e);
                mat.albedo = Vec3(0.22f, 0.68f, 0.95f);
                SetSelectedEntity(e);
            }
            if (ImGui::MenuItem("Trigger Volume")) {
                PushUndoSnapshot();
                auto e = s_impl->registry->create();
                auto& t = s_impl->registry->emplace<TagComponent>(e);
                t.name = "TriggerZone";
                t.tag  = "Trigger";
                s_impl->registry->emplace<TransformComponent>(e);
                s_impl->registry->emplace<TriggerVolumeComponent>(e);
                SetSelectedEntity(e);
            }
            if (ImGui::MenuItem("AI Enemy (NavMesh + BT)")) {
                PushUndoSnapshot();
                auto e = s_impl->registry->create();
                auto& t = s_impl->registry->emplace<TagComponent>(e);
                t.name = "Enemy_AI";
                t.tag  = "Enemy";
                auto& tr = s_impl->registry->emplace<TransformComponent>(e);
                tr.position = Vec3(4.0f, 0.5f, -4.0f);
                s_impl->registry->emplace<AIAgentComponent>(e);
                auto& hp = s_impl->registry->emplace<HealthComponent>(e);
                hp.maxHealth = 60.0f; hp.currentHealth = 60.0f; hp.destroyOnDeath = true;
                auto& mat = s_impl->registry->emplace<MaterialComponent>(e);
                mat.albedo = Vec3(0.88f, 0.22f, 0.20f);
                SetSelectedEntity(e);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            if (ImGui::MenuItem("Reload HLSL Shaders", "F5")) {
                Renderer::SceneRenderer::RequestForceShaderReload();
                ConsolePanel::LogInfo("[ShaderHotReload] Reloading HLSL shaders from Shaders/ (F5)...");
            }
            ImGui::Separator();
            s_impl->toolPanels.RenderWindowMenuItems();
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Play")) {
            if (ImGui::MenuItem("Play Full Game (Physics + NodeCode + All)", nullptr, false, !s_impl->isPlaying)) {
                LogicGraph::PlaySessionConfig::Get().runNodeCodeEvents = true;
                SetPlaying(true);
                s_impl->isPaused = false;
                ConsolePanel::LogInfo("[Play] Starting Full Game (Physics + NodeCode + Audio + Particles).");
            }
            if (ImGui::MenuItem("Play Only (Scene & Physics, no NodeCode)", nullptr, false, !s_impl->isPlaying)) {
                LogicGraph::PlaySessionConfig::Get().runNodeCodeEvents = false;
                SetPlaying(true);
                s_impl->isPaused = false;
                ConsolePanel::LogInfo("[Play] Starting Play Only (Scene & Physics, no NodeCode).");
            }
            ImGui::Separator();
            if (ImGui::MenuItem(s_impl->isPaused ? "Resume" : "Pause", nullptr, false, s_impl->isPlaying)) {
                s_impl->isPaused = !s_impl->isPaused;
            }
            if (ImGui::MenuItem("Step Frame", nullptr, false, s_impl->isPlaying)) {
                s_impl->isPaused = true;
                s_impl->stepFrameRequested = true;
            }
            if (ImGui::MenuItem("Stop", nullptr, false, s_impl->isPlaying)) {
                s_impl->isPlaying = false;
                s_impl->isPaused = false;
                s_impl->stopRestoreRequested = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Launch Standalone Runtime (.exe)")) {
                LaunchRuntime();
            }
            ImGui::EndMenu();
        }

        // Phase 1 Mode Switcher Bar (Clean Level Editor -> On-Demand Asset Editors)
        ImGui::Separator();
        auto modeBtn = [&](const char* label, const char* panelId) {
            const bool active = panelId ? s_impl->toolPanels.IsPanelOpen(panelId) : false;
            if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.56f, 0.68f, 1.0f));
            if (ImGui::SmallButton(label)) {
                if (!panelId) {
                    s_impl->toolPanels.ApplyCleanLevelEditorLayout();
                    ImGui::SetWindowFocus("Viewport");
                } else if (active) {
                    s_impl->toolPanels.ClosePanel(panelId);
                } else {
                    s_impl->toolPanels.RestorePanel(panelId);
                    ImGui::SetWindowFocus(panelId);
                }
            }
            if (active) ImGui::PopStyleColor();
            ImGui::SameLine(0.0f, 4.0f);
        };
        modeBtn("Select",          nullptr);
        modeBtn("Terrain & Ocean", "Terrain & Scatter");
        modeBtn("Rig & Paint",     "3D Rig & IK");
        modeBtn("Anim Studio",     "3D Anim Studio");
        modeBtn("Construct",       "Construct Editor");
        modeBtn("Shader",          "Shader Graph");

        ImGui::Separator();
        if (!s_impl->isPlaying) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.55f, 0.28f, 1.0f));
            if (ImGui::SmallButton("Play")) {
                LogicGraph::PlaySessionConfig::Get().runNodeCodeEvents = true;
                SetPlaying(true);
                s_impl->isPaused = false;
            }
            ImGui::PopStyleColor();
        } else {
            if (ImGui::SmallButton(s_impl->isPaused ? "Resume" : "Pause")) {
                s_impl->isPaused = !s_impl->isPaused;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Step")) {
                s_impl->isPaused = true;
                s_impl->stepFrameRequested = true;
            }
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.68f, 0.18f, 0.18f, 1.0f));
            if (ImGui::SmallButton("Stop")) {
                s_impl->isPlaying = false;
                s_impl->isPaused = false;
                s_impl->stopRestoreRequested = true;
            }
            ImGui::PopStyleColor();
        }

        ImGui::SameLine();
        ImGui::Checkbox("Snap", &s_impl->snapSettings.enabled);
        if (s_impl->snapSettings.enabled) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(55.0f);
            ImGui::DragFloat("##SnapStep", &s_impl->snapSettings.moveStep, 0.05f, 0.05f, 10.0f, "%.2f");
        }
        ImGui::SameLine();
        const char* modeText = "[EDIT MODE]";
        if (s_impl->isPlaying) {
            if (s_impl->isPaused) modeText = "[PAUSED]";
            else modeText = LogicGraph::PlaySessionConfig::Get().runNodeCodeEvents ? "[FULL GAME]" : "[PLAY ONLY]";
        }
        ImGui::TextDisabled("%s", modeText);

        ImGui::SameLine();
        const std::string sceneLabel = s_impl->currentScenePath.empty()
            ? "[Untitled]"
            : ("[" + std::filesystem::path(s_impl->currentScenePath).filename().string() + "]");
        ImGui::TextDisabled("%s", sceneLabel.c_str());

        // Global Minimize / Maximize / Close controls & Minimized restore bar
        s_impl->toolPanels.RenderMainMenuWindowControls();

        ImGui::EndMainMenuBar();
    }

    // Modal: Package Game (.exe) using StrataPackager + NodeCode -> StrataGameplayVM (.sbc) compiler
    if (openWebGpuExportPopup) {
        ImGui::OpenPopup("ExportWebGpuModal");
    }
    if (ImGui::BeginPopupModal("ExportWebGpuModal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        static char s_webTitle[128] = "StrataWebGame";
        static char s_webOutDir[260] = "E:/StrataEngine/Dist/StrataWebDemo";
        ImGui::InputText("Game Title", s_webTitle, sizeof(s_webTitle));
        ImGui::InputText("Output Folder", s_webOutDir, sizeof(s_webOutDir));
        ImGui::TextDisabled("Generates index.html, strata_webgpu.js (WGSL), scene.strata.json & run_web_server.bat");
        ImGui::Separator();
        if (ImGui::Button("Export WebGPU Build", ImVec2(180, 0))) {
            auto r = Assets::StrataWebExporter::ExportSceneToWebGPU(s_impl->registry, s_webOutDir, s_webTitle);
            if (r.success) ConsolePanel::LogInfo("[WebGPU Export] " + r.message);
            else           ConsolePanel::LogError("[WebGPU Export] " + r.message);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (openPackageGamePopup) {
        ImGui::OpenPopup("PackageGameModal");
    }
    if (ImGui::BeginPopupModal("PackageGameModal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        static char s_projName[128] = "MyStrataGame";
        static int  s_resW = 1280;
        static int  s_resH = 720;
        static bool s_fullscreen = false;
        static bool s_vsync = true;
        static Assets::PackageReport s_lastReport{};
        static Assets::PackageValidationReport s_valReport{};

        ImGui::TextUnformatted("Exportar juego standalone (.exe + Game.spak + scripts .sbc + HUD + NavMesh + GI)");
        ImGui::Separator();
        ImGui::InputText("Nombre del Juego", s_projName, sizeof(s_projName));
        ImGui::InputInt("Ancho (px)", &s_resW);
        ImGui::InputInt("Alto (px)", &s_resH);
        ImGui::Checkbox("Pantalla Completa", &s_fullscreen);
        ImGui::SameLine();
        ImGui::Checkbox("VSync", &s_vsync);

        ImGui::Spacing();
        if (ImGui::Button("Validar Proyecto", ImVec2(140, 0))) {
            Assets::PackageConfig vcfg{};
            vcfg.projectName = s_projName;
            s_valReport = Assets::StrataPackager::ValidateRegistry(s_impl->registry, vcfg);
        }
        ImGui::SameLine();
        if (ImGui::Button("Exportar .exe ahora", ImVec2(170, 0))) {
            Assets::PackageConfig cfg{};
            cfg.projectName  = s_projName;
            cfg.windowWidth  = static_cast<u32>(std::clamp(s_resW, 320, 7680));
            cfg.windowHeight = static_cast<u32>(std::clamp(s_resH, 240, 4320));
            cfg.fullscreen   = s_fullscreen;
            cfg.vsync        = s_vsync;

            // Auto-attach active HUD, baked NavMesh, and companion StrataBake .sbake
            {
                const auto tmpHud = Core::PathResolver::GetContentDir() / "UI" / "_export_hud.sui.json";
                if (UI::RuntimeUIState::Get().activeHud.SaveToFile(tmpHud.string())) {
                    std::ifstream hin(tmpHud);
                    if (hin.is_open()) cfg.hudJson.assign((std::istreambuf_iterator<char>(hin)), std::istreambuf_iterator<char>());
                }
            }
            if (Gameplay::NavMeshManager::Get().grid.IsBaked()) {
                const auto tmpNav = Core::PathResolver::GetContentDir() / "Scenes" / "_export_nav.snav.json";
                if (Gameplay::NavMeshManager::Get().grid.SaveToFile(tmpNav.string())) {
                    std::ifstream nin(tmpNav);
                    if (nin.is_open()) cfg.navMeshJson.assign((std::istreambuf_iterator<char>(nin)), std::istreambuf_iterator<char>());
                }
            }
            if (!s_impl->currentScenePath.empty()) {
                std::string sbake = std::filesystem::path(s_impl->currentScenePath).replace_extension(".sbake").string();
                if (std::filesystem::exists(sbake)) cfg.bakedGiPath = sbake;
            }

            s_valReport = Assets::StrataPackager::ValidateRegistry(s_impl->registry, cfg);

            auto compilerCb = [](const std::string& srcPath, std::vector<u8>& outSbc, std::string* outErr) -> bool {
                auto compiled = Gameplay::NodeCodeCompiler::CompileFromFile(srcPath);
                if (!compiled.Valid()) {
                    if (outErr) *outErr = compiled.errorMessage;
                    return false;
                }
                return StrataGraph::SerializeBytecodeChunk(*compiled.chunk, outSbc);
            };

            s_lastReport = Assets::StrataPackager::PackageRegistry(s_impl->registry, cfg, compilerCb);
            if (s_lastReport.success) {
                ConsolePanel::LogInfo("[Packager] Juego exportado: " + s_lastReport.outputExePath +
                    " (" + std::to_string(s_lastReport.packedAssets) + " assets, " +
                    std::to_string(s_lastReport.compiledScripts) + " scripts .sbc)");
                for (const auto& w : s_lastReport.warnings) ConsolePanel::LogWarning("[Packager] " + w);
            } else {
                ConsolePanel::LogError("[Packager] " + s_lastReport.errorMessage);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cerrar", ImVec2(90, 0))) {
            ImGui::CloseCurrentPopup();
        }

        if (s_valReport.entityCount > 0 || !s_valReport.errors.empty() || !s_valReport.warnings.empty()) {
            ImGui::Separator();
            ImGui::TextDisabled("Validacion: %u entidades | %u assets referenciados", s_valReport.entityCount, s_valReport.referencedAssets);
            for (const auto& err : s_valReport.errors) {
                ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.30f, 1.0f), "[ERROR] %s", err.c_str());
            }
            for (const auto& warn : s_valReport.warnings) {
                ImGui::TextColored(ImVec4(0.98f, 0.80f, 0.35f, 1.0f), "[WARN] %s", warn.c_str());
            }
        }

        if (s_lastReport.success) {
            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.3f, 0.95f, 0.45f, 1.0f), "Exportacion exitosa!");
            ImGui::Text("EXE: %s", s_lastReport.outputExePath.c_str());
            ImGui::Text("Assets: %u | Scripts .sbc compilados: %u", s_lastReport.packedAssets, s_lastReport.compiledScripts);
            if (ImGui::Button("Abrir Carpeta")) {
                ShellExecuteA(nullptr, "open", s_lastReport.outputFolder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            ImGui::SameLine();
            if (ImGui::Button("Ejecutar .exe")) {
                ShellExecuteA(nullptr, "open", s_lastReport.outputExePath.c_str(), nullptr, s_lastReport.outputFolder.c_str(), SW_SHOWNORMAL);
            }
        } else if (!s_lastReport.errorMessage.empty()) {
            ImGui::Separator();
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.3f, 1.0f), "Error: %s", s_lastReport.errorMessage.c_str());
        }

        ImGui::EndPopup();
    }

    if (s_openQuickPalette) {
        s_openQuickPalette = false;
        ImGui::OpenPopup("Strata Quick Palette (Ctrl+P)");
    }
    if (ImGui::BeginPopupModal("Strata Quick Palette (Ctrl+P)", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        static char s_qpFilter[96] = "";
        if (ImGui::IsWindowAppearing()) {
            s_qpFilter[0] = '\0';
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(360.0f);
        ImGui::InputTextWithHint("##QPFilter", "Search tool panel or entity... (Esc to close)", s_qpFilter, sizeof(s_qpFilter));
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();

        std::string fLow(s_qpFilter);
        for (char& c : fLow) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        ImGui::BeginChild("##QPList", ImVec2(360.0f, 260.0f), true);
        ImGui::TextDisabled("Tool Panels");
        for (const auto& entry : s_impl->toolPanels.Entries()) {
            std::string nLow = entry.state.menuLabel;
            for (char& c : nLow) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (!fLow.empty() && nLow.find(fLow) == std::string::npos) continue;
            if (ImGui::Selectable(("[Panel] " + entry.state.menuLabel).c_str())) {
                s_impl->toolPanels.RestorePanel(entry.state.id);
                ImGui::SetWindowFocus(entry.state.id.c_str());
                ImGui::CloseCurrentPopup();
            }
        }
        if (s_impl->registry) {
            ImGui::Separator();
            ImGui::TextDisabled("Scene Entities");
            for (auto [e, tag] : s_impl->registry->view<TagComponent>().each()) {
                std::string nLow = tag.name;
                for (char& c : nLow) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (!fLow.empty() && nLow.find(fLow) == std::string::npos) continue;
                ImGui::PushID(static_cast<int>(entt::to_integral(e)));
                if (ImGui::Selectable(("[Entity] " + tag.name).c_str())) {
                    SetSelectedEntity(e);
                    ImGui::CloseCurrentPopup();
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (Animation::AnimConstructLiveBridge::Get().focusAnimStudioRequested) {
        Animation::AnimConstructLiveBridge::Get().focusAnimStudioRequested = false;
        s_impl->toolPanels.RestorePanel("3D Anim Studio");
        ImGui::SetWindowFocus("3D Anim Studio");
    }
    if (MaterialGraph::MaterialGraphRequest::Get().focusRequested) {
        MaterialGraph::MaterialGraphRequest::Get().focusRequested = false;
        s_impl->toolPanels.RestorePanel("Shader Graph");
        ImGui::SetWindowFocus("Shader Graph");
    }
    if (Sprites::SpriteEditorRequest::Get().focusRequested) {
        Sprites::SpriteEditorRequest::Get().focusRequested = false;
        s_impl->toolPanels.RestorePanel("2D Sprite Studio");
        ImGui::SetWindowFocus("2D Sprite Studio");
    }
    if (S2DAnim::S2DAnimEditorRequest::Get().focusRequested) {
        S2DAnim::S2DAnimEditorRequest::Get().focusRequested = false;
        s_impl->toolPanels.RestorePanel("2D Anim Studio (S2D)");
        ImGui::SetWindowFocus("2D Anim Studio (S2D)");
    }

    // Sync Directional Lights linked to Time of Day & Sky Atmosphere
    if (s_impl && s_impl->registry) {
        const auto& atmo = Renderer::GetGlobalAtmosphereSettings();
        const auto& rt   = Renderer::StrataBakeSystem::Get().GetSettings();
        const f32   hour = std::fmod(std::max(0.0f, rt.timeOfDayHours), 24.0f);
        // Sun elevation: 6h = 0 deg, 12h = 80 deg, 18h = 0 deg; night = gentle moonlight at 35 deg
        const f32 daySin = std::sin(((hour - 6.0f) / 12.0f) * 3.14159265f);
        const bool isDay = (daySin > 0.0f);
        const f32 elevDeg = isDay ? (std::clamp(daySin, 0.05f, 1.0f) * 80.0f) : 35.0f;
        const f32 azRad   = DegToRad(atmo.sunAzimuthDeg);
        const f32 pitch   = -DegToRad(elevDeg);

        Vec3 sunCol(1.0f, 0.96f, 0.90f);
        f32  sunInt = 2.4f;
        if (!isDay) {
            sunCol = Vec3(0.42f, 0.56f, 0.88f);
            sunInt = 0.55f;
        } else if (daySin < 0.35f) {
            const f32 t = daySin / 0.35f; // Dawn / Golden Hour warm blend
            sunCol = Vec3(1.0f, 0.48f + 0.48f * t, 0.22f + 0.68f * t);
            sunInt = 1.1f + 1.4f * t;
        } else {
            sunCol = Vec3(1.0f, 0.96f, 0.90f);
            sunInt = 2.5f;
        }

        for (auto [e, tr, lt] : s_impl->registry->view<TransformComponent, LightComponent>().each()) {
            if (lt.type == LightComponent::Type::Directional && lt.linkToTimeOfDay) {
                tr.rotation = Vec3(pitch, azRad, 0.0f);
                tr.shadowCacheDirty = true;
                lt.color     = sunCol;
                lt.intensity = sunInt;
            }
        }
    }

    const f32 animDt = std::min(ImGui::GetIO().DeltaTime, 0.1f);
    Gameplay::S2DAnimRuntime::Step(s_impl->registry, animDt);
    Sprites::UpdateSprite2DAnimations(s_impl->registry, animDt);
    if (s_impl->isPlaying && !s_impl->isPaused) {
        Assets::SkeletalAnimPlayer::Get().Step(s_impl->registry, animDt);
    }

    // Always tick live Mathematical Ocean (JONSWAP + 16-Wave Gerstner + Buoyancy)
    Procedural::StrataOceanSystem::Get().Tick(s_impl->registry, animDt);

    // Phase 3: Multi-Entity Runtime Animation & GPU Skinning (works identically in Editor & Standalone Runtime!)
    Gameplay::AnimationRuntimeSystem::Get().Step(s_impl->registry, animDt, s_impl->isPlaying);

    // Always tick live Anim Construct (Play-mode Player sync + state machine blending) BEFORE Auto-Rig skinning
    // so the character deforms on the exact same frame with zero latency!
    Anim3DGraphPanel::TickActiveInstance(animDt);

    // Always tick live Auto-Rig / IK skinning even when "3D Rig & IK" panel is minimized or closed
    AnimIKPanel::TickActiveInstance();

    s_impl->toolPanels.RenderVisiblePanels();
}

} // namespace StrataEngine
