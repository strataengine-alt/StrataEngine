#pragma once

#include "Core/PathResolver.hpp"

#include <Windows.h>
#include <commdlg.h>
#include <imgui.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace StrataEngine {

struct ProjectManifest {
    std::string name         = "MyStrataProject";
    std::string templateName = "2D / HD-2D";
    std::string startupScene = "Scenes/Main.strata.json";

    bool SaveToFile(const std::filesystem::path& path) const {
        std::error_code ec;
        if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
        nlohmann::json j = {
            {"version", 1},
            {"name", name},
            {"template", templateName},
            {"startupScene", startupScene}
        };
        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << j.dump(2);
        return true;
    }

    bool LoadFromFile(const std::filesystem::path& path) {
        std::ifstream in(path);
        if (!in.is_open()) return false;
        try {
            nlohmann::json j;
            in >> j;
            name         = j.value("name", path.stem().string());
            templateName = j.value("template", "3D");
            startupScene = j.value("startupScene", "Scenes/Main.strata.json");
            return true;
        } catch (...) {
            return false;
        }
    }
};

class ProjectManager {
public:
    static ProjectManager& Get() noexcept {
        static ProjectManager inst;
        return inst;
    }

    void LoadConfig() {
        if (loaded_) return;
        loaded_ = true;
        namespace fs = std::filesystem;
        std::error_code ec;

        const fs::path cfgPath = GetConfigPath();
        std::ifstream in(cfgPath);
        if (in.is_open()) {
            try {
                nlohmann::json j;
                in >> j;
                if (j.contains("recentScenes") && j["recentScenes"].is_array()) {
                    for (const auto& s : j["recentScenes"]) {
                        if (s.is_string() && fs::exists(fs::path(s.get<std::string>()), ec)) {
                            recentScenes_.push_back(s.get<std::string>());
                        }
                    }
                }
                if (j.contains("recentProjects") && j["recentProjects"].is_array()) {
                    for (const auto& p : j["recentProjects"]) {
                        if (p.is_string() && fs::exists(fs::path(p.get<std::string>()), ec)) {
                            recentProjects_.push_back(p.get<std::string>());
                        }
                    }
                }
            } catch (...) {}
        }

        // Auto-discover StrataMiniGame as the first starter project if present
        const fs::path miniGameProj = Core::PathResolver::GetEngineRoot() / "Content" / "Projects" / "StrataMiniGame" / "StrataMiniGame.sproject.json";
        if (fs::exists(miniGameProj, ec)) {
            AddRecentProject(miniGameProj.string(), false);
        }
    }

    void SaveConfig() const {
        nlohmann::json j = {
            {"version", 1},
            {"recentScenes", recentScenes_},
            {"recentProjects", recentProjects_}
        };
        std::ofstream out(GetConfigPath());
        if (out.is_open()) out << j.dump(2);
    }

    void AddRecentScene(const std::string& path) {
        LoadConfig();
        if (path.empty()) return;
        std::error_code ec;
        const std::string norm = std::filesystem::weakly_canonical(path, ec).generic_string();
        const std::string val  = norm.empty() ? path : norm;
        recentScenes_.erase(std::remove(recentScenes_.begin(), recentScenes_.end(), val), recentScenes_.end());
        recentScenes_.insert(recentScenes_.begin(), val);
        if (recentScenes_.size() > 10u) recentScenes_.resize(10u);
        SaveConfig();
    }

    void ClearRecentScenes() {
        recentScenes_.clear();
        SaveConfig();
    }

    void AddRecentProject(const std::string& path, bool persist = true) {
        if (path.empty()) return;
        std::error_code ec;
        const std::string norm = std::filesystem::weakly_canonical(path, ec).generic_string();
        const std::string val  = norm.empty() ? path : norm;
        recentProjects_.erase(std::remove(recentProjects_.begin(), recentProjects_.end(), val), recentProjects_.end());
        recentProjects_.insert(recentProjects_.begin(), val);
        if (recentProjects_.size() > 10u) recentProjects_.resize(10u);
        if (persist) SaveConfig();
    }

    const std::vector<std::string>& GetRecentScenes() {
        LoadConfig();
        PruneMissing(recentScenes_);
        return recentScenes_;
    }

    const std::vector<std::string>& GetRecentProjects() {
        LoadConfig();
        PruneMissing(recentProjects_);
        return recentProjects_;
    }

    const ProjectManifest& GetActiveProject() const noexcept { return activeProject_; }
    const std::string& GetActiveProjectFile() const noexcept { return activeProjectFile_; }

    bool OpenProjectFile(const std::string& projectFile, std::string& outStartupScene) {
        LoadConfig();
        namespace fs = std::filesystem;
        ProjectManifest m{};
        if (!m.LoadFromFile(projectFile)) return false;

        activeProject_     = m;
        activeProjectFile_ = projectFile;
        const fs::path projDir = fs::path(projectFile).parent_path();
        Core::PathResolver::SetActiveProjectRoot(projDir);
        AddRecentProject(projectFile);

        outStartupScene = (projDir / m.startupScene).generic_string();
        return true;
    }

