#include "Inspector.h"

#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <limits>

#include "User_interface_globals.h"
#include "../model/AssimpSettingsContainer.h"
#include "../scripting/ProjectScripts.h"
#include "../tools/SceneObjectIds.h"
#include "../tools/PrefabAssets.h"

namespace {
using namespace scripting;
using scripting::editor::SlotEdit;

ScriptValue DefaultValue(int type) {
  switch (type) {
    case 0: return false;
    case 1: return 0;
    case 2: return 0.0f;
    case 3: return std::string{};
    case 4: return glm::vec3(0.0f);
    case 5: return 0.0;
    case 6: return glm::vec2(0.0f);
    case 7: return glm::vec4(0.0f);
    case 8: return ScriptColor{};
    case 9: return glm::quat(1, 0, 0, 0);
    case 10: return ScriptEnum{};
    case 11: return GameObjectReference{};
    case 12: return PrefabReference{};
    case 13: return SceneReference{};
    case 14: return AudioAssetReference{};
    case 15: return ModelAssetReference{};
    case 16: return TextureAssetReference{};
    default: return false;
  }
}

bool EditValue(const char* label, ScriptValue& value, const ProjectScripts& project, bool allowDrop, const ScriptPropertyMetadata* meta = nullptr) {
  constexpr auto flags = ImGuiInputTextFlags_EnterReturnsTrue;
  const bool committed = std::visit([&](auto& typed) {
    using T = std::decay_t<decltype(typed)>;
    if constexpr (std::is_same_v<T, bool>) return ImGui::Checkbox(label, &typed);
    if constexpr (std::is_same_v<T, int>) {
      const double step = meta && meta->step ? *meta->step : 0.0;
      return ImGui::InputInt(label, &typed, step > 0 ? static_cast<int>(std::clamp(step, 1.0, double((std::numeric_limits<int>::max)()))) : 0, 0, flags);
    }
    if constexpr (std::is_same_v<T, float>) {
      const auto step = meta && meta->step ? static_cast<float>(std::min(*meta->step, double((std::numeric_limits<float>::max)()))) : 0.0f;
      return ImGui::InputFloat(label, &typed, step, 0.0f, "%.9g", flags);
    }
    if constexpr (std::is_same_v<T, std::string>) return ImGui::InputText(label, &typed, flags);
    if constexpr (std::is_same_v<T, double>) {
      return ImGui::InputDouble(label, &typed, meta ? meta->step.value_or(0.0) : 0.0, 0.0, "%.17g", flags);
    }
    if constexpr (std::is_same_v<T, ScriptColor>) {
      return ImGui::ColorEdit4(label, &typed.rgba.x, ImGuiColorEditFlags_Float);
    }
    if constexpr (std::is_same_v<T, glm::quat>) {
      glm::vec4 xyzw(typed.x, typed.y, typed.z, typed.w);
      if (!ImGui::InputFloat4(label, &xyzw.x, "%.9g", flags)) return false;
      const double length = glm::length(glm::dvec4(xyzw));
      if (!std::isfinite(length) || length <= 1e-8) return false;
      xyzw = glm::vec4(glm::dvec4(xyzw) / length);
      typed = glm::quat(xyzw.w, xyzw.x, xyzw.y, xyzw.z);
      return true;
    }
    if constexpr (std::is_same_v<T, ScriptEnum>) {
      if (!meta || meta->enumLabels.empty()) return ImGui::InputInt(label, &typed.value, 0, 0, flags);
      bool changed = false;
      const auto current = meta->enumLabels.find(typed.value);
      if (ImGui::BeginCombo(label, current == meta->enumLabels.end() ? "Unknown" : current->second.c_str())) {
        for (const auto& [code, title] : meta->enumLabels) {
          ImGui::PushID(code);
          const bool selected = code == typed.value;
          if (ImGui::Selectable(title.c_str(), selected) && !selected) { typed.value = code; changed = true; }
          if (selected) ImGui::SetItemDefaultFocus();
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      return changed;
    }
    if constexpr (std::is_same_v<T, PrefabReference> || std::is_same_v<T, SceneReference> || std::is_same_v<T, AudioAssetReference> || std::is_same_v<T, ModelAssetReference> || std::is_same_v<T, TextureAssetReference>) {
      auto& key = [&]() -> std::string& {
        if constexpr (std::is_same_v<T, SceneReference>) return typed.name;
        else return typed.path;
      }();
      constexpr const char* hint = std::is_same_v<T, PrefabReference> ? "Prefab relative to Assets/Prefabs" :
          std::is_same_v<T, SceneReference> ? "Scene name without .scene.yml" : std::is_same_v<T, ModelAssetReference> ?
          "Model path relative to Assets" : std::is_same_v<T, TextureAssetReference> ?
          "PNG/JPEG path relative to Assets" : "Audio path relative to Assets";
      bool changed = ImGui::InputTextWithHint(label, hint, &key, flags);
      if (allowDrop && !(meta && meta->readOnly) && ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload(scripting::editor::AssetDragType)) {
          const auto path = scripting::editor::DecodeAssetDrag(payload->Data, payload->DataSize, project.ProjectRevision());
          if (auto ref = scripting::editor::FromAssetPath<T>(path); ref && *ref != typed && prefab::ResolveAsset(project.Directory(), path)) {
            typed = std::move(*ref);
            changed = true;
          }
        }
        ImGui::EndDragDropTarget();
      }
      return changed;
    }
    if constexpr (std::is_same_v<T, GameObjectReference>) {
      const auto& objects = gameObjectHierarchy.gameObjects;
      const auto current = std::ranges::find_if(objects, [&](const auto& entry) {
        return entry.instance && !typed.objectId.empty() && entry.instance->getSceneObjectId() == typed.objectId;
      });
      const char* preview = current != objects.end() ? current->name.c_str() : typed.objectId.empty() ? "(none)" : "(missing)";
      bool changed = false;
      if (ImGui::BeginCombo(label, preview)) {
        if (ImGui::Selectable("(none)", typed.objectId.empty()) && !typed.objectId.empty()) {
          typed.objectId.clear(); changed = true;
        }
        for (const auto& entry : objects) {
          if (!entry.instance || entry.instance->getSceneObjectId().empty()) continue;
          const auto& key = entry.instance->getSceneObjectId();
          ImGui::PushID(key.c_str());
          const bool selected = key == typed.objectId;
          if (ImGui::Selectable(entry.name.c_str(), selected) && !selected) { typed.objectId = key; changed = true; }
          if (selected) ImGui::SetItemDefaultFocus();
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", key.c_str());
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      if (allowDrop && !(meta && meta->readOnly) && ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload(scripting::editor::HierarchyDragType)) {
          const auto source = gameObjectHierarchy.resolveDraggedObject(payload->Data, payload->DataSize);
          if (source && source->getSceneObjectId() != typed.objectId) {
            typed.objectId = source->getSceneObjectId();
            changed = true;
          }
        }
        ImGui::EndDragDropTarget();
      }
      if (current == objects.end() && !typed.objectId.empty() && !changed && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", typed.objectId.c_str());
      return changed;
    }
    if constexpr (scripting::detail::IsScriptVector<T>) {
      if (!meta || !meta->step) {
        if constexpr (T::length() == 2) return ImGui::InputFloat2(label, &typed.x, "%.9g", flags);
        if constexpr (T::length() == 3) return ImGui::InputFloat3(label, &typed.x, "%.9g", flags);
        if constexpr (T::length() == 4) return ImGui::InputFloat4(label, &typed.x, "%.9g", flags);
      }
      const auto step = static_cast<float>(std::min(*meta->step, double((std::numeric_limits<float>::max)())));
      const float width = std::max(40.0f, (ImGui::CalcItemWidth() - (T::length() - 1) * ImGui::GetStyle().ItemInnerSpacing.x) / T::length());
      constexpr const char* axes[] = {"##X", "##Y", "##Z", "##W"};
      ImGui::PushID(label);
      bool changed = false;
      for (int i = 0; i < T::length(); ++i) {
        if (i) ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::SetNextItemWidth(width);
        changed |= ImGui::InputFloat(axes[i], &typed[i], step, 0.0f, "%.9g", flags);
      }
      ImGui::PopID();
      return changed;
    }
  }, value);
  return committed && PropertyValueAllowed(value, meta);
}
const ScriptClass* SlotType(const ProjectScripts& project, const ScriptComponentSettings& slot) {
    return slot.project.empty() || slot.project == project.Name() ? project.Registry().Find(slot.classId) : nullptr;
}

std::optional<SlotEdit> DrawSlotActions(ProjectScripts& project, const ScriptComponentSettings& slot,
                                       const ScriptClass* type, std::size_t index, std::size_t size) {
    const auto source = type ? project.ScriptSource(*type) : std::filesystem::path{};
    if (ImGui::MenuItem("Edit Script", nullptr, false, !source.empty() && !project.OpeningVisualStudio())) project.OpenVisualStudio(source);
    if (ImGui::MenuItem(slot.enabled ? "Disable Script" : "Enable Script")) return slot.enabled ? SlotEdit::Disable : SlotEdit::Enable;
    if (ImGui::MenuItem("Move Component Up", nullptr, false, index > 0)) return SlotEdit::MoveUp;
    if (ImGui::MenuItem("Move Component Down", nullptr, false, index + 1 < size)) return SlotEdit::MoveDown;
    if (ImGui::MenuItem("Reset Known Properties", nullptr, false, type && (!slot.overrides.empty() || !slot.opaqueOverrides.empty()))) return SlotEdit::ResetKnown;
    if (ImGui::MenuItem("Remove Component")) return SlotEdit::Remove;
    return {};
}

void CommitScriptEdit(ModelInstanceCamData& data, const std::shared_ptr<AssimpInstance>& instance, const InstanceSettings& edited) {
    const auto before = instance->getInstanceSettings();
    instance->setInstanceSettings(edited);
    data.micSettingsContainer->applyEditInstanceSettings(instance, edited, before);
    data.micSetConfigDirtyCallbackFunction(true);
}
} // namespace

void InspectorWindow::pumpScriptAttachment() {
    if (!mPendingScript || !modInstCamData || !renderData || !modInstCamData->micProjectScripts) return;
    auto& project = *modInstCamData->micProjectScripts;
    const auto& request = *mPendingScript;
    const auto object = std::ranges::find(gameObjectHierarchy.gameObjects, request.object, &GameObject::id);
    const auto& instances = modInstCamData->micAssimpInstances;
    if (renderData->rdApplicationMode != appMode::edit || object == gameObjectHierarchy.gameObjects.end() ||
        !request.Matches(project.Name(), modInstCamData->micSceneRevision, project.ProjectRevision(), object->id) ||
        !object->instance || std::ranges::find(instances, object->instance) == instances.end()) {
        mScriptActionStatus = "Script attachment cancelled: the target changed or no longer exists.";
    } else if (project.IsCompiling()) return;
    else if (const auto* type = project.Registry().Find(request.classId);
             project.State() != BuildState::BuildSuccessful || project.ModuleRevision() == request.module || !type) {
        mScriptActionStatus = "Script not attached: the new class did not register successfully.";
    } else {
        const auto instance = object->instance;
        auto after = instance->getInstanceSettings();
        after.isScripting.components.push_back({request.classId, true, {}, request.project});
        CommitScriptEdit(*modInstCamData, instance, after);
        mScriptActionStatus = "Script created and attached.";
    }
    mPendingScript.reset();
}

void InspectorWindow::cancelScriptAttachment(std::uint64_t object) {
    if (mPendingScript && mPendingScript->object == object) {
        mPendingScript.reset();
        mScriptActionStatus = "Script attachment cancelled: the target was deleted.";
    }
}

void InspectorWindow::queueScriptCreation(const GameObject& object, bool attach) {
    mScriptCreateObject = object.id;
    mCreateAndAttach = attach;
    mScriptCreateName.clear();
    mOpenScriptCreate = true;
}

void InspectorWindow::drawScriptContextActions(const GameObject& object) {
    if (!object.instance || !modInstCamData || !modInstCamData->micProjectScripts || !renderData ||
        renderData->rdApplicationMode != appMode::edit ||
        std::ranges::find(modInstCamData->micAssimpInstances, object.instance) == modInstCamData->micAssimpInstances.end()) return;
    auto& project = *modInstCamData->micProjectScripts;
    if (!ImGui::BeginMenu("Scripts")) return;
    const bool canBuild = !project.Name().empty() && !project.IsCompiling();
    const bool canCreate = canBuild && !mPendingScript;
    if (ImGui::MenuItem("Create Script...", nullptr, false, canCreate)) queueScriptCreation(object, false);
    if (ImGui::MenuItem("Create and Attach...", nullptr, false, canCreate)) queueScriptCreation(object, true);
    if (ImGui::MenuItem("Compile Scripts", nullptr, false, canBuild)) project.Compile();
    auto edited = object.instance->getInstanceSettings();
    const auto& slots = edited.isScripting.components;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto* type = SlotType(project, slots[i]);
        const std::string label = std::to_string(i + 1) + ". " + (type ? type->displayName : slots[i].classId);
        if (ImGui::BeginMenu(label.c_str())) {
            const auto operation = DrawSlotActions(project, slots[i], type, i, slots.size());
            ImGui::EndMenu();
            if (operation && editor::EditSlot(edited.isScripting, i, *operation, type)) {
                CommitScriptEdit(*modInstCamData, object.instance, edited);
                break;
            }
        }
    }
    ImGui::EndMenu();
}

void InspectorWindow::drawScriptCreatePopup(const GameObject& object, ProjectScripts& project) {
    if (mOpenScriptCreate && mScriptCreateObject == object.id) {
        ImGui::OpenPopup("Create Script File");
        mOpenScriptCreate = false;
    }
    if (!ImGui::BeginPopup("Create Script File")) return;
    ImGui::InputText("Class name", &mScriptCreateName);
    const bool canCreate = !project.Name().empty() && !project.IsCompiling() && !mPendingScript &&
        mScriptCreateObject == object.id && renderData->rdApplicationMode == appMode::edit;
    ImGui::BeginDisabled(!canCreate || !IsValidName(mScriptCreateName));
    if (ImGui::Button("Create") && project.Create(mScriptCreateName)) {
        mScriptActionStatus = "Script created.";
        if (mCreateAndAttach) {
            if (project.Compile(true)) {
                mPendingScript = editor::AttachmentTarget{project.Name(), mScriptCreateName, modInstCamData->micSceneRevision,
                    project.ProjectRevision(), object.id, project.ModuleRevision()};
                mScriptActionStatus = "Waiting for a successful build before attaching the script.";
            } else mScriptActionStatus = "Script created, but the build could not start.";
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped("%s", project.Status().c_str());
    ImGui::EndPopup();
}

void InspectorWindow::drawScripting() {
    const int index = gameObjectHierarchy.selectedIndex;
    if (!modInstCamData || index < 0 || static_cast<std::size_t>(index) >= gameObjectHierarchy.gameObjects.size()) return;
    const auto& object = gameObjectHierarchy.gameObjects[index];
    const auto instance = object.instance;
    if (!instance) return;

    auto* project = modInstCamData->micProjectScripts;
    if (!project) return;
    const auto& registry = project->Registry();
    const int instanceIndex = instance->getInstanceIndexPosition();
    const auto& instances = modInstCamData->micAssimpInstances;
    if (instanceIndex <= 0 || static_cast<std::size_t>(instanceIndex) >= instances.size() || instances[instanceIndex] != instance) return;

    ImGui::PushID(instance.get());
    if (mScriptVariableObjectId != object.id) {
        mNewScriptVariableName.clear();
        mScriptVariableRenameError.clear();
        mScriptVariableObjectId = object.id;
    }
    const auto commit = [&](const InstanceSettings& edited) { CommitScriptEdit(*modInstCamData, instance, edited); };
    const bool readOnly = renderData->rdApplicationMode != appMode::edit;

    if (ImGui::CollapsingHeader("Gameplay Object")) {
        const auto& id = instance->getSceneObjectId();
        if (!id.empty()) {
            ImGui::Text("Scene object ID: %s", id.c_str());
            if (ImGui::SmallButton("Copy object ID")) ImGui::SetClipboardText(id.c_str());
        }
        ImGui::BeginDisabled(readOnly);
        auto edited = instance->getInstanceSettings();
        auto& gameplay = edited.isGameplay;
        auto tag = gameplay.tag;
        int layer = static_cast<int>(gameplay.layer);
        bool changed = ImGui::Checkbox("Active in Play", &gameplay.active);
        const auto parent = std::ranges::find_if(gameObjectHierarchy.gameObjects, [&](const auto& candidate) {
            return candidate.instance && !edited.isSceneParentId.empty() && candidate.instance->getSceneObjectId() == edited.isSceneParentId;
        });
        const auto label = parent != gameObjectHierarchy.gameObjects.end() ? parent->name :
            edited.isSceneParentId.empty() ? std::string("(none)") : std::string("(missing)");
        if (ImGui::BeginCombo("Parent in Play", label.c_str())) {
            if (ImGui::Selectable("(none)", edited.isSceneParentId.empty()) && !edited.isSceneParentId.empty()) {
                edited.isSceneParentId.clear(); changed = true;
            }
            if (!readOnly && instance->supportsAuthoredParenting()) {
                for (const auto& candidate : gameObjectHierarchy.gameObjects) {
                    if (!candidate.instance || candidate.instance == instance || !candidate.instance->supportsAuthoredParenting() || candidate.instance->getSceneObjectId().empty()) continue;
                    const auto& key = candidate.instance->getSceneObjectId();
                    const bool selected = edited.isSceneParentId == key;
                    ImGui::PushID(key.c_str());
                    if (ImGui::Selectable(candidate.name.c_str(), selected) && !selected) {
                        if (gameObjectHierarchy.canSetParent(*instance, key)) { edited.isSceneParentId = key; changed = true; }
                    }
                    ImGui::PopID();
                }
            }
            ImGui::TextDisabled("Dynamic bodies, cycles and chains deeper than 64 are not supported.");
            ImGui::EndCombo();
        }
        if (ImGui::InputText("Tag", &tag, ImGuiInputTextFlags_EnterReturnsTrue) && IsValidTag(tag) && gameplay.tag != tag) {
            gameplay.tag = std::move(tag);
            changed = true;
        }
        if (ImGui::InputInt("Layer", &layer, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue) &&
            layer >= 0 && layer < static_cast<int>(MaxGameplayLayers) && gameplay.layer != static_cast<unsigned>(layer)) {
            gameplay.layer = static_cast<unsigned>(layer);
            changed = true;
        }
        if (ImGui::BeginCombo("Project tags", gameplay.tag.empty() ? "(none)" : gameplay.tag.c_str())) {
            if (ImGui::Selectable("(none)", gameplay.tag.empty()) && !gameplay.tag.empty()) { gameplay.tag.clear(); changed = true; }
            for (const auto& option : project->Catalog().tags) {
                if (ImGui::Selectable(option.c_str(), gameplay.tag == option) && gameplay.tag != option) { gameplay.tag = option; changed = true; }
            }
            ImGui::EndCombo();
        }
        if (ImGui::BeginCombo("Project layers", project->Catalog().layers[gameplay.layer < MaxGameplayLayers ? gameplay.layer : 0].c_str())) {
            for (unsigned i = 0; i < MaxGameplayLayers; ++i) {
                const auto& option = project->Catalog().layers[i];
                if (!option.empty() && ImGui::Selectable(option.c_str(), gameplay.layer == i) && gameplay.layer != i) { gameplay.layer = i; changed = true; }
            }
            ImGui::EndCombo();
        }
        ImGui::TextDisabled("Tag: optional identifier. Layer: 0-31 (0 is Default).");
        if (changed) commit(edited);
        ImGui::EndDisabled();
    }

    if (ImGui::CollapsingHeader("Script Navigation")) {
        ImGui::TextWrapped("Defaults used when a script acquires navigation. Saving these values does not start movement.");
        const auto model = instance->getModel();
        if (!model || model->getPhysXSettings().simulationBodyType() != PhysicsBodyType::kinematicBody ||
            !model->getPhysXSettings().collideWithLevel) {
            ImGui::TextDisabled("Requires an authored kinematic simulation collider with level collision.");
        }
        auto edited = instance->getInstanceSettings();
        const auto before = edited.isScriptNavigation;
        auto& profile = edited.isScriptNavigation;
        ImGui::BeginDisabled(readOnly);
        constexpr auto submit = ImGuiInputTextFlags_EnterReturnsTrue;
        float speed = profile.speed, stoppingDistance = profile.stoppingDistance, acceleration = profile.acceleration;
        if (ImGui::InputFloat("Speed##ScriptNav", &speed, 0, 0, "%.3f", submit) &&
            navigation::FollowerSettings::ValidSpeed(speed)) profile.speed = speed;
        if (ImGui::InputFloat("Stopping distance##ScriptNav", &stoppingDistance, 0, 0, "%.3f", submit) &&
            navigation::FollowerSettings::ValidStoppingDistance(stoppingDistance)) profile.stoppingDistance = stoppingDistance;
        if (ImGui::InputFloat("Acceleration##ScriptNav", &acceleration, 0, 0, "%.3f", submit) &&
            navigation::FollowerSettings::ValidAcceleration(acceleration)) profile.acceleration = acceleration;
        ImGui::TextDisabled("Enter to apply. Speed: (0, 20]; stopping distance: [0, 10].");
        float deceleration = profile.deceleration;
        if (ImGui::InputFloat("Deceleration##ScriptNav", &deceleration, 0, 0, "%.3f", submit) &&
            navigation::FollowerSettings::ValidDeceleration(deceleration)) profile.deceleration = deceleration;
        ImGui::TextDisabled("Acceleration / deceleration: 0 (off) or [1, 100].");
        float turnSpeed = profile.turnSpeed;
        if (ImGui::InputFloat("Turn speed (deg/s)##ScriptNav", &turnSpeed, 0, 0, "%.3f", submit) &&
            navigation::FollowerSettings::ValidTurnSpeed(turnSpeed)) profile.turnSpeed = turnSpeed;
        ImGui::TextWrapped("Turn speed: 0 (off) or [1, 720]. Requires one upright box, sphere or capsule and no hit zones.");
        if (ImGui::SmallButton("Reset defaults##ScriptNav")) profile = {};
        if (!readOnly && profile != before) commit(edited);
        ImGui::EndDisabled();
    }

    // Copy only when a widget section is open. Commit one undo entry per submitted edit.
    if (ImGui::CollapsingHeader("GameObject Variables")) {
        ImGui::BeginDisabled(readOnly);
        auto edited = instance->getInstanceSettings();
        auto& variables = edited.isScripting.variables;
        bool changed = false;
        ImGui::TextWrapped("Variables are shared by this GameObject's scripts. Use Enter to apply text and number edits.");
        ImGui::InputTextWithHint("##newVariable", "Variable name", &mNewScriptVariableName);
        const bool validName = scripting::IsValidName(mNewScriptVariableName);
        if ((!mNewScriptVariableName.empty() && !validName) || variables.contains(mNewScriptVariableName)) {
            ImGui::TextDisabled("Use a unique name: letters, digits and underscore (no leading digit).");
        }
        ImGui::Combo("Type##newVariable", &mNewScriptVariableType, scripting::ValueTypes,
                     static_cast<int>(std::size(scripting::ValueTypes)));
        ImGui::BeginDisabled(!validName || variables.contains(mNewScriptVariableName));
        if (ImGui::Button("Add Variable")) {
            variables.emplace(mNewScriptVariableName, DefaultValue(mNewScriptVariableType));
            mNewScriptVariableName.clear();
            changed = true;
        }
        ImGui::EndDisabled();

        std::string removed;
        std::string renamed;
        std::string replacement;
        for (auto& [name, value] : variables) {
            ImGui::PushID(name.c_str());
            if (ImGui::TreeNode("##variable", "%s (%s)", name.c_str(), scripting::ValueTypes[value.index()])) {
                auto draft = name;
                if (ImGui::InputText("Name", &draft, ImGuiInputTextFlags_EnterReturnsTrue) && draft != name) {
                    if (scripting::IsValidName(draft) && !variables.contains(draft)) {
                        renamed = name;
                        replacement = std::move(draft);
                        mScriptVariableRenameError.clear();
                    } else {
                        mScriptVariableRenameError = name;
                    }
                }
                if (mScriptVariableRenameError == name) ImGui::TextDisabled("Invalid or duplicate variable name.");
                auto draftValue = value;
                if (EditValue("Value", draftValue, *project, !readOnly) && draftValue != value) {
                    value = std::move(draftValue);
                    changed = true;
                }
                if (ImGui::Button("Remove Variable")) removed = name;
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (!renamed.empty()) {
            auto node = variables.extract(renamed);
            node.key() = std::move(replacement);
            variables.insert(std::move(node));
            changed = true;
        }
        if (!removed.empty()) {
            changed |= variables.erase(removed) != 0;
            if (mScriptVariableRenameError == removed) mScriptVariableRenameError.clear();
        }
        if (changed) commit(edited);
        ImGui::EndDisabled();
    }

    if (ImGui::CollapsingHeader("Script Components")) {
        ImGui::BeginDisabled(readOnly);
        auto edited = instance->getInstanceSettings();
        auto& components = edited.isScripting.components;
        bool changed = false;
        ImGui::TextWrapped("Native C++ components run in Play mode. Press Enter to apply text and number edits.");
        const bool canCreate = !project->Name().empty() && !project->IsCompiling() && !mPendingScript;
        ImGui::BeginDisabled(!canCreate);
        if (ImGui::Button("Create Script")) queueScriptCreation(object, false);
        ImGui::SameLine();
        if (ImGui::Button("Create and Attach")) queueScriptCreation(object, true);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(project->Name().empty() || project->IsCompiling());
        if (ImGui::Button("Compile Scripts")) project->Compile();
        ImGui::EndDisabled();
        if (!mScriptActionStatus.empty()) ImGui::TextWrapped("%s", mScriptActionStatus.c_str());
        if (registry.Classes().empty()) ImGui::TextWrapped("Select a project and use Tools > Compile Game Scripts.");
        ImGui::BeginDisabled(registry.Classes().empty());
        if (ImGui::BeginCombo("##addScript", "Add Component")) {
            for (const auto& [classId, scriptClass] : registry.Classes()) {
                ImGui::PushID(classId.c_str());
                if (ImGui::Selectable(scriptClass.displayName.c_str())) {
                    components.push_back({classId, true, {}, project->Name()});
                    changed = true;
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();

        std::optional<std::pair<std::size_t, SlotEdit>> slotEdit;
        for (std::size_t i = 0; i < components.size(); ++i) {
            auto& slot = components[i];
            const bool otherProject = !slot.project.empty() && slot.project != project->Name();
            const auto* type = otherProject ? nullptr : registry.Find(slot.classId);
            ImGui::PushID(static_cast<int>(i));
            const bool expanded = ImGui::TreeNode("##component", "%zu. %s%s", i + 1,
                type ? type->displayName.c_str() : slot.classId.c_str(), slot.enabled ? "" : " (disabled)");
            if (ImGui::BeginPopupContextItem("Component actions")) {
                if (auto action = DrawSlotActions(*project, slot, type, i, components.size())) slotEdit = {i, *action};
                ImGui::EndPopup();
            }
            if (expanded) {
                changed |= ImGui::Checkbox("Enabled", &slot.enabled);
                if (otherProject) {
                    ImGui::TextWrapped("Belongs to project '%s'. Saved properties are preserved.", slot.project.c_str());
                } else if (!type) {
                    ImGui::TextWrapped("Class not registered in this build. Saved properties are preserved.");
                } else {
                    std::map<std::string, std::vector<std::string_view>> categories;
                    for (const auto& [key, unused] : type->defaults) {
                        const auto meta = type->metadata.find(key);
                        categories[meta == type->metadata.end() ? std::string{} : meta->second.category].push_back(key);
                    }
                    for (const auto& [category, names] : categories) {
                      if (!category.empty()) ImGui::SeparatorText(category.c_str());
                      for (const auto nameView : names) {
                        const std::string name(nameView);
                        const auto& defaultValue = type->defaults.at(name);
                        const auto entry = type->metadata.find(name);
                        const auto* meta = entry == type->metadata.end() ? nullptr : &entry->second;
                        ImGui::PushID(name.c_str());
                        const auto it = slot.overrides.find(name);
                        const bool overridden = it != slot.overrides.end() || slot.opaqueOverrides.contains(name);
                        const bool currentType = it != slot.overrides.end() && it->second.index() == defaultValue.index();
                        auto value = currentType ? it->second : defaultValue;
                        ImGui::TextUnformatted(meta && !meta->displayName.empty() ? meta->displayName.c_str() : name.c_str());
                        if (meta && !meta->tooltip.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", meta->tooltip.c_str());
                        ImGui::SameLine();
                        ImGui::BeginDisabled(!overridden);
                        if (ImGui::SmallButton("Reset")) {
                            slot.overrides.erase(name);
                            slot.opaqueOverrides.erase(name);
                            value = defaultValue;
                            changed = true;
                        }
                        ImGui::EndDisabled();
                        if (overridden && !currentType) ImGui::TextDisabled("Saved type changed; using default.");
                        if (!PropertyValueAllowed(value, meta)) ImGui::TextDisabled("Outside declared bounds; runtime uses the default.");
                        ImGui::BeginDisabled(meta && meta->readOnly);
                        if (EditValue("##property", value, *project, !readOnly, meta)) {
                            changed |= slot.opaqueOverrides.erase(name) != 0;
                            if (value == defaultValue) changed |= slot.overrides.erase(name) != 0;
                            else {
                                slot.overrides.insert_or_assign(name, std::move(value));
                                changed = true;
                            }
                        }
                        ImGui::EndDisabled();
                        ImGui::PopID();
                      }
                    }
                }
                if (ImGui::Button("Remove Component")) slotEdit = {i, SlotEdit::Remove};
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (slotEdit) {
            const auto [i, operation] = *slotEdit;
            changed |= editor::EditSlot(edited.isScripting, i, operation, SlotType(*project, components[i]));
        }
        if (changed) commit(edited);
        ImGui::EndDisabled();
    }
    drawScriptCreatePopup(object, *project);
    ImGui::PopID();
}
