#pragma once

#include <cstring>

#include "../scripting/ScriptRegistry.h"

namespace scripting::editor {

enum class SlotEdit { Enable, Disable, MoveUp, MoveDown, ResetKnown, Remove };

// One operation on one slot. The inspector commits the before/after pair via
// the existing instance settings history, never by rewriting the scene file.
inline bool EditSlot(ScriptSettings& settings, std::size_t i, SlotEdit edit, const ScriptClass* type = nullptr) {
  auto& components = settings.components;
  if (i >= components.size()) return false;
  auto& slot = components[i];
  switch (edit) {
    case SlotEdit::Enable:
    case SlotEdit::Disable: {
      const bool enabled = edit == SlotEdit::Enable;
      if (slot.enabled == enabled) return false;
      slot.enabled = enabled;
      return true;
    }
    case SlotEdit::MoveUp:
      if (i == 0) return false;
      std::swap(components[i - 1], slot);
      return true;
    case SlotEdit::MoveDown:
      if (i + 1 == components.size()) return false;
      std::swap(slot, components[i + 1]);
      return true;
    case SlotEdit::ResetKnown: {
      if (!type) return false;
      bool changed = false;
      for (const auto& [key, unused] : type->defaults) {
        changed |= slot.overrides.erase(key) != 0;
        changed |= slot.opaqueOverrides.erase(key) != 0;
      }
      return changed;
    }
    case SlotEdit::Remove:
      components.erase(components.begin() + i);
      return true;
  }
  return false;
}

inline constexpr char HierarchyDragType[] = "HIERARCHY_ITEM";
struct HierarchyDragPayload {
  std::uint64_t object, scene, project;
};

inline std::uint64_t DecodeHierarchyDrag(const void* data, int size,
    std::uint64_t scene, std::uint64_t project) {
  if (!data || size != static_cast<int>(sizeof(HierarchyDragPayload))) return 0;
  HierarchyDragPayload payload{};
  std::memcpy(&payload, data, sizeof(payload));
  return payload.scene == scene && payload.project == project ? payload.object : 0;
}

inline constexpr char AssetDragType[] = "PROJECT_ASSET_REF";
inline std::string_view DecodeAssetDrag(const void* data, int size, std::uint64_t projectRevision) {
  constexpr auto header = static_cast<int>(sizeof(projectRevision));
  if (!data || size <= header || size > header + 260) return {};
  std::uint64_t revision{};
  std::memcpy(&revision, data, header);
  const std::string_view value(static_cast<const char*>(data) + header, size - header);
  return revision == projectRevision && detail::IsAssetReferencePath(value) ? value : std::string_view{};
}

// Converts an Assets-relative path to the individual catalog's key.
template<class Ref> std::optional<Ref> FromAssetPath(std::string_view path) {
  if (!detail::IsAssetReferencePath(path)) return {};
  if constexpr (std::is_same_v<Ref, PrefabReference>) {
    if (!path.starts_with("Prefabs/")) return {};
    path.remove_prefix(sizeof("Prefabs/") - 1);
  } else if constexpr (std::is_same_v<Ref, SceneReference>) {
    constexpr std::string_view prefix = "Scenes/", suffix = ".scene.yml";
    if (!path.starts_with(prefix) || !path.ends_with(suffix) || path.size() <= prefix.size() + suffix.size()) return {};
    path.remove_prefix(prefix.size()); path.remove_suffix(suffix.size());
  }
  Ref ref{std::string(path)};
  return detail::ValidReference(ref) ? std::optional(std::move(ref)) : std::nullopt;
}

struct AttachmentTarget {
  std::string project, classId;
  std::uint64_t scene = 0, projectRevision = 0, object = 0, module = 0;
  bool Matches(std::string_view activeProject, std::uint64_t currentScene, std::uint64_t currentRevision,
               std::uint64_t activeObject) const {
    return project == activeProject && scene == currentScene && projectRevision == currentRevision &&
        object != 0 && object == activeObject;
  }
};

} // namespace scripting::editor
