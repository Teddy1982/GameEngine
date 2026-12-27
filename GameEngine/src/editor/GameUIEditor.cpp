#include "GameUIEditor.h"
#include "../vulkan/ModelInstanceCamData.h"
#include "../model/AssimpSettingsContainer.h"
#include "../tools/SceneObjectIds.h"
#include "../tools/Logger.h"
#include "../scripting/ProjectScripts.h"
#include "../tools/PrefabAssets.h"
#include "ScriptComponentEdits.h"
#include <imgui.h>
#include <imgui_impl_vulkan.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cstring>
#include <cmath>
#include <map>
#include <set>

namespace game_ui {
namespace {
constexpr const char* Kinds[]{"Canvas", "Panel", "Text", "Image", "Button", "Progress Bar", "Checkbox", "Slider", "Text Input", "Dropdown", "Scroll View"};
constexpr const char* Payload = "GAME_UI_NODE";
Node* Find(Document& doc, std::string_view id) {
  const auto it = std::find_if(doc.begin(), doc.end(), [&](const auto& n) { return n.id == id; });
  return it == doc.end() ? nullptr : &*it;
}
void Commit(ModelInstanceCamData& scene, Document next) {
  if (!Validate(next) || !scene.micSettingsContainer) return;
  scene.micSettingsContainer->applyGameUI(scene.micGameUI, std::move(next));
  if (scene.micSetConfigDirtyCallbackFunction) scene.micSetConfigDirtyCallbackFunction(true);
}
std::set<std::string> Subtree(const Document& doc, const std::string& id) {
  std::set<std::string> nodes{id};
  for (std::size_t old = 0; old != nodes.size();) {
    old = nodes.size();
    for (const auto& n : doc) if (nodes.contains(n.parent)) nodes.insert(n.id);
  }
  return nodes;
}
void Create(ModelInstanceCamData& scene, Kind kind, std::string parent) {
  try {
    Document next = scene.micGameUI;
    if (kind != Kind::Canvas && parent.empty()) {
      auto root = std::find_if(next.begin(), next.end(), [](const auto& n) { return n.kind == Kind::Canvas; });
      if (root == next.end()) return;
      parent = root->id;
    }
    Node n;
    n.id = scene_object_ids::New(); n.parent = std::move(parent); n.kind = kind; n.name = Kinds[int(kind)];
    if (HasText(kind) && kind != Kind::TextInput) n.text = n.name;
    if (kind == Kind::TextInput) { n.transform.size = {220, 40}; n.color = {0.15f, 0.18f, 0.24f, 1}; }
    if (kind == Kind::Dropdown) { n.options = {"Option 1", "Option 2"}; n.transform.size = {220, 40}; n.color = {0.15f, 0.18f, 0.24f, 1}; }
    if (kind == Kind::ScrollView) { n.contentHeight = 480; n.transform.size = {240, 160}; n.color = {0.15f, 0.18f, 0.24f, 1}; }
    if (kind == Kind::ProgressBar || kind == Kind::Slider) n.value = 50;
    next.push_back(n);
    if (!Validate(next)) return;
    Commit(scene, std::move(next)); scene.micSelectedGameUI = n.id;
  } catch (const std::exception& e) { Logger::log(1, "Game UI: %s\n", e.what()); }
}
void CreateMenu(ModelInstanceCamData& scene, const std::string& parent) {
  if (!ImGui::BeginMenu("Create UI")) return;
  for (int i = 0; i < static_cast<int>(std::size(Kinds)); ++i) if (ImGui::MenuItem(Kinds[i], nullptr, false,
      i == 0 || !scene.micGameUI.empty())) Create(scene, static_cast<Kind>(i), i == 0 ? "" : parent);
  ImGui::EndMenu();
}
struct Drag { char guid[37]; std::uint64_t revision; };
}

void DrawHierarchy(ModelInstanceCamData& scene, bool editing) {
  if (!ImGui::TreeNodeEx("Game UI", ImGuiTreeNodeFlags_DefaultOpen)) return;
  if (editing && ImGui::BeginPopupContextItem("GameUIRoot")) { CreateMenu(scene, ""); ImGui::EndPopup(); }
  // Render the prior snapshot so tree traversal is safe across edits in item menus.
  const auto list = scene.micGameUI;
  std::map<std::string, std::vector<const Node*>> children;
  for (const auto& n : list) children[n.parent].push_back(&n);
  const auto draw = [&](const auto& self, const Node& n) -> void {
      ImGui::PushID(n.id.c_str());
      const bool leaf = !children.contains(n.id);
      const bool open = ImGui::TreeNodeEx("node", ImGuiTreeNodeFlags_OpenOnArrow |
          (leaf ? ImGuiTreeNodeFlags_Leaf : 0) | (scene.micSelectedGameUI == n.id ? ImGuiTreeNodeFlags_Selected : 0), "%s", n.name.c_str());
      if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) scene.micSelectedGameUI = n.id;
      if (editing && n.kind != Kind::Canvas && ImGui::BeginDragDropSource()) {
          Drag payload{}; std::memcpy(payload.guid, n.id.data(), 36); payload.revision = scene.micSceneRevision;
          ImGui::SetDragDropPayload(Payload, &payload, sizeof payload); ImGui::TextUnformatted(n.name.c_str()); ImGui::EndDragDropSource();
      }
      if (editing && ImGui::BeginDragDropTarget()) {
          if (const auto* data = ImGui::AcceptDragDropPayload(Payload); data && data->DataSize == sizeof(Drag)) {
              Drag payload; std::memcpy(&payload, data->Data, sizeof payload);
              auto next = scene.micGameUI;
              if (payload.revision == scene.micSceneRevision) if (auto* child = Find(next, std::string_view(payload.guid, 36))) {
                  child->parent = n.id; Commit(scene, std::move(next));
              }
          }
          ImGui::EndDragDropTarget();
      }
      if (editing && ImGui::BeginPopupContextItem()) {
          scene.micSelectedGameUI = n.id;
          CreateMenu(scene, n.id);
          if (ImGui::MenuItem("Duplicate subtree")) {
              try {
                  auto next = scene.micGameUI;
                  const auto ids = Subtree(next, n.id);
                  if (next.size() + ids.size() <= MaxNodes) {
                      std::map<std::string, std::string> remap;
                      for (const auto& id : ids) remap.emplace(id, scene_object_ids::New());
                      for (auto copy : list) if (ids.contains(copy.id)) {
                          if (copy.id == n.id) copy.name = copy.name.substr(0, 123) + " Copy";
                          copy.id = remap.at(copy.id);
                          if (const auto it = remap.find(copy.parent); it != remap.end()) copy.parent = it->second;
                          next.push_back(std::move(copy));
                      }
                      Commit(scene, std::move(next)); scene.micSelectedGameUI = remap.at(n.id);
                  }
              }
              catch (const std::exception& e) { Logger::log(1, "Game UI: %s\n", e.what()); }
          }
          if (ImGui::MenuItem("Delete subtree")) {
              auto next = scene.micGameUI;
              const auto ids = Subtree(next, n.id);
              std::erase_if(next, [&](const auto& node) { return ids.contains(node.id); });
              Commit(scene, std::move(next)); scene.micSelectedGameUI.clear();
          }
          ImGui::EndPopup();
      }
      if (open) {
          if (!leaf) for (const auto* child : children.at(n.id)) self(self, *child);
          ImGui::TreePop();
      }
      ImGui::PopID();
      };
  for (const auto* root : children[""]) draw(draw, *root);
  ImGui::TreePop();
}

