#include "SceneObjectIds.h"

#include <array>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <utility>

#include <objbase.h>

#include "../model/InstanceSettings.h"

namespace scene_object_ids {

std::string Canonical(std::string_view text) {
  const auto form = scripting::detail::ObjectGuidForm(text);
  if (!form) return {};
  std::string key(text);
  if (form == 2) for (auto& c : key) if (c >= 'A' && c <= 'F') c = static_cast<char>(c + ('a' - 'A'));
  return key;
}

std::string New() {
  GUID id{};
  if (FAILED(CoCreateGuid(&id))) throw std::runtime_error("Could not allocate a scene object ID");
  std::array<char, 37> text{};
  std::snprintf(text.data(), text.size(), "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
      id.Data1, static_cast<unsigned>(id.Data2), static_cast<unsigned>(id.Data3),
      static_cast<unsigned>(id.Data4[0]), static_cast<unsigned>(id.Data4[1]), static_cast<unsigned>(id.Data4[2]),
      static_cast<unsigned>(id.Data4[3]), static_cast<unsigned>(id.Data4[4]), static_cast<unsigned>(id.Data4[5]),
      static_cast<unsigned>(id.Data4[6]), static_cast<unsigned>(id.Data4[7]));
  auto key = Canonical(text.data());
  if (key.empty()) throw std::runtime_error("OS returned an invalid scene object ID");
  return key;
}

std::size_t Repair(std::vector<ExtendedInstanceSettings>& objects) {
  std::map<std::string, std::size_t, std::less<>> reserved;
  std::vector<std::string> keys;
  keys.reserve(objects.size());
  for (const auto& object : objects) {
    auto& key = keys.emplace_back(Canonical(object.isSceneObjectId));
    if (!key.empty()) ++reserved[key];
  }
  std::size_t changed = 0;
  for (std::size_t i = 0; i < objects.size(); ++i) {
    auto& key = keys[i];
    if (key.empty() || reserved.at(key) != 1) {
      do { key = New(); } while (!reserved.try_emplace(key, 1).second);
    }
    changed += objects[i].isSceneObjectId != key;
  }
  for (std::size_t i = 0; i < objects.size(); ++i) objects[i].isSceneObjectId = std::move(keys[i]);
  return changed;
}

std::vector<std::optional<std::size_t>> ResolveParents(const std::vector<Link>& objects) {
  std::map<std::string_view, std::optional<std::size_t>, std::less<>> indices;
  for (std::size_t i = 0; i < objects.size(); ++i) {
    if (objects[i].id.empty()) continue;
    auto [it, inserted] = indices.try_emplace(objects[i].id, i);
    if (!inserted) it->second.reset();
  }
  std::vector<std::optional<std::size_t>> direct(objects.size());
  for (std::size_t i = 0; i < objects.size(); ++i) {
    const auto& object = objects[i];
    if (!object.canLink || object.id.empty() || object.parent.empty()) continue;
    const auto self = indices.find(object.id), target = indices.find(object.parent);
    if (!self->second || target == indices.end() || !target->second || !objects[*target->second].canLink) continue;
    direct[i] = target->second;
  }
  auto validated = direct;
  for (std::size_t i = 0; i < objects.size(); ++i) {
    unsigned depth = 0;
    for (auto next = direct[i]; next; next = direct[*next]) {
      if (++depth > MaxParentDepth || *next == i) { validated[i].reset(); break; }
    }
  }
  return validated;
}

bool CanReparent(std::vector<Link> objects, std::size_t child, std::string_view parent) {
  if (child >= objects.size() || objects[child].id.empty() || objects[child].parent == parent) return false;
  if (parent.empty()) return true; // Allow clearing even a stale/invalid saved link.
  const auto before = ResolveParents(objects);
  objects[child].parent = parent;
  const auto after = ResolveParents(objects);
  if (!after[child]) return false;
  for (std::size_t i = 0; i < after.size(); ++i)
    if (i != child && before[i] && !after[i]) return false;
  return true;
}

} // namespace scene_object_ids
