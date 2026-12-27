#include "GameUIYaml.h"
#include "../tools/SceneObjectIds.h"

#include <array>
#include <set>
#include <string_view>

namespace game_ui {
namespace {
constexpr std::array<const char*, 11> Kinds{"canvas", "panel", "text", "image", "button", "progress-bar", "checkbox", "slider", "text-input", "dropdown", "scroll-view"};

template<class V> V ReadVec(const YAML::Node& row, const char* key, V value) {
  const auto node = row[key];
  if (!node) return value;
  if (!node.IsSequence() || node.size() != static_cast<std::size_t>(value.length())) throw YAML::BadConversion(node.Mark());
  for (int i = 0; i < value.length(); ++i) value[i] = node[i].as<float>();
  return value;
}
template<class V> YAML::Node WriteVec(const V& value) {
  YAML::Node out(YAML::NodeType::Sequence);
  out.SetStyle(YAML::EmitterStyle::Flow);
  for (int i = 0; i < value.length(); ++i) out.push_back(value[i]);
  return out;
}
template<class T> void Read(const YAML::Node& row, const char* key, T& value) {
  if (const auto field = row[key]) value = field.as<T>();
}
} // namespace

std::optional<Document> Decode(const YAML::Node& field) {
  try {
    if (!field.IsDefined()) return Document{};
    if (!field.IsMap() || field.size() != 2 || field["version"].as<int>() != 1) return {};
    if (!field["nodes"].IsDefined()) return {};
    const auto nodes = field["nodes"];
    if (!nodes.IsSequence() || nodes.size() > MaxNodes) return {};
    Document result;
    for (const auto& row : nodes) {
      if (!row.IsMap()) return {};
      static const std::set<std::string_view> allowed{"id","parent","name","kind","anchor-min","anchor-max","pivot",
          "position","size","scale","reference-size","visible","enabled","z-order","color","hover-color","press-color",
          "fill-color","text","image","font","font-size","value","maximum","progress-binding","modal","checked","minimum","options","selected-option","content-height","content-width"};
      std::set<std::string> seen;
      for (const auto& item : row) {
        const auto key = item.first.as<std::string>();
        if (allowed.find(key) == allowed.end() || !seen.insert(key).second) return {};
      }
      Node n;
      n.id = scene_object_ids::Canonical(row["id"].as<std::string>());
      n.name = row["name"].as<std::string>();
      if (const auto parent = row["parent"]) {
        n.parent = scene_object_ids::Canonical(parent.as<std::string>());
        if (n.parent.empty()) return {};
      }
      const auto kind = row["kind"].as<std::string>();
      std::size_t index = 0;
      while (index < Kinds.size() && kind != Kinds[index]) ++index;
      if (index == Kinds.size()) return {};
      n.kind = static_cast<Kind>(index);
      if (n.kind == Kind::Dropdown) {
        const auto options = row["options"];
        if (!options.IsSequence() || options.size() > MaxDropdownOptions) return {};
        for (const auto& option : options) {
          if (!option.IsScalar()) return {};
          n.options.push_back(option.as<std::string>());
        }
        Read(row, "selected-option", n.selectedOption);
      } else if (row["options"] || row["selected-option"]) return {};
      if (n.kind == Kind::ScrollView) {
        n.contentHeight = row["content-height"].as<float>();
        Read(row, "content-width", n.contentWidth);
      } else if (row["content-height"] || row["content-width"]) return {};
      if (row["minimum"]) {
        if (n.kind != Kind::Slider) return {};
        Read(row, "minimum", n.minimum);
      }
      if (row["checked"]) {
        if (n.kind != Kind::Checkbox) return {};
        Read(row, "checked", n.checked);
      }
      auto& t = n.transform;
      t.anchorMin = ReadVec(row, "anchor-min", t.anchorMin); t.anchorMax = ReadVec(row, "anchor-max", t.anchorMax);
      t.pivot = ReadVec(row, "pivot", t.pivot); t.position = ReadVec(row, "position", t.position);
      t.size = ReadVec(row, "size", t.size); t.scale = ReadVec(row, "scale", t.scale);
      n.referenceSize = ReadVec(row, "reference-size", n.referenceSize);
      n.color = ReadVec(row, "color", n.color); n.hoverColor = ReadVec(row, "hover-color", n.hoverColor);
      n.pressColor = ReadVec(row, "press-color", n.pressColor); n.fillColor = ReadVec(row, "fill-color", n.fillColor);
      Read(row, "modal", n.modal); Read(row, "visible", n.visible); Read(row, "enabled", n.enabled); Read(row, "z-order", n.zOrder);
      Read(row, "text", n.text); Read(row, "image", n.image); Read(row, "font", n.font);
      Read(row, "font-size", n.fontSize); Read(row, "value", n.value); Read(row, "maximum", n.maximum);
      if (const auto binding = row["progress-binding"]) {
        if (!binding.IsMap() || binding.size() < 2 || binding.size() > 3) return {};
        n.progressBinding = ProgressBinding{scene_object_ids::Canonical(binding["object"].as<std::string>()),
            binding["value"].as<std::string>(), binding["maximum"].as<std::string>("")};
      }
      result.push_back(std::move(n));
    }
    if (!Validate(result)) return {};
    return result;
  } catch (const YAML::Exception&) { return {}; }
}

YAML::Node Encode(const Document& nodes) {
  if (!Validate(nodes)) return {};
  YAML::Node out, rows(YAML::NodeType::Sequence);
  out["version"] = 1;
  for (const auto& n : nodes) {
    YAML::Node row;
    row["id"] = n.id; row["name"] = n.name; row["kind"] = Kinds[static_cast<std::size_t>(n.kind)];
    if (!n.parent.empty()) row["parent"] = n.parent;
    const auto& t = n.transform;
    row["anchor-min"] = WriteVec(t.anchorMin); row["anchor-max"] = WriteVec(t.anchorMax);
    row["pivot"] = WriteVec(t.pivot); row["position"] = WriteVec(t.position);
    row["size"] = WriteVec(t.size); row["scale"] = WriteVec(t.scale);
    row["reference-size"] = WriteVec(n.referenceSize);
    row["color"] = WriteVec(n.color); row["hover-color"] = WriteVec(n.hoverColor);
    row["press-color"] = WriteVec(n.pressColor); row["fill-color"] = WriteVec(n.fillColor);
    if (n.modal) row["modal"] = true;
    if (n.kind == Kind::Checkbox) row["checked"] = n.checked;
    if (n.kind == Kind::Slider) row["minimum"] = n.minimum;
    if (n.kind == Kind::Dropdown) {
      row["options"] = n.options;
      row["selected-option"] = n.selectedOption;
    }
    if (n.kind == Kind::ScrollView) {
      row["content-height"] = n.contentHeight;
      if (n.contentWidth != 0) row["content-width"] = n.contentWidth;
    }
    row["visible"] = n.visible; row["enabled"] = n.enabled; row["z-order"] = n.zOrder;
    row["text"] = n.text; row["image"] = n.image; row["font"] = n.font;
    row["font-size"] = n.fontSize; row["value"] = n.value; row["maximum"] = n.maximum;
    if (n.progressBinding) {
      auto binding = row["progress-binding"];
      binding["object"] = n.progressBinding->object;
      binding["value"] = n.progressBinding->value;
      if (!n.progressBinding->maximum.empty()) binding["maximum"] = n.progressBinding->maximum;
    }
    rows.push_back(row);
  }
  out["nodes"] = rows;
  return out;
}
} // namespace game_ui