    bool CreateNewProject(const std::string& projName, const std::string& parentDir, int templateIdx, std::string& outProjectFile) {
        namespace fs = std::filesystem;
        if (projName.empty() || parentDir.empty()) return false;
        std::error_code ec;
        const fs::path projDir = fs::path(parentDir) / projName;
        fs::create_directories(projDir / "Scenes", ec);
        fs::create_directories(projDir / "Content", ec);
        fs::create_directories(projDir / "Sprites", ec);
        fs::create_directories(projDir / "Materials", ec);

        const char* kTemplates[3] = { "Empty", "3D", "2D / HD-2D" };
        ProjectManifest m{};
        m.name         = projName;
        m.templateName = kTemplates[std::clamp(templateIdx, 0, 2)];
        m.startupScene = "Scenes/Main.strata.json";

        const fs::path manifestPath = projDir / (projName + ".sproject.json");
        if (!m.SaveToFile(manifestPath)) return false;

        // Write starter scene matching the selected template
        nlohmann::json scene;
        scene["version"] = 2;
        scene["name"]    = projName;
        nlohmann::json ents = nlohmann::json::array();

        // Sun + Camera for all templates
        ents.push_back({
            {"name", "SunLight"}, {"tag", "Light"}, {"visible", true},
            {"position", {8.0, 12.0, 6.0}}, {"rotation", {-0.85, 0.55, 0.0}}, {"scale", {0.3, 0.3, 0.3}},
            {"light", {{"type", 2}, {"color", {1.0, 0.96, 0.9}}, {"intensity", 2.4}, {"radius", 60.0}, {"castShadow", true}}}
        });
        ents.push_back({
            {"name", "MainCamera"}, {"tag", "Camera"}, {"visible", true},
            {"position", {0.0, 3.5, 8.0}}, {"rotation", {-0.25, 0.0, 0.0}}, {"scale", {1.0, 1.0, 1.0}},
            {"camera", {{"fov", 60.0}, {"nearPlane", 0.1}, {"farPlane", 500.0}, {"isMain", true}}}
        });

        if (templateIdx >= 1) {
            ents.push_back({
                {"name", "Floor"}, {"tag", "Environment"}, {"visible", true},
                {"position", {0.0, -0.5, 0.0}}, {"rotation", {0.0, 0.0, 0.0}}, {"scale", {24.0, 1.0, 24.0}},
                {"material", {{"albedo", {0.35, 0.38, 0.42}}, {"metallic", 0.05}, {"roughness", 0.85}}},
                {"rigidbody", {{"mass", 0.0}, {"isStatic", true}}},
                {"collider", {{"type", 0}, {"boxSize", {1.0, 1.0, 1.0}}, {"isTrigger", false}}}
            });
        }
        if (templateIdx == 1) {
            ents.push_back({
                {"name", "StarterCube"}, {"tag", "Obstacle"}, {"visible", true},
                {"position", {0.0, 0.5, 0.0}}, {"rotation", {0.0, 0.0, 0.0}}, {"scale", {1.0, 1.0, 1.0}},
                {"material", {{"albedo", {0.25, 0.65, 0.95}}, {"metallic", 0.2}, {"roughness", 0.4}}},
                {"rigidbody", {{"mass", 0.0}, {"isStatic", true}}},
                {"collider", {{"type", 0}, {"boxSize", {1.0, 1.0, 1.0}}, {"isTrigger", false}}}
            });
        } else if (templateIdx == 2) {
            ents.push_back({
                {"name", "Player"}, {"tag", "Player"}, {"visible", true},
                {"position", {0.0, 0.0, 2.0}}, {"rotation", {0.0, 0.0, 0.0}}, {"scale", {1.0, 1.0, 1.0}},
                {"sprite2D", {{"size", {1.8, 1.8}}, {"pivot", {0.5, 0.0}}, {"pixelPerfect", true}, {"billboardMode", 1}, {"litPbr", true}, {"visible", true}}},
                {"characterController", {{"enabled", true}, {"isPlayer", true}, {"moveSpeed", 6.0}, {"groundHeight", 0.0}, {"cameraMode", 1}, {"cameraDistance", 6.0}, {"cameraHeight", 2.2}}},
                {"health", {{"maxHealth", 100.0}, {"currentHealth", 100.0}}}
            });
        }

        scene["entities"] = std::move(ents);
        std::ofstream sout(projDir / "Scenes" / "Main.strata.json");
        if (sout.is_open()) sout << scene.dump(2);

        outProjectFile = manifestPath.generic_string();
        AddRecentProject(outProjectFile);
        return true;
    }

