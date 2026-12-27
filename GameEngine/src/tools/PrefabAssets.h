#pragma once

#include <filesystem>
#include <functional>
#include <span>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include "../model/InstanceSettings.h"

class AssimpInstance;
class AssimpModel;

namespace prefab {

struct Asset {
  std::string name;
  InstanceSettings settings; // isModelFile uses an Assets-relative reference in this DTO.
};

// Model and direct audio references use relative paths inside the active project's Assets directory.
std::optional<std::filesystem::path> ResolveAsset(const std::filesystem::path& project, std::string_view reference);
std::optional<std::string> MakeAssetReference(const std::filesystem::path& project, const std::filesystem::path& file);
std::optional<std::filesystem::path> Directory(const std::filesystem::path& project);
std::optional<std::string> Reference(const std::filesystem::path& project, const std::filesystem::path& file);
std::optional<Asset> Read(const std::filesystem::path& project, std::string_view reference);
// Intersect a rendered Vulkan view ray with the editor's XZ placement plane.
// Pixel coordinates and rectangle are in framebuffer units, with the origin at top left.
std::optional<glm::vec3> ViewportPlacement(const glm::mat4& projectionView,
    glm::vec2 pixel, glm::vec2 origin, glm::vec2 size);
// Restore only authored, per-instance prefab fields; placement, name, model and scene ownership stay intact.
InstanceSettings RevertedInstance(const InstanceSettings& current, const InstanceSettings& resolvedPrefab);
// Creates a new file without replacing an existing prefab. Name must be a single .prefab filename.
bool Create(const std::filesystem::path& project, std::string_view reference, const Asset& asset);

// Update the existing v1 asset's Revert fields. Model/audio paths must be Assets-relative.
bool ApplySettings(const std::filesystem::path& project, std::string_view reference, const InstanceSettings& instance);

// V2: implicit node IDs are zero-based indices. Parents must precede their children.
// The root pose is world-space; all child poses are local to their parent.
inline constexpr std::size_t MaxTreeNodes = 128;
struct LocalObjectLink {
  std::string name;
  std::size_t target;
  std::optional<std::size_t> slot; // Absent: variable; otherwise a component property override.
};
struct TreeNode {
  Asset asset;
  std::optional<std::size_t> parent;
  std::vector<LocalObjectLink> objectLinks;
};
using Tree = std::vector<TreeNode>;

// Read and validate a complete subtree, including project-local model/direct audio files.
std::optional<Tree> ReadTree(const std::filesystem::path& project, std::string_view reference);
bool CreateTree(const std::filesystem::path& project, std::string_view reference, const Tree& tree);
// Compose world settings without creating persistent scene identities or doing file I/O.
std::optional<std::vector<InstanceSettings>> ComposeTreeSettings(const Tree& tree,
    std::optional<scripting::ScriptObjectTransform> rootPose = {});
// Return world-space settings with fresh GUIDs and remapped hierarchy and script links.
// This does not load models; the caller must still check residency and parenting compatibility.
std::optional<std::vector<InstanceSettings>> PrepareTree(const Tree& tree,
    std::optional<scripting::ScriptObjectTransform> rootPose = {});

// Snapshot the root and every live member whose authored parent chain reaches it.
// The resolver supplies the node name and asset-local settings, retaining its world pose.
// An external root parent is omitted. Invalid edges reachable from the root reject the whole export.
using TreeAssetResolver = std::function<std::optional<Asset>(AssimpInstance&)>;
std::optional<Tree> CaptureEditorTree(std::span<const std::shared_ptr<AssimpInstance>> scene,
    AssimpInstance& root, const TreeAssetResolver& resolve);

using ResidentModels = std::map<std::string, std::shared_ptr<AssimpModel>, std::less<>>;

// Exact key first. On Windows accept case variants only when they identify the same project-local file.
std::shared_ptr<AssimpModel> FindResidentModel(const std::filesystem::path& project,
    const ResidentModels& resident, std::string_view reference);

// Stage a whole tree off-scene; no model is loaded here.
// A missing model, bad clip index, unresolved direct audio file or invalid parent endpoint rejects the whole group.
std::optional<std::vector<std::shared_ptr<AssimpInstance>>> StageEditorTree(const std::filesystem::path& project,
    const Tree& tree, const ResidentModels& resident, std::optional<glm::vec3> position = {}, std::string* error = nullptr);

// Gather link metadata by root ID, independently of editable hierarchy/asset availability.
std::vector<std::shared_ptr<AssimpInstance>> LinkedEditorMembers(
    std::span<const std::shared_ptr<AssimpInstance>> scene, const PrefabInstanceLink& link);
// Revert only supported settings. Require original topology, exact resident models and unique template names.
std::optional<std::vector<InstanceSettings>> RevertEditorTree(
    std::span<const std::shared_ptr<AssimpInstance>> members,
    std::span<const std::shared_ptr<AssimpInstance>> stagedSource, const PrefabInstanceLink& link);

// Restore only internal parent IDs of a complete matched group. Validate the prospective full scene.
// Result order matches members; world transforms and all other settings are unchanged.
std::optional<std::vector<InstanceSettings>> RestoreEditorTreeParents(
    std::span<const std::shared_ptr<AssimpInstance>> scene,
    std::span<const std::shared_ptr<AssimpInstance>> members,
    std::span<const std::shared_ptr<AssimpInstance>> stagedSource, const PrefabInstanceLink& link);

// Write supported settings from an entire linked group to its existing v2 asset. No scene changes.
bool ApplyEditorTree(const std::filesystem::path& project, const PrefabInstanceLink& link,
    std::span<const std::shared_ptr<AssimpInstance>> members, const ResidentModels& resident,
    const TreeAssetResolver& resolve);

} // namespace prefab
