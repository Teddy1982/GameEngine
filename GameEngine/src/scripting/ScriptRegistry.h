#pragma once

#include <memory>

#include "ScriptComponent.h"

namespace scripting {

struct ScriptProperty {
  std::string name;
  ScriptValue value;
  ScriptPropertyMetadata metadata;
};

inline ScriptProperty Property(std::string name, ScriptValue value, ScriptPropertyMetadata metadata = {}) {
  return {std::move(name), std::move(value), std::move(metadata)};
}

struct ScriptPropertyList { std::vector<ScriptProperty> values; };

struct ScriptClass {
  std::string displayName;
  ScriptVariables defaults;
  std::unique_ptr<ScriptComponent> (*create)();
  ScriptPropertyMetadataMap metadata;
  std::string sourceFile; // UTF-8 __FILE__, not persisted in scenes.
};

class ScriptRegistry {
public:
  template<class T>
  bool Register(std::string classId, std::string displayName, ScriptVariables defaults = {}) {
    static_assert(std::is_base_of_v<ScriptComponent, T>);
    return Add(std::move(classId), {std::move(displayName), std::move(defaults),
        []() -> std::unique_ptr<ScriptComponent> { return std::make_unique<T>(); }, {}, std::exchange(mSource, {})});
  }

  template<class T, class Properties>
    requires std::is_same_v<std::remove_cvref_t<Properties>, ScriptPropertyList>
  bool Register(std::string classId, std::string displayName, Properties&& descriptors) {
    auto properties = std::forward<Properties>(descriptors);
    ScriptClass entry{std::move(displayName), {}, []() -> std::unique_ptr<ScriptComponent> { return std::make_unique<T>(); }, {}, std::exchange(mSource, {})};
    for (auto& property : properties.values) {
      const auto& meta = property.metadata;
      if ((meta.minimum && !std::isfinite(*meta.minimum)) || (meta.maximum && !std::isfinite(*meta.maximum)) ||
          (meta.minimum && meta.maximum && *meta.minimum > *meta.maximum) ||
          (meta.step && (!std::isfinite(*meta.step) || *meta.step <= 0.0)) || !PropertyValueAllowed(property.value, &meta)) return false;
      if (!meta.enumLabels.empty()) {
        if (!std::holds_alternative<ScriptEnum>(property.value) || meta.enumLabels.size() > 128) return false;
        for (const auto& [code, label] : meta.enumLabels)
          if (label.empty() || label.size() > 128 || label.find('\0') != label.npos) return false;
      }
      if (!entry.defaults.try_emplace(property.name, std::move(property.value)).second) return false;
      entry.metadata.emplace(std::move(property.name), std::move(property.metadata));
    }
    return Add(std::move(classId), std::move(entry));
  }

  const ScriptClass* Find(std::string_view classId) const {
    const auto it = mClasses.find(classId);
    return it == mClasses.end() ? nullptr : &it->second;
  }
  const auto& Classes() const { return mClasses; }
  void SetRegistrationSource(std::string_view file) { mSource = file; }

private:
  bool Add(std::string classId, ScriptClass scriptClass) {
    if (classId.empty() || scriptClass.displayName.empty()) return false;
    for (const auto& [name, value] : scriptClass.defaults) {
      if (!IsValidName(name) || !IsValidValue(value)) return false;
    }
    return mClasses.try_emplace(std::move(classId), std::move(scriptClass)).second;
  }
  std::map<std::string, ScriptClass, std::less<>> mClasses;
  std::string mSource;
};

} // namespace scripting
