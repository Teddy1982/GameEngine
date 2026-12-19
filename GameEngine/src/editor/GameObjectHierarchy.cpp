#include "GameObjectHierarchy.h"
#include "imgui.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

#include "User_interface_globals.h"
#include "../model/AssimpInstance.h"
#include "../tools/Logger.h"

void GameObjectHierarchy::addGameObject(GameObject gameObject) {
    static std::uint64_t nextId = 1;

    gameObject.instance->id = nextId;
    gameObject.id = nextId++;
    gameObjects.push_back(std::move(gameObject));
}

void GameObjectHierarchy::removeModelObjects(const std::shared_ptr<AssimpModel>& model) {
    std::erase_if(removedModelObjects, [](const auto& entry) { return entry.instance.expired(); });
    const bool hadSelection = selectedIndex >= 0 && static_cast<std::size_t>(selectedIndex) < gameObjects.size();
    const auto selectedId = hadSelection ? gameObjects[selectedIndex].id : 0;

    std::size_t originalIndex = 0;
    std::erase_if(gameObjects, [&](const GameObject& object) {
        const auto index = originalIndex++;
        if (!object.instance || object.instance->getModel() != model) return false;
        if (pendingCloneId == object.id) pendingCloneId = 0;
        removedModelObjects.push_back({object.instance, {object.name, object.id, object.fileType}, index});
        return true;
    });

    const auto selected = std::find_if(gameObjects.begin(), gameObjects.end(),
        [selectedId](const auto& object) { return selectedId != 0 && object.id == selectedId; });
    selectedIndex = selected == gameObjects.end() ? -1 : static_cast<int>(selected - gameObjects.begin());
    if (hadSelection && selectedIndex == -1) inspectorWindow.setData("", FileType::UNDEFINED);
}

void GameObjectHierarchy::restoreModelObjects() {
    if (!modInstCamData || removedModelObjects.empty()) return;

    const auto& instances = modInstCamData->micAssimpInstances;
    bool restored = false;
    std::erase_if(removedModelObjects, [&](const RemovedModelObject& entry) {
        auto instance = entry.instance.lock();
        if (!instance) return true;
        if (std::find(instances.begin(), instances.end(), instance) == instances.end()) return false;

        auto object = entry.object;
        object.instance = std::move(instance);
        const auto index = std::min(entry.index, gameObjects.size());
        gameObjects.insert(gameObjects.begin() + index, std::move(object));
        restored = true;
        return true;
    });
    if (!restored) return;

    const int index = modInstCamData->micSelectedInstance;
    const auto instance = index > 0 && static_cast<std::size_t>(index) < instances.size() ? instances[index] : nullptr;
    const auto selected = std::find_if(gameObjects.begin(), gameObjects.end(),
        [&instance](const auto& object) { return instance && object.instance == instance; });
    selectedIndex = selected == gameObjects.end() ? -1 : static_cast<int>(selected - gameObjects.begin());
    if (selectedIndex != -1) inspectorWindow.setData(selected->name, selected->fileType);
}

std::size_t GameObjectHierarchy::cloneGameObject(
    std::uint64_t sourceId,
    std::size_t count
) {
    if (count == 0 ||
        !modInstCamData ||
        !modInstCamData->micInstanceCloneCallbackFunction) {
        return 0;
    }

    const auto sourceIt = std::find_if(
        gameObjects.begin(),
        gameObjects.end(),
        [sourceId](const GameObject& object) {
            return object.id == sourceId;
        }
    );

    if (sourceIt == gameObjects.end() || !sourceIt->instance) {
        Logger::log(1, "gameObjectsHierarchy: source GameObject not found\n");
        return 0;
    }

    // Vor dem Hinzuf�gen kopieren, da gameObjects dadurch wachsen kann.
    const GameObject source = *sourceIt;

    const auto& currentInstances = modInstCamData->micAssimpInstances;
    if (std::find(
        currentInstances.begin(),
        currentInstances.end(),
        source.instance
    ) == currentInstances.end()) {
        Logger::log(1, "HierarchyWindow: source instance no longer exists\n");
        return 0;
    }

    std::size_t createdCount = 0;

    for (std::size_t i = 0; i < count; ++i) {
        // Der Callback legt die Kopie an und w�hlt sie aus.
        modInstCamData->micInstanceCloneCallbackFunction(source.instance);

        const int newIndex = modInstCamData->micSelectedInstance;
        const auto& instances = modInstCamData->micAssimpInstances;

        if (newIndex < 0 ||
            static_cast<std::size_t>(newIndex) >= instances.size()) {
            Logger::log(1, "HierarchyWindow: clone callback selected an invalid instance\n");
            continue;
        }

        const auto newInstance =
            instances[static_cast<std::size_t>(newIndex)];

        if (!newInstance || newInstance == source.instance) {
            Logger::log(1, "HierarchyWindow: clone callback did not create a new instance\n");
            continue;
        }

        GameObject clone = source;
        clone.instance = newInstance;
        clone.name = source.name;

        addGameObject(std::move(clone));
        ++createdCount;
    }

    return createdCount;
}

