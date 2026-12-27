#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct ExtendedInstanceSettings;

// Editor/scene identity; never a ScriptRuntime handle. Scoped to one authored scene.
namespace scene_object_ids {

/// Canonical lowercase GUID or empty for a missing/malformed key (including the nil GUID).
std::string Canonical(std::string_view text);

/// Generate a fresh authoring key. Throws on OS failure rather than publishing an unkeyed object.
std::string New();

/// Repair missing/malformed keys and replace all occurrences of ambiguous keys.
/// Returns the number of input rows changed; preserves existing unique keys (normalized to lowercase).
std::size_t Repair(std::vector<ExtendedInstanceSettings>& objects);

inline constexpr unsigned MaxParentDepth = 64;
struct Link {
  std::string_view id, parent;
  bool canLink;
};
// Return eligible parent indices. Unknown/ambiguous targets, disallowed endpoints,
// cycles and chains over MaxParentDepth do not produce a link for that child.
std::vector<std::optional<std::size_t>> ResolveParents(const std::vector<Link>& objects);

// A proposed link must not invalidate an already valid descendant edge.
bool CanReparent(std::vector<Link> objects, std::size_t child, std::string_view parent);

} // namespace scene_object_ids
