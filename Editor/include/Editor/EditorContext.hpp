#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "Renderer/SceneRenderTypes.hpp"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace StrataEngine {

class SceneHierarchyPanel;
class InspectorPanel;
class ViewportPanel;
class AssetBrowserPanel;
class ConsolePanel;
class ProfilerPanel;
class TimelinePanel;

enum class EventType : u32 {
    EntitySelected = 0,
    SceneLoaded,
    SceneSaved
};

struct EventData {
    entt::entity entity = entt::null;
    std::string message;
};

struct SnapSettings {
    bool enabled = false;
    f32 moveStep = 0.5f;
    f32 rotateStepDeg = 15.0f;
    f32 scaleStep = 0.25f;
};

using RenderStats = Renderer::SceneRenderStats;

class EditorContext {
public:
    using EventCallback = std::function<void(const EventData&)>;
    using SubscriptionId = u64;

    static void Initialize(void* hwnd);
    static void Shutdown() noexcept;

    static void SetRegistry(entt::registry* registry) noexcept;
    static entt::registry* GetRegistry() noexcept;

    // Single and multi-selection
    static void SetSelectedEntity(entt::entity entity) noexcept;
    static entt::entity GetSelectedEntity() noexcept;
    static void ToggleEntitySelection(entt::entity entity) noexcept;
    static bool IsEntitySelected(entt::entity entity) noexcept;
    static void ClearSelection() noexcept;
    static void SelectAllEntities() noexcept;
    static void InvertSelection() noexcept;
    static const std::vector<entt::entity>& GetSelectedEntities() noexcept;

    // Entity, group and hierarchy operations
    static entt::entity CreateEntity(const std::string& name, entt::entity parent = entt::null);
    static entt::entity CreateGroup(const std::string& name = "Group");
    static entt::entity GroupSelectedEntities(const std::string& name = "Group");
    static void UngroupEntity(entt::entity group);
    static entt::entity GetEditingGroup() noexcept;
    static void SetEditingGroup(entt::entity group) noexcept;
    static void ExitEditingGroup() noexcept;
    static entt::entity FindEnclosingGroup(entt::entity entity) noexcept;
    static entt::entity CreatePrimitive(const std::string& type);
    static void DuplicateSelectedEntities();
    static void DeleteSelectedEntities();
    static void SetParent(entt::entity child, entt::entity parent);

    // Assets, Import, Prefabs, Static Meshes and Constructs
    static bool SaveEntityAsPrefab(entt::entity entity, const std::string& path);
    static entt::entity SpawnPrefab(const std::string& path);
    static entt::entity SpawnConstruct(const std::string& path);
    static entt::entity SpawnStaticMesh(const std::string& smeshPath);
    static bool ImportGltfAsStaticMeshes(const std::string& glbPath, const std::string& targetDir = "");
    static bool SpawnGltfModel(const std::string& path);
    static bool ImportModelInteractive(const std::string& targetDir = "");

    // Undo / Redo
    static void PushUndoSnapshot();
    static void Undo();
    static void Redo();
    static bool CanUndo() noexcept;
    static bool CanRedo() noexcept;

    // Snap
    static SnapSettings& GetSnapSettings() noexcept;
    static f32 ApplySnap(f32 value, f32 step) noexcept;

    // Render stats
    static RenderStats& GetRenderStats() noexcept;

    // JSON Scenes & Runtime
    static bool SaveScene(const std::string& path);
    static bool LoadScene(const std::string& path);
    static void NewEmptyScene();
    static void LaunchRuntime();

    // Simulation (Play / Pause / Step / Stop with snapshot)
    static bool IsPlaying() noexcept;
    static bool IsPaused() noexcept;
    static void SetPlaying(bool playing) noexcept;
    static bool ConsumeStepFrameRequest() noexcept;
    static bool ConsumeStopRestoreRequest() noexcept;
    static bool ConsumeResetSceneRequest() noexcept;
    static void RestorePlaySnapshot();

    static SceneHierarchyPanel* GetSceneHierarchyPanel() noexcept;
    static InspectorPanel* GetInspectorPanel() noexcept;
    static ViewportPanel* GetViewportPanel() noexcept;
    static AssetBrowserPanel* GetAssetBrowserPanel() noexcept;
    static ConsolePanel* GetConsolePanel() noexcept;
    static ProfilerPanel* GetProfilerPanel() noexcept;
    static TimelinePanel* GetTimelinePanel() noexcept;

    static SubscriptionId Subscribe(EventType type, EventCallback callback);
    static void Unsubscribe(EventType type, SubscriptionId id) noexcept;
    static void Publish(EventType type, const EventData& data);

    static void Render() noexcept;

private:
    struct Impl;
    static std::unique_ptr<Impl> s_impl;
    static void* s_hwnd;
};

} // namespace StrataEngine
