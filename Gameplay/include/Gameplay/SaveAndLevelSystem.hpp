#pragma once

#include "Core/ECS.hpp"
#include "Core/Types.hpp"
#include "Core/UIWidgetAsset.hpp"

#include <nlohmann/json.hpp>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace StrataEngine::Gameplay {

struct LevelRequest {
    std::string pendingLevelPath;

    static LevelRequest& Get() noexcept {
        static LevelRequest inst;
        return inst;
    }

    void OpenLevel(const std::string& path) {
        pendingLevelPath = path;
    }
};

class SaveGameSystem {
public:
    static std::filesystem::path GetSavesDir(const std::string& projectName) {
        namespace fs = std::filesystem;
        const char* appData = std::getenv("APPDATA");
        fs::path base = appData ? (fs::path(appData) / "StrataEngine") : fs::current_path();
        std::string safe = projectName.empty() ? "StrataGame" : projectName;
        for (char& c : safe) {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) c = '_';
        }
        return base / safe / "Saves";
    }

    static bool SaveSlot(
        entt::registry* reg,
        const std::string& projectName,
        const std::string& slotName,
        const std::string& currentScene = {})
    {
        if (!reg) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path dir = GetSavesDir(projectName);
        fs::create_directories(dir, ec);
        const fs::path path = dir / ((slotName.empty() ? "slot1" : slotName) + ".sav.json");

        nlohmann::json j;
        j["version"]       = 1;
        j["scene"]         = currentScene;
        j["objectiveText"] = UI::RuntimeUIState::Get().objectiveText;

        nlohmann::json ents = nlohmann::json::array();
        for (auto [e, tr] : reg->view<TransformComponent>().each()) {
            const bool interesting = reg->all_of<CharacterControllerComponent>(e) ||
                                     reg->all_of<HealthComponent>(e) ||
                                     reg->all_of<AIAgentComponent>(e);
            if (!interesting) continue;

            std::string name;
            if (const auto* tag = reg->try_get<TagComponent>(e)) name = tag->name;
            if (name.empty()) continue;

            nlohmann::json ej;
            ej["name"]     = name;
            ej["position"] = { tr.position.x, tr.position.y, tr.position.z };
            ej["rotation"] = { tr.rotation.x, tr.rotation.y, tr.rotation.z };
            if (const auto* hp = reg->try_get<HealthComponent>(e)) {
                ej["health"]    = hp->currentHealth;
                ej["maxHealth"] = hp->maxHealth;
                ej["isDead"]    = hp->isDead;
            }
            ents.push_back(std::move(ej));
        }
        j["entities"] = std::move(ents);

        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << j.dump(2);
        UI::RuntimeUIState::Get().ShowToast("Game Saved (" + slotName + ")");
        return true;
    }

    static bool LoadSlot(
        entt::registry* reg,
        const std::string& projectName,
        const std::string& slotName,
        std::string* outSceneToLoad = nullptr)
    {
        if (!reg) return false;
        const auto path = GetSavesDir(projectName) / ((slotName.empty() ? "slot1" : slotName) + ".sav.json");
        std::ifstream in(path);
        if (!in.is_open()) {
            UI::RuntimeUIState::Get().ShowToast("No Save Found (" + slotName + ")");
            return false;
        }
        try {
            nlohmann::json j;
            in >> j;
            if (outSceneToLoad) *outSceneToLoad = j.value("scene", std::string{});
            if (j.contains("objectiveText")) {
                UI::RuntimeUIState::Get().objectiveText = j.value("objectiveText", std::string{});
            }
            if (j.contains("entities") && j["entities"].is_array()) {
                for (const auto& ej : j["entities"]) {
                    const std::string name = ej.value("name", "");
                    if (name.empty()) continue;
                    for (auto [e, tag, tr] : reg->view<TagComponent, TransformComponent>().each()) {
                        if (tag.name != name) continue;
                        if (ej.contains("position") && ej["position"].size() == 3)
                            tr.position = Vec3(ej["position"][0], ej["position"][1], ej["position"][2]);
                        if (ej.contains("rotation") && ej["rotation"].size() == 3)
                            tr.rotation = Vec3(ej["rotation"][0], ej["rotation"][1], ej["rotation"][2]);
                        tr.shadowCacheDirty = true;
                        if (auto* hp = reg->try_get<HealthComponent>(e); hp && ej.contains("health")) {
                            hp->currentHealth = ej.value("health", hp->maxHealth);
                            hp->maxHealth     = ej.value("maxHealth", hp->maxHealth);
                            hp->isDead        = ej.value("isDead", false);
                        }
                        break;
                    }
                }
            }
            UI::RuntimeUIState::Get().ShowToast("Game Loaded (" + slotName + ")");
            return true;
        } catch (...) {
            return false;
        }
    }
};

} // namespace StrataEngine::Gameplay
