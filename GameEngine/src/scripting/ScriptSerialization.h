#pragma once

#include <yaml-cpp/yaml.h>
#include <algorithm>

#include "ScriptTypes.h"
#include "../tools/Logger.h"

namespace scripting {

inline YAML::Node EncodeGameplayObject(const GameplayObjectSettings& settings) {
  YAML::Node node(YAML::NodeType::Map);
  if (!settings.tag.empty()) node["tag"] = settings.tag;
  if (settings.layer) node["layer"] = settings.layer;
  if (!settings.active) node["active"] = false;
  return node;
}

inline GameplayObjectSettings DecodeGameplayObject(const YAML::Node& node) {
  if (!node || !node.IsMap()) return {};
  auto tag = node["tag"].as<std::string>("");
  const auto layer = node["layer"].as<unsigned>(0);
  return {IsValidTag(tag) ? std::move(tag) : std::string{}, layer < MaxGameplayLayers ? layer : 0,
          node["active"].as<bool>(true)};
}

inline YAML::Node EncodeScriptVariables(const ScriptVariables& variables) {
  YAML::Node result(YAML::NodeType::Map);
  for (const auto& [name, value] : variables) {
    YAML::Node entry;
    entry["type"] = ValueTypes[value.index()];
    const auto sequence = [&](const auto& components) {
      YAML::Node vector(YAML::NodeType::Sequence);
      vector.SetStyle(YAML::EmitterStyle::Flow);
      for (int i = 0; i < std::decay_t<decltype(components)>::length(); ++i) vector.push_back(components[i]);
      entry["value"] = vector;
    };
    std::visit([&](const auto& typed) {
      using T = std::decay_t<decltype(typed)>;
      if constexpr (detail::IsScriptVector<T>) sequence(typed);
      else if constexpr (std::is_same_v<T, ScriptColor>) sequence(typed.rgba);
      else if constexpr (std::is_same_v<T, glm::quat>) sequence(glm::vec4(typed.x, typed.y, typed.z, typed.w));
      else if constexpr (std::is_same_v<T, ScriptEnum>) entry["value"] = typed.value;
      else if constexpr (std::is_same_v<T, GameObjectReference>) entry["value"] = typed.objectId;
      else if constexpr (std::is_same_v<T, SceneReference>) entry["value"] = typed.name;
      else if constexpr (std::is_same_v<T, PrefabReference> || std::is_same_v<T, AudioAssetReference> || std::is_same_v<T, ModelAssetReference> || std::is_same_v<T, TextureAssetReference>) entry["value"] = typed.path;
      else entry["value"] = typed;
    }, value);
    result[name] = entry;
  }
  return result;
}

template<class Vector>
inline Vector DecodeScriptVector(const YAML::Node& node) {
  Vector result(0);
  for (int i = 0; i < Vector::length(); ++i) result[i] = node[i].as<float>();
  return result;
}

inline bool DecodeScriptValue(const YAML::Node& entry, ScriptValue& result) {
  if (!entry.IsMap()) return false;
  const auto type = entry["type"].as<std::string>("");
  const auto value = entry["value"];
  if (!value) return false;
  if (type == "bool" && value.IsScalar()) result = value.as<bool>();
  else if (type == "int" && value.IsScalar()) result = value.as<int>();
  else if (type == "float" && value.IsScalar()) result = value.as<float>();
  else if (type == "string" && value.IsScalar()) result = value.as<std::string>();
  else if (type == "double" && value.IsScalar()) result = value.as<double>();
  else if (type == "vec2" && value.IsSequence() && value.size() == 2) result = DecodeScriptVector<glm::vec2>(value);
  else if (type == "vec3" && value.IsSequence() && value.size() == 3) result = DecodeScriptVector<glm::vec3>(value);
  else if (type == "vec4" && value.IsSequence() && value.size() == 4) result = DecodeScriptVector<glm::vec4>(value);
  else if (type == "color" && value.IsSequence() && value.size() == 4) result = ScriptColor{DecodeScriptVector<glm::vec4>(value)};
  else if (type == "quat" && value.IsSequence() && value.size() == 4) {
    const auto xyzw = DecodeScriptVector<glm::vec4>(value);
    result = glm::quat(xyzw.w, xyzw.x, xyzw.y, xyzw.z);
  }
  else if (type == "enum" && value.IsScalar()) result = ScriptEnum{value.as<int>()};
  else if (type == "gameobject-ref" && value.IsScalar()) result = GameObjectReference{value.as<std::string>()};
  else if (type == "prefab-ref" && value.IsScalar()) result = PrefabReference{value.as<std::string>()};
  else if (type == "scene-ref" && value.IsScalar()) result = SceneReference{value.as<std::string>()};
  else if (type == "audio-ref" && value.IsScalar()) result = AudioAssetReference{value.as<std::string>()};
  else if (type == "model-ref" && value.IsScalar()) result = ModelAssetReference{value.as<std::string>()};
  else if (type == "texture-ref" && value.IsScalar()) result = TextureAssetReference{value.as<std::string>()};
  else {
    return false;
  }
  return IsValidValue(result);
}

inline ScriptVariables DecodeScriptVariables(const YAML::Node& node) {
  ScriptVariables result;
  if (!node || !node.IsMap()) return result;
  for (const auto& entry : node) {
    const auto name = entry.first.IsScalar() ? entry.first.as<std::string>() : std::string{};
    ScriptValue value;
    try {
      if (IsValidName(name) && DecodeScriptValue(entry.second, value) && result.try_emplace(name, std::move(value)).second) continue;
    } catch (const YAML::Exception&) {
      // A malformed optional entry must not make the entire GameObject disappear.
    }
    Logger::log(1, "Script: ignoring invalid or duplicate variable/property '%s'\n", name.c_str());
  }
  return result;
}

inline YAML::Node EncodeScriptSettings(const ScriptSettings& settings) {
  YAML::Node result(YAML::NodeType::Map);
  if (!settings.variables.empty()) result["variables"] = EncodeScriptVariables(settings.variables);
  if (!settings.components.empty()) {
    YAML::Node components(YAML::NodeType::Sequence);
    for (const auto& slot : settings.components) {
      YAML::Node entry;
      entry["class"] = slot.classId;
      if (!slot.project.empty()) entry["project"] = slot.project;
      if (!slot.enabled) entry["enabled"] = false;
      if (!slot.overrides.empty() || !slot.opaqueOverrides.empty()) {
        auto properties = EncodeScriptVariables(slot.overrides);
        for (const auto& [key, yaml] : slot.opaqueOverrides) {
          if (!slot.overrides.contains(key)) properties[key] = YAML::Load(yaml);
        }
        entry["properties"] = properties;
      }
      components.push_back(entry);
    }
    result["components"] = components;
  }
  return result;
}

inline ScriptSettings DecodeScriptSettings(const YAML::Node& node) {
  ScriptSettings result;
  if (!node || !node.IsMap()) return result;
  result.variables = DecodeScriptVariables(node["variables"]);
  const auto components = node["components"];
  if (!components || !components.IsSequence()) return result;
  for (const auto& entry : components) {
    if (!entry.IsMap()) continue;
    const auto classNode = entry["class"];
    if (!classNode || !classNode.IsScalar()) continue;
    const auto classId = classNode.as<std::string>();
    if (classId.empty()) continue;
    // Keep unregistered classes (and their properties) so a build without them can still save the scene.
    try {
      const auto enabled = entry["enabled"];
      const auto project = entry["project"];
      const auto properties = entry["properties"];
      ScriptComponentSettings slot{classId, !enabled || enabled.as<bool>(), {}, project ? project.as<std::string>() : std::string{}};
      if (properties && properties.IsMap()) {
        for (const auto& prop : properties) {
          if (!prop.first.IsScalar()) continue;
          const auto key = prop.first.as<std::string>();
          if (slot.overrides.contains(key) || slot.opaqueOverrides.contains(key) || !prop.second.IsMap()) continue;
          try {
            ScriptValue value;
            if (IsValidName(key) && DecodeScriptValue(prop.second, value)) slot.overrides.emplace(key, std::move(value));
            else {
              const auto type = prop.second["type"].as<std::string>("");
              if (!type.empty() && std::ranges::find(ValueTypes, type) == std::end(ValueTypes) && prop.second["value"]) {
                slot.opaqueOverrides.emplace(key, YAML::Dump(prop.second));
              }
            }
          } catch (const YAML::Exception&) { /* Ignore malformed values of known types. */ }
        }
      }
      result.components.push_back(std::move(slot));
    } catch (const YAML::Exception&) {
      Logger::log(1, "Script: ignoring invalid component '%s'\n", classId.c_str());
    }
  }
  return result;
}

} // namespace scripting
