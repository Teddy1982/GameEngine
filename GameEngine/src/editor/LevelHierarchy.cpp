#include "LevelHierarchy.h"
#include "imgui.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

#include "User_interface_globals.h"
#include "../tools/Logger.h"

void LevelHierarchy::addLevel(Level level) {
    static std::uint64_t nextId = 1;

    if (level.level) {
        level.name = std::filesystem::path(level.level->getLevelFileNamePath()).stem().string();
    }

    level.level->id = nextId;
    level.id = nextId++;
    levels.push_back(std::move(level));
}

void LevelHierarchy::createFrame() {
    static char renameBuffer[128] = "";

    // Auswahl und Umbenennen an stabile IDs binden.
    static std::uint64_t selectedId = 0;
    static std::uint64_t renameId = 0;

    if (selectedIndex == -1) {
        selectedId = 0;
    }

    bool openRenamePopup = false;

    std::uint64_t pendingDeleteId = 0;
    pendingCloneId = 0;
    std::uint64_t pendingDragSource = 0;
    std::uint64_t pendingDragTarget = 0;

    auto findObject = [&](std::uint64_t id) {
        return std::find_if(
            levels.begin(),
            levels.end(),
            [id](const Level& object) {
                return object.id == id;
            }
        );
        };

    // Der aktuelle Index wird gesucht, nicht dauerhaft gespeichert.
    auto findLevelIndex = [&](const Level& object) -> int {
        if (!modInstCamData || !object.level) {
            return -1;
        }

        const auto& levels = modInstCamData->micLevels;

        const auto it = std::find(
            levels.begin(),
            levels.end(),
            object.level
        );

        if (it == levels.end()) {
            return -1;
        }

        return static_cast<int>(
            std::distance(levels.begin(), it)
            );
        };

    auto selectObject = [&](const Level& object) {
        selectedId = object.id;

        inspectorWindow.setData(object.name, object.fileType);

        if (modInstCamData) {
            modInstCamData->micSelectedLevel =
                findLevelIndex(object);
        }
        };

    ImGui::Begin("Hierarchy");
    ImGui::BeginChild("##HierarchyChild");

    ImGui::Text("Levels");
    ImGui::Separator();

    for (std::size_t i = 0; i < levels.size(); ++i) {
        const auto& object = levels[i];

        const std::string label =
            "(" + std::to_string(i) + "): " + object.name +
            "###Level_" + std::to_string(object.id);

        if (ImGui::Selectable(
            label.c_str(),
            selectedId == object.id)) {
            selectedIndex = static_cast<int>(i);
            selectObject(object);
        }
        if (selectedIndex == i) selectedId = object.id;

        if (ImGui::BeginDragDropSource()) {
            const std::uint64_t sourceId = object.id;

            ImGui::SetDragDropPayload(
                "HIERARCHY_ITEM###LevelItem",
                &sourceId,
                sizeof(sourceId)
            );

            ImGui::Text("%s", object.name.c_str());
            ImGui::EndDragDropSource();
        }

        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload =
                ImGui::AcceptDragDropPayload("HIERARCHY_ITEM###LevelItem")) {

                if (payload->DataSize ==
                    static_cast<int>(sizeof(std::uint64_t))) {

                    std::memcpy(
                        &pendingDragSource,
                        payload->Data,
                        sizeof(pendingDragSource)
                    );

                    pendingDragTarget = object.id;
                }
            }

            ImGui::EndDragDropTarget();
        }

        if (ImGui::BeginPopupContextItem()) {
            selectObject(object);

            if (ImGui::MenuItem("Umbenennen")) {
                std::snprintf(
                    renameBuffer,
                    sizeof(renameBuffer),
                    "%s",
                    object.name.c_str()
                );

                renameId = object.id;
                openRenamePopup = true;
            }

            if (ImGui::MenuItem("Loeschen###LevelDelete")) {
                pendingDeleteId = object.id;
            }

            ImGui::EndPopup();
        }
    }

    ImGui::Text("");
    ImGui::Separator();

    // Löschen nach der Darstellung.
    if (pendingDeleteId != 0) {
        auto object = findObject(pendingDeleteId);

        if (!modInstCamData ||
            !modInstCamData->micLevelDeleteCallbackFunction) {

            Logger::log(
                1,
                "LevelHierarchy: delete callback is not initialized\n"
            );
        }
        else if (object != levels.end()) {
            if (findLevelIndex(*object) < 0) {
                Logger::log(
                    1,
                    "LevelHierarchy: level no longer exists\n"
                );
            }
            else {
                // Kopie behalten, während der Callback den Vektor verändert.
                auto level = object->level;

                modInstCamData->micLevelDeleteCallbackFunction(
                    level->getLevelFileName()
                );

                const auto& modLevels =
                    modInstCamData->micLevels;

                const bool removed =
                    std::find(
                        modLevels.begin(),
                        modLevels.end(),
                        level
                    ) == modLevels.end();

                if (removed) {
                    if (selectedId == pendingDeleteId) {
                        levels.erase(object);

                        selectedIndex = -1;
                        inspectorWindow.setData("", FileType::UNDEFINED);
                    }
                    if (renameId == pendingDeleteId) {
                        renameId = 0;
                    }
                }
                else {
                    Logger::log(
                        1,
                        "LevelHierarchy: callback did not remove level\n"
                    );
                }
            }
        }
    }

    // Drag-and-drop verändert nur die Hierarchiereihenfolge.
    if (pendingDragSource != 0 &&
        pendingDragTarget != 0 &&
        pendingDragSource != pendingDragTarget) {

        auto source = findObject(pendingDragSource);
        auto target = findObject(pendingDragTarget);

        if (source != levels.end() &&
            target != levels.end()) {

            const auto sourceIndex =
                std::distance(levels.begin(), source);

            auto targetIndex =
                std::distance(levels.begin(), target);

            Level item = std::move(*source);
            levels.erase(source);

            if (sourceIndex < targetIndex) {
                --targetIndex;
            }

            // Einfügen vor dem Zielobjekt.
            levels.insert(
                levels.begin() + targetIndex,
                std::move(item)
            );
        }
    }

    // Renderer-Auswahl nach Änderungen am Instanzvektor nachführen.
    if (modInstCamData) {
        const auto selected = findObject(selectedId);
        selectedIndex = selected == levels.end() ? -1 : static_cast<int>(selected - levels.begin());

        modInstCamData->micSelectedLevel =
            (isHighlighting && selected != levels.end())
            ? findLevelIndex(*selected)
            : -1;
    }

    constexpr const char* renamePopup = "Umbenennen###LevelRename";

    if (openRenamePopup) {
        ImGui::OpenPopup(renamePopup);
    }

    if (ImGui::BeginPopupModal(
        renamePopup,
        nullptr,
        ImGuiWindowFlags_AlwaysAutoResize)) {

        ImGui::Text("Neuen Namen eingeben:");
        ImGui::InputText(
            "##Name",
            renameBuffer,
            sizeof(renameBuffer)
        );

        ImGui::Separator();

        if (ImGui::Button("OK")) {
            const auto object = findObject(renameId);

            if (object != levels.end()) {
                object->name = renameBuffer;

                if (selectedId == object->id) {
                    inspectorWindow.setData(object->name, object->fileType);
                }
            }

            renameId = 0;
            ImGui::CloseCurrentPopup();
        }

        ImGui::SameLine();

        if (ImGui::Button("Abbrechen")) {
            renameId = 0;
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }

    ImGui::EndChild();
    ImGui::End();
}