bool DrawInspector(ModelInstanceCamData& scene, bool editing) {
  const auto* node = Find(scene.micGameUI, scene.micSelectedGameUI);
  if (!node) return false;
  auto n = *node;
  ImGui::PushID(n.id.c_str());
  ImGui::Text("UI %s", Kinds[int(n.kind)]);
  ImGui::TextDisabled("%s", n.id.c_str());
  ImGui::BeginDisabled(!editing);
  const auto assetDrop = [&](std::string& field, bool font) {
    if (!editing || !scene.micProjectScripts || !ImGui::BeginDragDropTarget()) return false;
    bool accepted = false;
    const auto& project = *scene.micProjectScripts;
    if (const auto* payload = ImGui::AcceptDragDropPayload(scripting::editor::AssetDragType)) {
      const auto ref = scripting::editor::DecodeAssetDrag(payload->Data, payload->DataSize, project.ProjectRevision());
      if ((font ? ref.ends_with(".ttf") : (ref.ends_with(".png") || ref.ends_with(".jpg") || ref.ends_with(".jpeg"))) &&
          prefab::ResolveAsset(project.Directory(), ref)) { field = ref; accepted = true; }
    }
    ImGui::EndDragDropTarget();
    return accepted;
  };
  bool changed = ImGui::InputText("Name", &n.name, ImGuiInputTextFlags_EnterReturnsTrue);
  changed |= ImGui::Checkbox("Visible", &n.visible); changed |= ImGui::Checkbox("Enabled", &n.enabled);
  if (n.kind == Kind::Panel) changed |= ImGui::Checkbox("Modal mouse input", &n.modal);
  if (n.kind == Kind::ScrollView) {
    changed |= ImGui::InputFloat("Content height", &n.contentHeight, 0, 0, "%.1f", ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= ImGui::InputFloat("Content width (0 = vertical only)", &n.contentWidth, 0, 0, "%.1f", ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= ImGui::ColorEdit4("Scroll indicator", &n.fillColor.x);
  }
  changed |= ImGui::InputInt("Z Order", &n.zOrder);
  auto& t = n.transform;
  if (n.kind == Kind::Canvas) changed |= ImGui::InputFloat2("Reference resolution", &n.referenceSize.x, "%.0f", ImGuiInputTextFlags_EnterReturnsTrue);
  else {
    changed |= ImGui::InputFloat2("Anchor min", &t.anchorMin.x, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= ImGui::InputFloat2("Anchor max", &t.anchorMax.x, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= ImGui::InputFloat2("Pivot", &t.pivot.x, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= ImGui::InputFloat2("Position", &t.position.x, "%.2f", ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= ImGui::InputFloat2("Size", &t.size.x, "%.2f", ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= ImGui::InputFloat2("Scale", &t.scale.x, "%.2f", ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= ImGui::ColorEdit4("Color", &n.color.x);
  }
  if (UsesFont(n.kind)) {
    if (HasText(n.kind)) changed |= ImGui::InputText(n.kind == Kind::TextInput ? "Initial text (UTF-8, max 256 bytes)" : "Text", &n.text, ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= ImGui::InputText("Font (Assets-relative TTF)", &n.font, ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= assetDrop(n.font, true);
    changed |= ImGui::InputFloat("Font size", &n.fontSize, 0, 0, "%.1f", ImGuiInputTextFlags_EnterReturnsTrue);
  }
  if (IsPointerControl(n.kind)) {
    changed |= ImGui::ColorEdit4("Hover", &n.hoverColor.x); changed |= ImGui::ColorEdit4("Pressed", &n.pressColor.x);
  }
  if (n.kind == Kind::Image) {
    changed |= ImGui::InputText("Image (Assets-relative)", &n.image, ImGuiInputTextFlags_EnterReturnsTrue);
    changed |= assetDrop(n.image, false);
  }
  if (n.kind == Kind::Dropdown) {
    int remove = -1;
    for (int i = 0; i < static_cast<int>(n.options.size()); ++i) {
      ImGui::PushID(i);
      if (ImGui::RadioButton("##Default option", n.selectedOption == i)) { n.selectedOption = i; changed = true; }
      ImGui::SameLine();
      changed |= ImGui::InputText("Option", &n.options[i], ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::SameLine(); ImGui::BeginDisabled(n.options.size() == 1);
      if (ImGui::SmallButton("Remove")) remove = i;
      ImGui::EndDisabled(); ImGui::PopID();
    }
    if (remove >= 0) {
      n.options.erase(n.options.begin() + remove);
      if (remove < n.selectedOption) --n.selectedOption;
      n.selectedOption = (std::min)(n.selectedOption, static_cast<int>(n.options.size()) - 1);
      changed = true;
    }
    ImGui::BeginDisabled(n.options.size() >= MaxDropdownOptions);
    if (ImGui::Button("Add option")) { n.options.push_back("New option"); changed = true; }
    ImGui::EndDisabled();
    ImGui::TextDisabled("1-8 options, 1-80 UTF-8 bytes per label");
  }
  if (n.kind == Kind::Checkbox) {
    changed |= ImGui::Checkbox("Checked", &n.checked);
    changed |= ImGui::ColorEdit4("Mark", &n.fillColor.x);
  }
  if (n.kind == Kind::Slider) {
    changed |= ImGui::ColorEdit4("Fill", &n.fillColor.x);
    float range[]{n.minimum, n.maximum};
    if (ImGui::InputFloat2("Min / max", range, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue) &&
        std::isfinite(range[0]) && std::isfinite(range[1]) && range[0] < range[1]) {
      n.minimum = range[0]; n.maximum = range[1];
      n.value = std::clamp(n.value, n.minimum, n.maximum); changed = true;
    }
    changed |= ImGui::InputFloat("Value", &n.value, 0, 0, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue);
  }
  if (n.kind == Kind::ProgressBar) {
    changed |= ImGui::ColorEdit4("Fill", &n.fillColor.x);
    if (ImGui::InputFloat("Maximum", &n.maximum, 0, 0, "%.2f", ImGuiInputTextFlags_EnterReturnsTrue)) {
      n.value = std::min(n.value, n.maximum); changed = true;
    }
    changed |= ImGui::InputFloat("Value", &n.value, 0, 0, "%.2f", ImGuiInputTextFlags_EnterReturnsTrue);
    // Commit the binding as a unit so partially entered GUIDs do not enter scene history.
    if (ImGui::Button("Edit progress binding")) ImGui::OpenPopup("Binding");
    if (ImGui::BeginPopup("Binding")) {
      static ProgressBinding draft;
      if (ImGui::IsWindowAppearing()) draft = n.progressBinding.value_or(ProgressBinding{});
      ImGui::InputText("GameObject GUID", &draft.object);
      ImGui::InputText("Value variable", &draft.value);
      ImGui::InputText("Maximum variable (optional)", &draft.maximum);
      auto proposed = n;
      proposed.progressBinding = draft;
      proposed.progressBinding->object = scene_object_ids::Canonical(draft.object);
      ImGui::BeginDisabled(!ValidateNode(proposed));
      if (ImGui::Button("Apply")) { n = std::move(proposed); changed = true; ImGui::CloseCurrentPopup(); }
      ImGui::EndDisabled(); ImGui::SameLine();
      if (ImGui::Button("Remove")) { n.progressBinding.reset(); changed = true; ImGui::CloseCurrentPopup(); }
      ImGui::EndPopup();
    }
  }
  ImGui::EndDisabled(); ImGui::PopID();
  if (changed && editing) {
    auto next = scene.micGameUI; *Find(next, n.id) = std::move(n); Commit(scene, std::move(next));
  }
  return true;
}

void EditorAssets::Update(VkRenderData& rd, const ModelInstanceCamData& scene) {
  const auto project = scene.micProjectScripts ? scene.micProjectScripts->Directory() : std::filesystem::path{};
  decltype(mKeys) keys;
  for (const auto& n : scene.micGameUI) {
    if (n.kind == Kind::Image && !n.image.empty()) keys.emplace(Kind::Image, n.image);
    if (UsesFont(n.kind)) keys.emplace(Kind::Text, n.font);
  }
  if (project == mProject && keys == mKeys) return;
  Clear();
  mProject = project;
  mKeys = std::move(keys);
  if (!mKeys.empty()) mAssets.PrepareAssets(rd, project, {&scene.micGameUI});
}

void EditorAssets::Clear() {
  for (const auto& [view, descriptor] : mDescriptors) if (descriptor) ImGui_ImplVulkan_RemoveTexture(descriptor);
  mDescriptors.clear();
  mAssets.ClearAssets();
  mKeys.clear();
  mProject.clear();
}

VkDescriptorSet EditorAssets::Descriptor(const VkTextureData& texture) {
  const auto [it, inserted] = mDescriptors.try_emplace(texture.imageView);
  if (inserted) it->second = ImGui_ImplVulkan_AddTexture(texture.sampler, texture.imageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  return it->second;
}

void DrawEditor(ModelInstanceCamData& scene, EditorAssets& assets) {
  if (!ImGui::Begin("UI Editor")) { ImGui::End(); return; }
  ImGui::TextUnformatted("Drag to move; Shift-drag to resize. Escape cancels.");
  const auto p = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
  const Rect view{{p.x,p.y},{std::max(1.0f,avail.x),std::max(1.0f,avail.y)}};
  const auto layout = Layout(scene.micGameUI, view);
  std::optional<Document> preview;
  bool committed = false;
  auto* draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(p, {p.x+view.size.x,p.y+view.size.y}, true);
  static std::string dragId;
  static const ModelInstanceCamData* owner = nullptr;
  static std::uint64_t sceneRevision = 0;
  static Transform initial;
  static glm::vec2 positionScale{1}, sizeScale{1};
  static bool resize = false;
  static int lastDragFrame = -1;
  static glm::vec2 dragStart{};
  if (lastDragFrame != ImGui::GetFrameCount() - 1) dragId.clear();
  lastDragFrame = ImGui::GetFrameCount();
  ImGui::InvisibleButton("surface", {view.size.x,view.size.y});
  const auto mouse = ImGui::GetIO().MousePos;
  if (ImGui::IsItemClicked()) {
    dragId.clear();
    for (auto it = layout.rbegin(); it != layout.rend(); ++it) {
      const auto& n = scene.micGameUI[it->index];
      if (!it->VisibleBounds().contains({mouse.x,mouse.y})) continue;
      scene.micSelectedGameUI = n.id;
      if (n.kind != Kind::Canvas) {
        dragId = n.id; owner = &scene; sceneRevision = scene.micSceneRevision;
        initial = n.transform;
        dragStart = {mouse.x, mouse.y};
        resize = ImGui::GetIO().KeyShift; sizeScale = it->pixelScale; positionScale = sizeScale / n.transform.scale;
      }
      break;
    }
  }
  if (owner != &scene || sceneRevision != scene.micSceneRevision || ImGui::GetIO().AppFocusLost ||
      ImGui::IsKeyPressed(ImGuiKey_Escape)) dragId.clear();
  if (!dragId.empty()) {
    const bool active = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const bool released = !active && ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    if ((active || released) && ImGui::IsMousePosValid(&mouse)) {
      auto delta = glm::vec2(mouse.x, mouse.y) - dragStart;
      const auto threshold = ImGui::GetIO().MouseDragThreshold;
      if (glm::dot(delta, delta) < threshold * threshold) delta = glm::vec2(0);
      auto next = scene.micGameUI;
      if (auto* n = Find(next, dragId)) {
        auto& t = n->transform;
        // If another editor operation changed the base transform, don't overwrite it.
        if (t.position == initial.position && t.size == initial.size && t.scale == initial.scale &&
            t.pivot == initial.pivot && t.anchorMin == initial.anchorMin && t.anchorMax == initial.anchorMax) {
          if (resize) {
            t.size = glm::clamp(initial.size + delta / sizeScale, glm::vec2(0), glm::vec2(32768));
            // Compensate for the pivot so resizing moves the bottom-right corner only.
            t.position = initial.position + (t.size - initial.size) * t.scale * t.pivot;
          } else t.position = initial.position + delta / positionScale;
          t.position = glm::clamp(t.position, glm::vec2(-32768), glm::vec2(32768));
          if (t.position != initial.position || t.size != initial.size) {
            if (released) { Commit(scene, std::move(next)); committed = true; }
            else preview = std::move(next);
          }
        }
      }
    }
    if (!active) dragId.clear();
  }
  const auto& drawing = preview ? *preview : scene.micGameUI;
  // Use the real layout for the entire subtree, not a screen-space offset on just the selected node.
  for (const auto& e : (preview || committed ? Layout(drawing, view) : layout)) {
    if (e.VisibleBounds().Empty()) continue;
    const auto c = e.clip.origin + e.clip.size;
    draw->PushClipRect({e.clip.origin.x, e.clip.origin.y}, {c.x, c.y}, true);
    const auto& n = drawing[e.index];
    const ImVec2 a{e.bounds.origin.x,e.bounds.origin.y}, b{a.x+e.bounds.size.x,a.y+e.bounds.size.y};
    const auto color = [](glm::vec4 c) { return ImGui::ColorConvertFloat4ToU32({c.r,c.g,c.b,c.a}); };
    if (n.kind == Kind::Panel || n.kind == Kind::Button || n.kind == Kind::ProgressBar || n.kind == Kind::TextInput || n.kind == Kind::Dropdown || n.kind == Kind::ScrollView) draw->AddRectFilled(a,b,color(n.color));
    if (n.kind == Kind::ProgressBar) draw->AddRectFilled(a,{a.x+e.bounds.size.x*n.value/n.maximum,b.y},color(n.fillColor));
    if (n.kind == Kind::Checkbox || n.kind == Kind::Slider) {
      const auto quad = [&](Rect rect, glm::vec4 tint) {
        const auto end = rect.origin + rect.size;
        draw->AddRectFilled({rect.origin.x,rect.origin.y}, {end.x,end.y}, color(tint));
      };
      if (n.kind == Kind::Checkbox) {
        const auto geometry = LayoutCheckbox(e);
        quad(geometry.box, n.color);
        if (n.checked) quad(geometry.mark, n.fillColor);
      } else {
        const auto geometry = LayoutSlider(n, e);
        quad(geometry.track, n.color); quad(geometry.fill, n.fillColor); quad(geometry.thumb, n.hoverColor);
      }
    }
    for (auto axis : {ScrollAxis::X, ScrollAxis::Y}) if (const auto thumb = ScrollThumb(n, e, axis)) {
      const auto end = thumb->origin + thumb->size;
      draw->AddRectFilled({thumb->origin.x, thumb->origin.y}, {end.x, end.y}, color(n.fillColor));
    }
    bool imageShown = false;
    assets.Assets().VisitPreview(n, e, [&](Rect rect, glm::vec4 tint, const VkTextureData& texture, glm::vec2 lo, glm::vec2 hi) {
      if (const auto descriptor = assets.Descriptor(texture)) {
        const auto end = rect.origin + rect.size;
        draw->AddImage(reinterpret_cast<ImTextureID>(descriptor), {rect.origin.x,rect.origin.y}, {end.x,end.y},
            {lo.x,lo.y}, {hi.x,hi.y}, color(tint));
        imageShown = true;
      }
    });
    if (n.kind == Kind::Canvas || (n.kind == Kind::Image && !imageShown) || n.id == scene.micSelectedGameUI)
      draw->AddRect(a,b,n.id == scene.micSelectedGameUI ? IM_COL32(255,215,100,255) : IM_COL32(128,128,128,255));
    draw->PopClipRect();
  }
  draw->PopClipRect();
  ImGui::End();
}
} // namespace game_ui
