#include "Project.h"
#include "ScriptComponentEdits.h"

#include <algorithm>
#include <cstring>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include "User_interface_globals.h"
#include "../scripting/ProjectScripts.h"
#include "../tools/Logger.h"
#include "../tools/PrefabAssets.h"

namespace fs = std::filesystem;

void ProjectWindow::createFrame(bool allowEditing) {
    if (!modInstCamData || !modInstCamData->micProjectScripts) return;
    auto& project = *modInstCamData->micProjectScripts;
    if (!ImGui::Begin("Project")) {
        ImGui::End();
        return;
    }

    ImGui::BeginDisabled(!allowEditing || project.IsCompiling());
    if (ImGui::BeginCombo("Active Project", project.Name().empty() ? "Select a project" : project.Name().c_str())) {
        for (const auto& name : project.Projects()) {
            if (ImGui::Selectable(name.c_str(), name == project.Name()) && name != project.Name() && project.Select(name)) {
                // The scene stays open. Project-owned components keep their original project IDs.
                modInstCamData->micSetConfigDirtyCallbackFunction(true);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();

    if (mDisplayedProject != project.Name()) {
        mDisplayedProject = project.Name();
        mDirectory = project.Directory();
        mSelectedFile.clear();
        mNewTag.clear();
        mLayerLabel.clear();
        mLayerSlot = 1;
        mCollisionLayerA = 0; mCollisionLayerB = 1;
        mInputDraft = project.Inputs();
        mNewInput.clear();
    }
    if (project.Name().empty()) {
        ImGui::TextWrapped("Select a folder from projects to edit its assets and scripts.");
        ImGui::End();
        return;
    }

    ImGui::TextDisabled("Scripts: %s", scripting::BuildStateName(project.State()));
    if (!project.BuildStatus().empty()) ImGui::TextWrapped("%s", project.BuildStatus().c_str());
    if (!project.Status().empty()) ImGui::TextWrapped("%s", project.Status().c_str());
    if (!project.BuildLog().empty() && ImGui::SmallButton("Copy build log path")) {
        const auto text = project.BuildLog().generic_u8string();
        ImGui::SetClipboardText(reinterpret_cast<const char*>(text.c_str()));
    }
    if (ImGui::CollapsingHeader("Project Settings")) {
        ImGui::BeginDisabled(!allowEditing || project.IsCompiling());
        ImGui::SeparatorText("Gameplay tags and layers");
        auto draft = project.Catalog();
        ImGui::InputText("New tag", &mNewTag);
        if (ImGui::Button("Add tag") && !mNewTag.empty() && draft.tags.insert(mNewTag).second && project.SaveCatalog(draft)) mNewTag.clear();
        std::string removed;
        for (const auto& tag : draft.tags) {
            ImGui::PushID(tag.c_str());
            if (ImGui::SmallButton("Remove")) removed = tag;
            ImGui::SameLine(); ImGui::TextUnformatted(tag.c_str());
            ImGui::PopID();
        }
        if (!removed.empty()) { draft.tags.erase(removed); project.SaveCatalog(draft); }
        if (ImGui::SliderInt("Layer slot", &mLayerSlot, 1, scripting::MaxGameplayLayers - 1)) mLayerLabel = draft.layers[mLayerSlot];
        ImGui::Text("Current: %s", draft.layers[mLayerSlot].empty() ? "(unnamed)" : draft.layers[mLayerSlot].c_str());
        ImGui::InputText("New layer name", &mLayerLabel);
        if (ImGui::Button("Set layer name")) { draft.layers[mLayerSlot] = mLayerLabel; project.SaveCatalog(draft); }
        ImGui::TextDisabled("Names are labels. Removing one does not rewrite scene objects.");
        if (ImGui::TreeNode("Layer Collisions")) {
            // Reload after tag/label edits above; never save an earlier snapshot of the catalog.
            auto rules = project.Catalog();
            const auto selectLayer = [&](const char* label, int& slot) {
                const auto display = [&](unsigned index) {
                    const auto& name = rules.layers[index];
                    return std::to_string(index) + ": " + (name.empty() ? "(unnamed)" : name);
                };
                if (ImGui::BeginCombo(label, display(slot).c_str())) {
                    for (int i = 0; i < scripting::MaxGameplayLayers; ++i) {
                        if (ImGui::Selectable(display(i).c_str(), slot == i)) slot = i;
                        if (slot == i) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
            };
            selectLayer("Layer A", mCollisionLayerA);
            selectLayer("Layer B", mCollisionLayerB);
            bool allowed = rules.collisions.Allows(mCollisionLayerA, mCollisionLayerB);
            if (ImGui::Checkbox("Allow contacts and triggers", &allowed)) {
                rules.collisions.SetAllowed(mCollisionLayerA, mCollisionLayerB, allowed);
                project.SaveCatalog(std::move(rules));
            }
            ImGui::TextWrapped("Applies to GameObject pairs in Play, in both directions. Level geometry and queries are unchanged.");
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("Input")) {
            drawInputSettings(project);
            ImGui::TreePop();
        }
        ImGui::EndDisabled();
    }
    ImGui::Separator();

    // Browsing assets does not change the active project.
    const auto root = project.Directory();
    const auto relative = mDirectory.lexically_relative(root).generic_u8string();
    ImGui::Text("%s / %s", project.Name().c_str(), reinterpret_cast<const char*>(relative.c_str()));
    if (mDirectory != root && ImGui::SmallButton("Up")) {
        mDirectory = mDirectory.parent_path();
        mSelectedFile.clear();
    }
    ImGui::BeginChild("Project_Assets");
    std::error_code ec;
    std::vector<fs::directory_entry> entries;
    const auto canonical = fs::weakly_canonical(mDirectory, ec);
    if (!ec && canonical == mDirectory) {
        for (fs::directory_iterator it(mDirectory, ec), end; !ec && it != end; it.increment(ec)) entries.push_back(*it);
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.path() < b.path(); });
    for (const auto& entry : entries) {
        std::error_code typeError;
        const auto path = entry.path();
        const bool directory = entry.is_directory(typeError);
        const auto utf8 = path.filename().u8string();
        const std::string name(utf8.begin(), utf8.end());
        const auto label = (directory ? "[DIR] " : path.extension() == ".prefab" ? "[PREFAB] " : "") + name;
        ImGui::PushID(name.c_str());
        if (ImGui::Selectable(label.c_str(), path == mSelectedFile, ImGuiSelectableFlags_AllowDoubleClick)) {
            mSelectedFile = path;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                if (directory) {
                    const auto resolved = fs::canonical(path, typeError);
                    if (!typeError && resolved == path) {
                        mDirectory = path;
                        mSelectedFile.clear();
                    }
                } else if (allowEditing) {
                    openAsset(path);
                }
            }
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            mSelectedFile = path;
        }

        if (ImGui::BeginPopupContextItem()) {

            if (ImGui::MenuItem("Copy selected path")) {
                const auto text = path.generic_u8string();

                ImGui::SetClipboardText(
                    reinterpret_cast<const char*>(text.c_str())
                );
            }

            if (allowEditing && !directory && path.extension() == ".prefab") {
                ImGui::Separator();

                if (ImGui::MenuItem("Instantiate Prefab")) {
                    openAsset(path);
                }
            }

            ImGui::EndPopup();
        }        
        
        if (allowEditing && !directory && ImGui::BeginDragDropSource()) {
            using namespace scripting;
            if (const auto ref = prefab::MakeAssetReference(root, path); ref &&
                (editor::FromAssetPath<PrefabReference>(*ref) || editor::FromAssetPath<SceneReference>(*ref) ||
                 editor::FromAssetPath<AudioAssetReference>(*ref) || editor::FromAssetPath<ModelAssetReference>(*ref) ||
                 editor::FromAssetPath<TextureAssetReference>(*ref) || ref->ends_with(".ttf"))) {
                const auto revision = project.ProjectRevision();
                std::string payload(sizeof(revision), '\0');
                std::memcpy(payload.data(), &revision, sizeof(revision));
                payload += *ref;
                ImGui::SetDragDropPayload(editor::AssetDragType, payload.data(), payload.size(), ImGuiCond_Once);
                ImGui::TextUnformatted(name.c_str());
            }
            ImGui::EndDragDropSource();
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::End();
}

void ProjectWindow::drawInputSettings(scripting::ProjectScripts& project) {
    using namespace scripting;
    ImGui::TextWrapped("Changes are used in Play after Save. Codes use GLFW constants (Space = 32, W = 87, left mouse = 0).");
    ImGui::InputText("New input name", &mNewInput);
    ImGui::BeginDisabled(mNewInput.empty() || !IsValidTag(mNewInput) || mInputDraft.contains(mNewInput) || mInputDraft.size() >= MaxNamedInputs);
    if (ImGui::Button("Add named input")) { mInputDraft.emplace(mNewInput, NamedInput{}); mNewInput.clear(); }
    ImGui::EndDisabled();
    std::string remove;
    constexpr const char* kinds[] = {"Action", "Axis", "2D Axis"};
    constexpr const char* devices[] = {"Keyboard", "Mouse button", "Gamepad button", "Gamepad axis"};
    for (auto& [name, entry] : mInputDraft) {
        if (!ImGui::TreeNode(name.c_str())) continue;
        int kind = static_cast<int>(entry.kind);
        if (ImGui::Combo("Kind", &kind, kinds, IM_ARRAYSIZE(kinds))) {
            entry.kind = static_cast<InputKind>(kind);
            if (entry.kind != InputKind::Axis2D) for (auto& b : entry.bindings) b.component = 0;
        }
        if (ImGui::SmallButton("Remove named input")) remove = name;
        for (std::size_t i = 0; i < entry.bindings.size(); ++i) {
            auto& b = entry.bindings[i];
            ImGui::PushID(static_cast<int>(i));
            const std::string label = "Binding " + std::to_string(i + 1);
            if (ImGui::TreeNode(label.c_str())) {
                int device = static_cast<int>(b.device);
                if (ImGui::Combo("Device", &device, devices, IM_ARRAYSIZE(devices))) {
                    b.device = static_cast<InputDevice>(device);
                    b.code = b.device == InputDevice::Key ? 32 : 0;
                }
                ImGui::InputInt("GLFW key / button / axis code", &b.code);
                if (b.device == InputDevice::GamepadButton || b.device == InputDevice::GamepadAxis)
                    ImGui::SliderInt("Gamepad slot", &b.gamepad, 0, MaxGamepads - 1);
                if (entry.kind == InputKind::Axis2D) ImGui::Combo("Component", &b.component, "X\0Y\0");
                if (b.device == InputDevice::GamepadAxis) ImGui::SliderFloat("Deadzone", &b.deadzone, 0.0f, 0.99f);
                if (b.device == InputDevice::GamepadAxis || entry.kind != InputKind::Action)
                    ImGui::SliderFloat("Sensitivity", &b.sensitivity, 0.01f, 10.0f);
                if (entry.kind != InputKind::Action || b.device == InputDevice::GamepadAxis) ImGui::Checkbox("Invert", &b.inverted);
                else b.inverted = false;
                const bool erase = ImGui::SmallButton("Remove binding");
                ImGui::TreePop();
                if (erase) {
                    entry.bindings.erase(entry.bindings.begin() + i);
                    ImGui::PopID();
                    break;
                }
            }
            ImGui::PopID();
        }
        ImGui::BeginDisabled(entry.bindings.size() >= MaxInputBindings);
        if (ImGui::SmallButton("Add binding")) entry.bindings.emplace_back();
        ImGui::EndDisabled();
        ImGui::TreePop();
    }
    if (!remove.empty()) mInputDraft.erase(remove);
    if (ImGui::Button("Save input settings")) project.SaveInputs(mInputDraft);
    ImGui::SameLine();
    if (ImGui::Button("Discard input edits")) mInputDraft = project.Inputs();
}

void ProjectWindow::openAsset(const fs::path& path) {
    const auto utf8 = path.filename().u8string();
    const std::string file(utf8.begin(), utf8.end());
    const auto extension = path.extension().u8string();
    std::string ext(extension.begin(), extension.end());
    for (auto& ch : ext) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    for (const auto& [extensions, type] : fileDataTypes) {
        if (std::find(extensions.begin(), extensions.end(), ext) == extensions.end()) continue;
        if (type == FileType::PREFAB) {
            const auto reference = prefab::Reference(modInstCamData->micProjectScripts->Directory(), path);
            if (reference && modInstCamData->micQueueEditorPrefab) modInstCamData->micQueueEditorPrefab(*reference);
            else Logger::log(1, "Prefab must be a project-local asset in Assets/Prefabs\n");
            return;
        }
        if (type == FileType::MODEL) {
            std::error_code error;
            const auto relative = fs::relative(path, fs::current_path(), error);
            const auto asset = error ? path.generic_string() : relative.generic_string();
            if (!modInstCamData->micModelAddCallbackFunction ||
                !modInstCamData->micModelAddCallbackFunction(asset, true, true)) {
                Logger::log(1, "Unable to load model '%s'\n", asset.c_str());
                return;
            }
        }
        if (type == FileType::SCRIPT) {
            const auto scripts = modInstCamData->micProjectScripts->SourceDirectory();
            const auto relative = path.lexically_relative(scripts);
            if (!relative.empty() && *relative.begin() != "..") {
                modInstCamData->micProjectScripts->OpenVisualStudio(path);
            }
        }
        inspectorWindow.setData(file, type);
        return;
    }
    inspectorWindow.setData(file, FileType::UNDEFINED);
}