    void RenderLauncherOverlay(bool& showLauncher,
                               const std::function<void(const std::string& projectFile)>& onOpenProject,
                               const std::function<void()>& onContinueEngineRoot) {
        LoadConfig();
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->Pos);
        ImGui::SetNextWindowSize(vp->Size);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings;

        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.08f, 0.09f, 0.11f, 0.98f));
        if (ImGui::Begin("Strata Launcher", nullptr, flags)) {
            const float cardW = std::min(880.0f, vp->Size.x - 80.0f);
            const float cardH = std::min(520.0f, vp->Size.y - 80.0f);
            ImGui::SetCursorPos(ImVec2((vp->Size.x - cardW) * 0.5f, (vp->Size.y - cardH) * 0.5f));

            if (ImGui::BeginChild("LauncherCard", ImVec2(cardW, cardH), true)) {
                ImGui::TextColored(ImVec4(0.35f, 0.82f, 1.0f, 1.0f), "STRATA ENGINE  |  PROJECT LAUNCHER");
                ImGui::SameLine(cardW - 220.0f);
                if (ImGui::SmallButton("Continue without Project")) {
                    showLauncher = false;
                    if (onContinueEngineRoot) onContinueEngineRoot();
                }
                ImGui::Separator();

                const float leftW = cardW * 0.52f;
                // Left: Recent Projects + Open Project...
                if (ImGui::BeginChild("RecentProjCol", ImVec2(leftW, 0.0f), true)) {
                    ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.35f, 1.0f), "Recent Projects");
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Open Project...")) {
                        char buf[MAX_PATH] = {};
                        OPENFILENAMEA ofn{};
                        ofn.lStructSize = sizeof(ofn);
                        ofn.lpstrFilter = "Strata Project (*.sproject.json)\0*.sproject.json\0All (*.*)\0*.*\0";
                        ofn.lpstrFile   = buf;
                        ofn.nMaxFile    = MAX_PATH;
                        ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                        if (GetOpenFileNameA(&ofn)) {
                            showLauncher = false;
                            if (onOpenProject) onOpenProject(buf);
                        }
                    }
                    ImGui::Separator();

                    const auto& recents = GetRecentProjects();
                    if (recents.empty()) {
                        ImGui::TextDisabled("No recent projects yet. Create one on the right!");
                    } else {
                        for (size_t i = 0; i < recents.size(); ++i) {
                            const std::string& p = recents[i];
                            const std::string fn = std::filesystem::path(p).stem().stem().string();
                            ImGui::PushID(static_cast<int>(i));
                            if (ImGui::Button((fn + "##OpenProj").c_str(), ImVec2(-1.0f, 34.0f))) {
                                showLauncher = false;
                                if (onOpenProject) onOpenProject(p);
                            }
                            ImGui::TextDisabled("%s", p.c_str());
                            ImGui::Spacing();
                            ImGui::PopID();
                        }
                    }
                }
                ImGui::EndChild();

                ImGui::SameLine();

                // Right: New Project
                if (ImGui::BeginChild("NewProjCol", ImVec2(0.0f, 0.0f), true)) {
                    ImGui::TextColored(ImVec4(0.45f, 0.92f, 0.65f, 1.0f), "New Project");
                    ImGui::Separator();

                    if (newProjFolder_[0] == '\0') {
                        const std::string defDir = (Core::PathResolver::GetEngineRoot() / "Content" / "Projects").string();
                        std::strncpy(newProjFolder_, defDir.c_str(), sizeof(newProjFolder_) - 1);
                    }
                    ImGui::InputText("Project Name", newProjName_, sizeof(newProjName_));
                    ImGui::InputText("Folder", newProjFolder_, sizeof(newProjFolder_));
                    const char* templates[] = { "Empty", "3D", "2D / HD-2D" };
                    ImGui::Combo("Template", &newProjTemplate_, templates, 3);

                    ImGui::Spacing();
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.52f, 0.32f, 1.0f));
                    if (ImGui::Button("Create & Open Project", ImVec2(-1.0f, 36.0f))) {
                        std::string createdFile;
                        if (CreateNewProject(newProjName_, newProjFolder_, newProjTemplate_, createdFile)) {
                            showLauncher = false;
                            if (onOpenProject) onOpenProject(createdFile);
                        }
                    }
                    ImGui::PopStyleColor();
                }
                ImGui::EndChild();
            }
            ImGui::EndChild();
        }
        ImGui::End();
        ImGui::PopStyleColor();
    }

private:
    static std::filesystem::path GetConfigPath() {
        return Core::PathResolver::GetEngineRoot() / "strata_editor_config.json";
    }

    static void PruneMissing(std::vector<std::string>& list) {
        std::error_code ec;
        list.erase(std::remove_if(list.begin(), list.end(), [&](const std::string& p) {
            return p.empty() || !std::filesystem::exists(std::filesystem::path(p), ec);
        }), list.end());
    }

    bool                     loaded_ = false;
    std::vector<std::string> recentScenes_;
    std::vector<std::string> recentProjects_;
    ProjectManifest          activeProject_;
    std::string              activeProjectFile_;

    char newProjName_[128]   = "MyNewGame";
    char newProjFolder_[260] = {};
    int  newProjTemplate_    = 2; // 2D / HD-2D default
};

} // namespace StrataEngine
