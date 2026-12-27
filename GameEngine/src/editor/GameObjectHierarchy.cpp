#include "GameUIEditor.h"
#include "GameObjectHierarchy.h"
#include "ScriptComponentEdits.h"
#include "imgui.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

#include "User_interface_globals.h"
#include "../model/AssimpInstance.h"
#include "../model/AssimpSettingsContainer.h"
#include "../scripting/ProjectScripts.h"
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

void GameObjectHierarchy::retainRemovedInstance(const std::shared_ptr<AssimpInstance>& instance) {
    const auto it = std::ranges::find_if(gameObjects, [&](const auto& object) { return object.instance == instance; });
    if (it == gameObjects.end()) return;
    std::erase_if(removedModelObjects, [](const auto& entry) { return entry.instance.expired(); });
    const auto index = static_cast<std::size_t>(it - gameObjects.begin());
    if (selectedIndex == static_cast<int>(index)) {
        selectedIndex = -1;
        inspectorWindow.setData("", FileType::UNDEFINED);
    } else if (selectedIndex > static_cast<int>(index)) --selectedIndex;
    removedModelObjects.push_back({instance, {it->name, it->id, it->fileType}, index});
    gameObjects.erase(it);
}

void GameObjectHierarchy::restoreModelObjects() {
    if (!modInstCamData) return;

    const auto& instances = modInstCamData->micAssimpInstances;
    std::vector<std::pair<std::size_t, GameObject>> restored;
    std::erase_if(removedModelObjects, [&](const RemovedModelObject& entry) {
        auto instance = entry.instance.lock();
        if (!instance) return true;
        if (std::find(instances.begin(), instances.end(), instance) == instances.end()) return false;
        auto object = entry.object;
        object.instance = std::move(instance);
        restored.emplace_back(entry.index, std::move(object));
        return true;
    });
    // Grouped Undo removes objects back-to-front. Restore by their original row positions.
    std::stable_sort(restored.begin(), restored.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [originalIndex, object] : restored) {
        const auto index = std::min(originalIndex, gameObjects.size());
        gameObjects.insert(gameObjects.begin() + index, std::move(object));
    }

    const int index = modInstCamData->micSelectedInstance;
    const auto instance = index > 0 && static_cast<std::size_t>(index) < instances.size() ? instances[index] : nullptr;
    const auto selected = std::find_if(gameObjects.begin(), gameObjects.end(),
        [&instance](const auto& object) { return instance && object.instance == instance; });
    selectedIndex = selected == gameObjects.end() ? -1 : static_cast<int>(selected - gameObjects.begin());
    if (selectedIndex != -1) inspectorWindow.setData(selected->name, selected->fileType);
    else inspectorWindow.setData("", FileType::UNDEFINED);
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

std::uint64_t GameObjectHierarchy::decodeDrag(const void* data, int size) const {
    if (!modInstCamData) return 0;
    const auto* project = modInstCamData->micProjectScripts;
    return scripting::editor::DecodeHierarchyDrag(data, size, modInstCamData->micSceneRevision,
        project ? project->ProjectRevision() : 0);
}

std::shared_ptr<AssimpInstance> GameObjectHierarchy::resolveDraggedObject(const void* data, int size) const {
    const auto id = decodeDrag(data, size);
    if (!id) return {};
    const auto row = std::ranges::find(gameObjects, id, &GameObject::id);
    if (row == gameObjects.end() || !row->instance || row->instance->getSceneObjectId().empty()) return {};
    const auto& instances = modInstCamData->micAssimpInstances;
    return std::ranges::find(instances, row->instance) != instances.end() ? row->instance : nullptr;
}

bool GameObjectHierarchy::canSetParent(const AssimpInstance& child, std::string_view parent) const {
    if (!modInstCamData) return false;
    const auto& instances = modInstCamData->micAssimpInstances;
    std::vector<scene_object_ids::Link> graph;
    std::size_t index = instances.size();
    graph.reserve(instances.size());
    for (const auto& item : instances) {
        if (item.get() == &child) index = graph.size();
        graph.push_back(item ? scene_object_ids::Link{item->getSceneObjectId(), item->getSceneParentId(), item->supportsAuthoredParenting()}
                             : scene_object_ids::Link{});
    }
    return scene_object_ids::CanReparent(std::move(graph), index, parent);
}

bool GameObjectHierarchy::setParent(const std::shared_ptr<AssimpInstance>& child, std::string_view parent) {
    if (!child || !modInstCamData || !modInstCamData->micSettingsContainer || !canSetParent(*child, parent)) return false;
    const auto before = child->getInstanceSettings();
    auto after = before;
    after.isSceneParentId = parent;
    child->setInstanceSettings(after);
    modInstCamData->micSettingsContainer->applyEditInstanceSettings(child, after, before);
    modInstCamData->micSetConfigDirtyCallbackFunction(true);
    return true;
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
    bool openRenamePopup = false, openPrefabPopup = false;

    std::uint64_t pendingDeleteId = 0;
    pendingCloneId = 0;
    std::uint64_t pendingDragSource = 0;
    std::uint64_t pendingDragTarget = 0; // Zero denotes the scene root.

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

    if (modInstCamData) {
        game_ui::DrawHierarchy(*modInstCamData, allowEditing);
        ImGui::Separator();
    }
    ImGui::TextUnformatted("GameObjects");
    if (allowEditing && modInstCamData && modInstCamData->micQueueEditorPrefab && modInstCamData->micProjectScripts) {
        ImGui::Selectable("Drop prefab here##instantiate", false);
        if (ImGui::BeginDragDropTarget()) {
            const auto* payload = ImGui::GetDragDropPayload();
            if (payload && payload->IsDataType(scripting::editor::AssetDragType)) {
                const auto path = scripting::editor::DecodeAssetDrag(payload->Data, payload->DataSize,
                    modInstCamData->micProjectScripts->ProjectRevision());
                const auto ref = scripting::editor::FromAssetPath<scripting::PrefabReference>(path);
                if (ref && ImGui::AcceptDragDropPayload(scripting::editor::AssetDragType))
                    modInstCamData->micQueueEditorPrefab(ref->path);
            }
            ImGui::EndDragDropTarget();
        }
        if (!modInstCamData->micEditorPrefabStatus.empty()) {
            if (modInstCamData->micEditorPrefabFailed) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, .55f, .35f, 1));
            ImGui::TextWrapped("%s", modInstCamData->micEditorPrefabStatus.c_str());
            if (modInstCamData->micEditorPrefabFailed) ImGui::PopStyleColor();
        }
    }
    if (allowEditing) {
        ImGui::Selectable("Drop object here to make it a root##detach", false);
        if (ImGui::BeginDragDropTarget()) {
            if (const auto* payload = ImGui::AcceptDragDropPayload(scripting::editor::HierarchyDragType)) {
                pendingDragSource = decodeDrag(payload->Data, payload->DataSize);
                pendingDragTarget = 0;
            }
            ImGui::EndDragDropTarget();
        }
    }
    ImGui::Separator();
    if (!allowEditing && modInstCamData &&
        ImGui::Selectable("No controlled instance", modInstCamData->micSelectedInstance <= 0)) {
        selectedId = 0;
        selectionChanged = true;
    }

    std::vector<scene_object_ids::Link> graph;
    graph.reserve(gameObjects.size());
    for (const auto& entry : gameObjects) {
        const auto& item = entry.instance;
        graph.push_back(item ? scene_object_ids::Link{item->getSceneObjectId(), item->getSceneParentId(), item->supportsAuthoredParenting()}
                             : scene_object_ids::Link{});
    }
    const auto parents = scene_object_ids::ResolveParents(graph);
    std::vector<std::vector<std::size_t>> children(graph.size());
    for (std::size_t i = 0; i < parents.size(); ++i)
        if (parents[i]) children[*parents[i]].push_back(i);

    const auto drawRow = [&](std::size_t i) {
        const auto& object = gameObjects[i];
        const auto id = std::to_string(object.id);
        auto flags = ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_OpenOnArrow |
            ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (children[i].empty()) flags |= ImGuiTreeNodeFlags_Leaf;
        if (selectedId == object.id) flags |= ImGuiTreeNodeFlags_Selected;
        const bool open = ImGui::TreeNodeEx(id.c_str(), flags, "(%zu): %s", i, object.name.c_str());
        // A drag must leave the Inspector on its original destination object.
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
            clickCandidate = object.id;
        if (clickCandidate == object.id && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
            ImGui::IsItemHovered() && !ImGui::GetDragDropPayload()) {
            selectedId = object.id;
            if (modInstCamData) modInstCamData->micSelectedGameUI.clear();
            selectionChanged = true;
        }

        if (selectedId == object.id) {
            inspectorWindow.setData(object.name, object.fileType);
        }

        if (!allowEditing) return open;

        if (modInstCamData && ImGui::BeginDragDropSource()) {
            clickCandidate = 0;
            const auto* project = modInstCamData->micProjectScripts;
            const scripting::editor::HierarchyDragPayload source{object.id, modInstCamData->micSceneRevision,
                project ? project->ProjectRevision() : 0};
            // Keep the originating revisions, even if a scene/project change occurs mid-drag.
            ImGui::SetDragDropPayload(scripting::editor::HierarchyDragType, &source, sizeof(source), ImGuiCond_Once);

            ImGui::Text("%s", object.name.c_str());
            ImGui::EndDragDropSource();
        }

        if (ImGui::BeginDragDropTarget()) {
            if (const auto* payload = ImGui::AcceptDragDropPayload(scripting::editor::HierarchyDragType)) {
                pendingDragSource = decodeDrag(payload->Data, payload->DataSize);
                pendingDragTarget = object.id;
            }

            ImGui::EndDragDropTarget();
        }

        if (ImGui::BeginPopupContextItem()) {
            selectedId = object.id;
            inspectorWindow.setData(object.name, object.fileType);

            if (ImGui::MenuItem("Rename")) {
                std::snprintf(
                    renameBuffer,
                    sizeof(renameBuffer),
                    "%s",
                    object.name.c_str()
                );

                renameId = object.id;
                openRenamePopup = true;
            }

            if (ImGui::MenuItem("Duplicate")) {
                pendingCloneId = object.id;
            }

            if (modInstCamData && modInstCamData->micProjectScripts && !modInstCamData->micProjectScripts->Name().empty() &&
                ImGui::MenuItem("Create Prefab from GameObject...")) {
                prefabSourceId = object.id;
                prefabProjectRevision = modInstCamData->micProjectScripts->ProjectRevision();
                prefabSceneRevision = modInstCamData->micSceneRevision;
                prefabIncludeChildren = false;
                prefabFile.fill(0);
                prefabCreateFailed = false;
                openPrefabPopup = true;
            }
            if (const auto& link = object.instance->getPrefabLink();
                link && modInstCamData && modInstCamData->micQueuePrefabLinkEdit) {
                using Edit = ModelInstanceCamData::PrefabLinkEdit;
                if (ImGui::BeginMenu("Prefab Instance")) {
                    ImGui::TextDisabled("%s: %s", link->project.c_str(), link->reference.c_str());
                    const auto* project = modInstCamData->micProjectScripts;
                    const bool sameProject = project && project->Name() == link->project;
                    if (ImGui::BeginMenu(link->IsTree() ? "Apply Prefab Tree Settings..." : "Apply Prefab Settings...", sameProject)) {
                        ImGui::TextWrapped("%s", link->IsTree()
                            ? "Overwrites supported settings for every member in the source prefab. Scene Undo cannot revert this file edit."
                            : "Overwrites settings in the source prefab. Scene Undo cannot revert this file edit.");
                        if (ImGui::MenuItem(link->IsTree() ? "Overwrite Prefab Tree Settings" : "Overwrite Prefab Settings"))
                            modInstCamData->micQueuePrefabLinkEdit(object.instance, Edit::ApplySettings);
                        ImGui::EndMenu();
                    }
                    if (ImGui::MenuItem(link->IsTree() ? "Revert Prefab Tree Settings" : "Revert Prefab Settings", nullptr, false, sameProject))
                        modInstCamData->micQueuePrefabLinkEdit(object.instance, Edit::RevertSettings);
                    if (link->IsTree() && ImGui::MenuItem("Restore Prefab Tree Parenting", nullptr, false, sameProject))
                        modInstCamData->micQueuePrefabLinkEdit(object.instance, Edit::RestoreTreeParents);
                    if (ImGui::MenuItem(link->IsTree() ? "Unpack Prefab Tree" : "Unpack Prefab"))
                        modInstCamData->micQueuePrefabLinkEdit(object.instance, Edit::Unpack);
                    ImGui::EndMenu();
                }
            }
            inspectorWindow.drawScriptContextActions(object);

            if (ImGui::MenuItem("Delete")) {
                pendingDeleteId = object.id;
            }

            ImGui::EndPopup();
        }
        return open;
    };

    const auto drawBranch = [&](const auto& self, std::size_t i) -> void {
        if (!drawRow(i) || children[i].empty()) return;
        // Indentation only: row and popup IDs stay stable when a row is reparented.
        ImGui::Indent();
        for (const auto child : children[i]) self(self, child);
        ImGui::Unindent();
    };
    for (std::size_t i = 0; i < parents.size(); ++i)
        if (!parents[i]) drawBranch(drawBranch, i);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) clickCandidate = 0;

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
                    const auto model = instance->getModel();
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

                    // The renderer retained the removed row for Undo; the old iterator is invalid.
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

    if (pendingDragSource && pendingDragSource != pendingDragTarget) {
        const auto source = findObject(pendingDragSource);
        const auto target = findObject(pendingDragTarget);
        if (source != gameObjects.end() && (!pendingDragTarget ||
            (target != gameObjects.end() && target->instance && !target->instance->getSceneObjectId().empty()))) {
            const std::string_view key = pendingDragTarget ? std::string_view(target->instance->getSceneObjectId()) : std::string_view{};
            if (source->instance && source->instance->getSceneParentId() != key && !setParent(source->instance, key))
                Logger::log(1, "Hierarchy: cannot change parent (invalid target, physics body, cycle or depth limit)\n");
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
        ImGui::OpenPopup("Rename");
    }

    if (allowEditing && ImGui::BeginPopupModal(
        "Rename",
        nullptr,
        ImGuiWindowFlags_AlwaysAutoResize)) {

        ImGui::Text("Enter new name:");
        ImGui::InputText(
            "##Name",
            renameBuffer,
            sizeof(renameBuffer)
        );

        ImGui::Separator();

        if (ImGui::Button("OK")) {
            const auto object = findObject(renameId);

            if (object != gameObjects.end()) {
                if (*renameBuffer) {
                    object->name = renameBuffer;
                    object->instance->setObjectName(object->name);
                    modInstCamData->micSetConfigDirtyCallbackFunction(true);
                }

                if (selectedId == object->id) {
                    inspectorWindow.setData(object->name, object->fileType);
                }
            }

            renameId = 0;
            ImGui::CloseCurrentPopup();
        }

        ImGui::SameLine();

        if (ImGui::Button("Cancel")) {
            renameId = 0;
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }
    if (openPrefabPopup) ImGui::OpenPopup("Create Prefab");
    if (allowEditing && ImGui::BeginPopupModal("Create Prefab", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const auto source = findObject(prefabSourceId);
        const bool valid = source != gameObjects.end() && modInstCamData && modInstCamData->micCreatePrefab &&
            modInstCamData->micProjectScripts && modInstCamData->micProjectScripts->ProjectRevision() == prefabProjectRevision &&
            modInstCamData->micSceneRevision == prefabSceneRevision;
        ImGui::TextUnformatted("Save a new asset in Assets/Prefabs. Existing files are not overwritten.");
        ImGui::InputText("Filename (.prefab)", prefabFile.data(), prefabFile.size());
        if (ImGui::Checkbox("Include children (v2)", &prefabIncludeChildren)) prefabCreateFailed = false;
        ImGui::BeginDisabled(!valid || !prefabFile.front());
        if (ImGui::Button("Create")) {
            std::string file = prefabFile.data();
            if (!file.ends_with(".prefab")) file += ".prefab";
            prefabCreateFailed = !modInstCamData->micCreatePrefab(source->instance, source->name, file, prefabIncludeChildren);
            if (!prefabCreateFailed) ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        if (prefabCreateFailed) ImGui::TextWrapped("%s", prefabIncludeChildren
            ? "Cannot export subtree. Check the filename, project-local assets, hierarchy limits and script references outside the subtree."
            : "Cannot create prefab. Check the filename, existing files and project-local model/audio assets.");
        ImGui::EndPopup();
    }
    ImGui::Text("");
    ImGui::Separator();
    ImGui::EndChild();
    ImGui::End();
}