void GameObjectHierarchy::createFrame(bool allowEditing) {
    static char renameBuffer[128] = "";

    // Auswahl und Umbenennen an stabile IDs binden.
    static std::uint64_t renameId = 0;
    std::uint64_t selectedId = selectedIndex >= 0 &&
        static_cast<std::size_t>(selectedIndex) < gameObjects.size()
        ? gameObjects[selectedIndex].id : 0;
    if (!allowEditing && modInstCamData) {
        const auto& instances = modInstCamData->micAssimpInstances;
        const int index = modInstCamData->micSelectedInstance;
        const auto controlled = index > 0 && static_cast<std::size_t>(index) < instances.size()
            ? instances[index] : nullptr;
        const auto object = std::find_if(gameObjects.begin(), gameObjects.end(), [&](const GameObject& entry) {
            return controlled && entry.instance == controlled;
        });
        selectedId = object == gameObjects.end() ? 0 : object->id;
    }

    bool selectionChanged = false;
    bool openRenamePopup = false;

    std::uint64_t pendingDeleteId = 0;
    pendingCloneId = 0;
    std::uint64_t pendingDragSource = 0;
    std::uint64_t pendingDragTarget = 0;

    auto findObject = [&](std::uint64_t id) {
        return std::find_if(
            gameObjects.begin(),
            gameObjects.end(),
            [id](const GameObject& object) {
                return object.id == id;
            }
        );
        };

    // Der aktuelle Index wird gesucht, nicht dauerhaft gespeichert.
    auto findInstanceIndex = [&](const GameObject& object) -> int {
        if (!modInstCamData || !object.instance) {
            return -1;
        }

        const auto& instances = modInstCamData->micAssimpInstances;

        const auto it = std::find(
            instances.begin(),
            instances.end(),
            object.instance
        );

        if (it == instances.end()) {
            return -1;
        }

        return static_cast<int>(
            std::distance(instances.begin(), it)
            );
        };

    ImGui::Begin("Hierarchy");
    ImGui::BeginChild("##HierarchyChild");

    ImGui::TextUnformatted("GameObjects");
    ImGui::Separator();
    if (!allowEditing && modInstCamData &&
        ImGui::Selectable("No controlled instance", modInstCamData->micSelectedInstance <= 0)) {
        selectedId = 0;
        selectionChanged = true;
    }

    for (std::size_t i = 0; i < gameObjects.size(); ++i) {
        const auto& object = gameObjects[i];

        const std::string label =
            "(" + std::to_string(i) + "): " + object.name +
            "###GameObject_" + std::to_string(object.id);

        if (ImGui::Selectable(
            label.c_str(),
            selectedId == object.id)) {
            selectedId = object.id;
            selectionChanged = true;
        }

        if (selectedId == object.id) {
            inspectorWindow.setData(object.name, object.fileType);
        }

        if (!allowEditing) continue;

        if (ImGui::BeginDragDropSource()) {
            const std::uint64_t sourceId = object.id;

            ImGui::SetDragDropPayload(
                "HIERARCHY_ITEM",
                &sourceId,
                sizeof(sourceId)
            );

            ImGui::Text("%s", object.name.c_str());
            ImGui::EndDragDropSource();
        }

        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload =
                ImGui::AcceptDragDropPayload("HIERARCHY_ITEM")) {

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
            selectedId = object.id;
            inspectorWindow.setData(object.name, object.fileType);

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

            if (ImGui::MenuItem("Duplizieren")) {
                pendingCloneId = object.id;
            }

            if (ImGui::MenuItem("Loeschen")) {
                pendingDeleteId = object.id;
            }

            ImGui::EndPopup();
        }
    }

    // L�schen nach der Darstellung.
    if (pendingDeleteId != 0) {
        auto object = findObject(pendingDeleteId);

        if (!modInstCamData ||
            !modInstCamData->micInstanceDeleteCallbackFunction) {

            Logger::log(
                1,
                "HierarchyWindow: delete callback is not initialized\n"
            );
        }
        else if (object != gameObjects.end()) {
            if (findInstanceIndex(*object) < 0) {
                Logger::log(
                    1,
                    "HierarchyWindow: instance no longer exists\n"
                );
            }
            else {
                // Kopie behalten, w�hrend der Callback den Vektor ver�ndert.
                auto instance = object->instance;

                modInstCamData->micInstanceDeleteCallbackFunction(
                    instance,
                    true
                );

                const auto& instances =
                    modInstCamData->micAssimpInstances;

                const bool removed =
                    std::find(
                        instances.begin(),
                        instances.end(),
                        instance
                    ) == instances.end();

                if (removed) {
                    const auto model = object->instance->getModel();
                    const std::string modelPath = model->getModelFileName();

                    const bool modelStillUsed = std::any_of(
                        instances.begin(),
                        instances.end(),
                        [&model](const auto& remainingInstance) {
                            return remainingInstance &&
                                remainingInstance->getModel() == model;
                        }
                    );

                    const bool removedSelectedObject = selectedId == pendingDeleteId;

                    gameObjects.erase(object);

                    if (removedSelectedObject) {
                        selectedId = 0;
                        selectedIndex = -1;
                        inspectorWindow.setData("", FileType::UNDEFINED);
                    }
                    else if (selectedId != 0) {
                        const auto selectedObject = std::find_if(
                            gameObjects.begin(),
                            gameObjects.end(),
                            [selectedId](const GameObject& gameObject) {
                                return gameObject.id == selectedId;
                            }
                        );

                        selectedIndex = selectedObject == gameObjects.end()
                            ? -1
                            : static_cast<int>(selectedObject - gameObjects.begin());
                    }

                    if (renameId == pendingDeleteId) {
                        renameId = 0;
                    }

                    if (!modelStillUsed) {
                        modInstCamData->micModelDeleteCallbackFunction(modelPath, true);
                    }
                }
                else {
                    Logger::log(
                        1,
                        "HierarchyWindow: callback did not remove instance\n"
                    );
                }
            }
        }
    }

    if (pendingCloneId != 0) {
        cloneGameObject(pendingCloneId, 1);
    }

    // Drag-and-drop ver�ndert nur die Hierarchiereihenfolge.
    if (pendingDragSource != 0 &&
        pendingDragTarget != 0 &&
        pendingDragSource != pendingDragTarget) {

        auto source = findObject(pendingDragSource);
        auto target = findObject(pendingDragTarget);

        if (source != gameObjects.end() &&
            target != gameObjects.end()) {

            const auto sourceIndex =
                std::distance(gameObjects.begin(), source);

            auto targetIndex =
                std::distance(gameObjects.begin(), target);

            GameObject item = std::move(*source);
            gameObjects.erase(source);

            if (sourceIndex < targetIndex) {
                --targetIndex;
            }

            // Einf�gen vor dem Zielobjekt.
            gameObjects.insert(
                gameObjects.begin() + targetIndex,
                std::move(item)
            );
        }
    }

    // Renderer-Auswahl nach �nderungen am Instanzvektor nachf�hren.
    const auto selected = findObject(selectedId);
    selectedIndex = selected == gameObjects.end()
        ? -1
        : static_cast<int>(selected - gameObjects.begin());
    if (modInstCamData && (allowEditing || selectionChanged)) {
        modInstCamData->micSelectedInstance =
            selected != gameObjects.end() ? std::max(0, findInstanceIndex(*selected)) : 0;
    }

    if (openRenamePopup) {
        ImGui::OpenPopup("Umbenennen");
    }

    if (allowEditing && ImGui::BeginPopupModal(
        "Umbenennen",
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

            if (object != gameObjects.end()) {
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
    ImGui::Text("");
    ImGui::Separator();
    ImGui::EndChild();
    ImGui::End();
}
