#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include "PrefabAssets.h"
#include "YamlParserTypes.h"
#include "../model/HierarchyPose.h"
#include "../model/AssimpInstance.h"

#include <cmath>
#include <fstream>
#include <set>

namespace fs = std::filesystem;
namespace prefab {
std::optional<glm::vec3> ViewportPlacement(const glm::mat4& projectionView,
    glm::vec2 pixel, glm::vec2 origin, glm::vec2 size) {
  const auto local = pixel - origin;
  if (!(size.x > 0 && size.y > 0 && local.x >= 0 && local.y >= 0 && local.x < size.x && local.y < size.y) ||
      !std::isfinite(size.x) || !std::isfinite(size.y)) return {};
  const auto xy = local / size * 2.0f - 1.0f; // Projection already includes Vulkan's Y flip.
  const auto determinant = glm::determinant(projectionView);
  if (!std::isfinite(determinant) || determinant == 0) return {};
  const auto inverse = glm::inverse(projectionView);
  const auto nearH = inverse * glm::vec4(xy, 0, 1);
  const auto farH = inverse * glm::vec4(xy, 1, 1);
  if (!(std::isfinite(nearH.w) && std::isfinite(farH.w) && nearH.w > 0 && farH.w > 0)) return {};
  const auto rayStart = glm::vec3(nearH) / nearH.w;
  const auto rayEnd = glm::vec3(farH) / farH.w;
  if (!scripting::IsFinite(rayStart) || !scripting::IsFinite(rayEnd)) return {};
  const auto ray = rayEnd - rayStart;
  if (std::abs(ray.y) <= 1e-5f) return {};
  const float t = -rayStart.y / ray.y;
  if (!(t >= 0 && t <= 1)) return {};
  const glm::vec3 point{rayStart.x + t * ray.x, 0, rayStart.z + t * ray.z};
  return scripting::IsFinite(point) ? std::optional(point) : std::nullopt;
}

namespace {
constexpr std::size_t MaxBytes = 256 * 1024;

std::string Utf8(const fs::path& path) {
  const auto text = path.generic_u8string();
  return {text.begin(), text.end()};
}

std::optional<fs::path> RelativePath(std::string_view text) {
  if (!scripting::detail::IsAssetReferencePath(text)) return {};
  const auto path = fs::path(std::u8string(text.begin(), text.end()));
  if (path.has_root_path()) return {};
  for (const auto& segment : path) {
    const auto name = segment.native();
    if (name.empty() || name.back() == L'.' || name.back() == L' ') return {}; // Includes '.' and '..'.
    auto base = name.substr(0, name.find(L'.'));
    for (auto& ch : base) if (ch >= L'a' && ch <= L'z') ch -= L'a' - L'A';
    if (base == L"NUL" || base == L"CON" || base == L"AUX" || base == L"PRN" ||
        base == L"CONIN$" || base == L"CONOUT$" ||
        (base.size() == 4 && (base.starts_with(L"COM") || base.starts_with(L"LPT")) &&
         ((base[3] >= L'0' && base[3] <= L'9') || base[3] == L'\u00b9' || base[3] == L'\u00b2' || base[3] == L'\u00b3'))) return {};
  }
  return path;
}

bool SamePath(const fs::path& a, const fs::path& b) {
  auto left = a, right = b;
  return CompareStringOrdinal(left.make_preferred().c_str(), -1, right.make_preferred().c_str(), -1, TRUE) == CSTR_EQUAL;
}

std::optional<fs::path> LocalPath(const fs::path& path) {
  std::error_code ec;
  const auto canonical = fs::weakly_canonical(path, ec);
  if (ec || !SamePath(path, canonical)) return {};
  return canonical;
}

std::optional<fs::path> Root(const fs::path& project) {
  if (project.empty() || !project.is_absolute() || !fs::is_directory(project)) return {};
  // The trusted project root can be spelled with a DOS short path (e.g. %TEMP%).
  // Refuse redirection below that anchor, including Assets itself.
  return LocalPath(fs::canonical(project) / "Assets");
}

std::optional<fs::path> PrefabPath(const fs::path& project, std::string_view reference) {
  const auto root = Root(project);
  const auto relative = RelativePath(reference);
  if (!root || !relative || relative->extension() != ".prefab") return {};
  return LocalPath(*root / "Prefabs" / *relative);
}

bool Valid(const Asset& asset) {
  using scripting::IsFinite;
  const auto& s = asset.settings;
  if (asset.name.empty() || asset.name.size() > 256 || asset.name.find('\0') != asset.name.npos ||
      !RelativePath(s.isModelFile) || !IsFinite(s.isWorldPosition) || !IsFinite(s.isWorldRotation) ||
      !std::isfinite(s.isScale) || s.isScale <= 0 || !std::isfinite(s.isAnimSpeedFactor) ||
      !std::isfinite(s.isAnimBlendFactor) || !scripting::IsValidTag(s.isGameplay.tag) ||
      s.isGameplay.layer >= scripting::MaxGameplayLayers) return false;
  for (const auto& [unused, source] : s.isAudioSources)
    if ((!source.file.empty() && !RelativePath(source.file)) || !std::isfinite(source.volume) ||
        !std::isfinite(source.minDistance) || !std::isfinite(source.maxDistance) || !std::isfinite(source.doppler) ||
        !IsFinite(source.offset)) return false;
  return true;
}
std::optional<std::string> ReadBytes(const fs::path& path) {
  if (!fs::is_regular_file(path)) return {};
  std::ifstream input(path, std::ios::binary);
  if (!input) return {};
  std::string bytes(MaxBytes + 1, '\0');
  input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (!input.eof() || input.bad() || input.gcount() == 0) return {};
  bytes.resize(static_cast<std::size_t>(input.gcount()));
  return bytes;
}

bool WriteStaged(const fs::path& target, std::string_view text, const std::string* expected = nullptr) {
  if (text.size() > MaxBytes) return false;
  const auto staged = LocalPath(target.parent_path() / (L".prefab-" + std::to_wstring(GetCurrentProcessId()) + L".writing"));
  if (!staged) return false;
  HANDLE file = CreateFileW(staged->c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  const auto size = static_cast<DWORD>(text.size());
  DWORD written = 0;
  const bool saved = WriteFile(file, text.data(), size, &written, nullptr) && written == size && FlushFileBuffers(file);
  CloseHandle(file);
  // Detect edits during preparation. This is not a cross-process file lock.
  const auto unchanged = [&] {
    try { return !expected || (LocalPath(target) && ReadBytes(target) == *expected); }
    catch (const fs::filesystem_error&) { return false; }
  };
  if (saved && unchanged() && MoveFileExW(staged->c_str(), target.c_str(),
      MOVEFILE_WRITE_THROUGH | (expected ? MOVEFILE_REPLACE_EXISTING : 0))) return true;
  DeleteFileW(staged->c_str());
  return false;
}
} // namespace

std::optional<fs::path> Directory(const fs::path& project) {
  try {
    if (const auto root = Root(project)) return LocalPath(*root / "Prefabs");
  } catch (const fs::filesystem_error&) {}
  return {};
}

std::optional<fs::path> ResolveAsset(const fs::path& project, std::string_view reference) {
  try {
    const auto root = Root(project);
    const auto relative = RelativePath(reference);
    if (!root || !relative) return {};
    const auto path = LocalPath(*root / *relative);
    return path && fs::is_regular_file(*path) ? path : std::nullopt;
  } catch (const fs::filesystem_error&) { return {}; }
}

std::optional<std::string> MakeAssetReference(const fs::path& project, const fs::path& file) {
  try {
    const auto root = Root(project);
    const auto path = fs::canonical(file);
    if (!root) return {};
    const auto text = Utf8(path.lexically_relative(*root));
    return ResolveAsset(project, text) ? std::optional(text) : std::nullopt;
  } catch (const fs::filesystem_error&) { return {}; }
}

std::optional<std::string> Reference(const fs::path& project, const fs::path& file) {
  try {
    const auto root = Root(project);
    if (!root || file.empty()) return {};
    const auto text = Utf8(fs::canonical(file).lexically_relative(*root / "Prefabs"));
    const auto path = PrefabPath(project, text);
    return path && fs::is_regular_file(*path) ? std::optional(text) : std::nullopt;
  } catch (const fs::filesystem_error&) { return {}; }
}

namespace {
std::optional<Asset> DecodeObject(const YAML::Node& object, std::string name) {
    if (!object || !object.IsMap()) return {};
    // The scene codec deliberately provides defaults for old files. Required v1 prefab poses are strict.
    const auto position = object["position"].as<glm::vec3>();
    const auto rotation = object["rotation"].as<glm::vec3>();
    const auto scale = object["scale"].as<float>();
    if (const auto gameplay = object["gameplay"]; gameplay) {
      if (!gameplay.IsMap() || !scripting::IsValidTag(gameplay["tag"].as<std::string>("")) ||
          (gameplay["layer"] && gameplay["layer"].as<unsigned>() >= scripting::MaxGameplayLayers)) return {};
      if (gameplay["active"]) (void)gameplay["active"].as<bool>();
    }
    if (!scripting::IsFinite(position) || !scripting::IsFinite(rotation) || !std::isfinite(scale) || scale <= 0) return {};
    Asset result{std::move(name), object.as<ExtendedInstanceSettings>()};
    result.settings.isPrefabLink.reset(); // A prefab is a template, never a linked instance.
    result.settings.isSceneParentId.clear();
    result.settings.isSceneObjectId.clear(); // Asset templates never supply an instance identity.
    result.settings.isWorldPosition = position;
    result.settings.isWorldRotation = rotation;
    result.settings.isScale = scale;
    result.settings.isNodeTreeName.clear();
    result.settings.isNavigationEnabled = false;
    result.settings.isPathTargetInstance = -1;
    return Valid(result) ? std::optional(std::move(result)) : std::nullopt;
}

std::optional<Asset> DecodeAsset(const YAML::Node& node) {
  if (!node.IsMap() || node["prefab-version"].as<unsigned>(0) != 1) return {};
  return DecodeObject(node["object"], node["name"].as<std::string>());
}

ExtendedInstanceSettings TemplateSettings(const InstanceSettings& source) {
  ExtendedInstanceSettings instance;
  static_cast<InstanceSettings&>(instance) = source;
  instance.isPrefabLink.reset();
  instance.isSceneParentId.clear();
  instance.isSceneObjectId.clear();
  instance.isObjectName.clear();
  instance.isNodeTreeName.clear();
  instance.isNavigationEnabled = false;
  instance.isPathTargetInstance = -1;
  return instance;
}

bool HasSceneReferences(const scripting::ScriptSettings& settings) {
  const auto contains = [](const auto& values) {
    return std::ranges::any_of(values, [](const auto& item) {
      const auto* ref = std::get_if<scripting::GameObjectReference>(&item.second);
      return ref && !ref->objectId.empty();
    });
  };
  return contains(settings.variables) || std::ranges::any_of(settings.components, [&](const auto& slot) {
    return contains(slot.overrides) || !slot.opaqueOverrides.empty(); // Unknown values cannot be remapped safely.
  });
}

template<class Settings>
auto* LinkValue(Settings& settings, const LocalObjectLink& link) {
  auto* values = &settings.variables;
  using ValuePointer = decltype(std::get_if<scripting::GameObjectReference>(&values->begin()->second));
  if (link.slot) {
    if (*link.slot >= settings.components.size()) return ValuePointer{};
    values = &settings.components[*link.slot].overrides;
  }
  const auto found = values->find(link.name);
  return found == values->end() ? nullptr : std::get_if<scripting::GameObjectReference>(&found->second);
}

bool ValidTree(const Tree& tree) {
  if (tree.empty() || tree.size() > MaxTreeNodes || tree.front().parent) return false;
  std::vector<unsigned> depths(tree.size());
  for (std::size_t i = 0; i < tree.size(); ++i) {
    const auto& node = tree[i];
    if (!Valid(node.asset) || !node.asset.settings.isScriptNavigation.IsValid() ||
        HasSceneReferences(node.asset.settings.isScripting)) return false;
    std::set<std::pair<std::optional<std::size_t>, std::string_view>> keys;
    for (const auto& link : node.objectLinks) {
      if (!scripting::IsValidName(link.name) || link.target >= tree.size() || !LinkValue(node.asset.settings.isScripting, link) ||
          !keys.emplace(link.slot, link.name).second) return false;
    }
    if (i != 0) {
      if (!node.parent || *node.parent >= i) return false;
      depths[i] = depths[*node.parent] + 1;
      if (depths[i] > scene_object_ids::MaxParentDepth) return false;
    }
  }
  return true;
}

bool HasTreeAssets(const fs::path& project, const Tree& tree) {
  for (const auto& node : tree) {
    if (!ResolveAsset(project, node.asset.settings.isModelFile)) return false;
    for (const auto& [unused, source] : node.asset.settings.isAudioSources)
      if (!source.file.empty() && !ResolveAsset(project, source.file)) return false;
  }
  return true;
}
} // namespace

std::optional<Asset> Read(const fs::path& project, std::string_view reference) {
  try {
    const auto path = PrefabPath(project, reference);
    const auto bytes = path ? ReadBytes(*path) : std::nullopt;
    if (!bytes) return {};
    const auto documents = YAML::LoadAll(*bytes);
    return documents.size() == 1 ? DecodeAsset(documents.front()) : std::nullopt;
  } catch (const YAML::Exception&) { return {}; }
    catch (const fs::filesystem_error&) { return {}; }
}

InstanceSettings RevertedInstance(const InstanceSettings& current, const InstanceSettings& source) {
  auto result = current;
  result.isGameplay = source.isGameplay;
  result.isScripting = source.isScripting;
  result.isAudioSources = source.isAudioSources;
  result.isAudioAnimationMarkers = source.isAudioAnimationMarkers;
  result.isGameplayAnimationMarkers = source.isGameplayAnimationMarkers;
  result.isScriptNavigation = source.isScriptNavigation;
  result.isFirstAnimClipNr = source.isFirstAnimClipNr;
  result.isSecondAnimClipNr = source.isSecondAnimClipNr;
  result.isFirstClipAnimPlayTimePos = result.isSecondClipAnimPlayTimePos = 0;
  result.isAnimSpeedFactor = source.isAnimSpeedFactor;
  result.isAnimBlendFactor = source.isAnimBlendFactor;
  return result;
}

bool Create(const fs::path& project, std::string_view reference, const Asset& asset) {
  try {
    const auto target = PrefabPath(project, reference);
    if (!target || reference.find('/') != reference.npos || !Valid(asset) || !ResolveAsset(project, asset.settings.isModelFile)) return false;
    const auto instance = TemplateSettings(asset.settings);
    YAML::Node node;
    node["prefab-version"] = 1;
    node["name"] = asset.name;
    node["object"] = instance;
    fs::create_directories(target->parent_path());
    return WriteStaged(*target, YAML::Dump(node));
  } catch (const YAML::Exception&) { return false; }
    catch (const fs::filesystem_error&) { return false; }
}

namespace {
void PatchSettings(YAML::Node object, const YAML::Node& encoded) {
  object.remove("anim-clip-number"); // The legacy key would otherwise mask the updated clip pair.
  for (const auto* key : {"gameplay", "scripting", "audio-sources", "audio-animation-markers",
      "gameplay-animation-markers", YAML::ScriptNavigationKey, "1st-anim-clip-number", "2nd-anim-clip-number",
      "anim-clip-speed", "anim-blend-factor"}) {
    if (const auto updated = encoded[key]) object[key] = updated;
    else object.remove(key);
  }
}

std::optional<Tree> DecodeTree(const YAML::Node& root) {
  if (!root.IsMap() || root.size() != 2 || root["prefab-version"].as<unsigned>(0) != 2) return {};
  const auto objects = root["nodes"];
  if (!objects || !objects.IsSequence() || objects.size() == 0 || objects.size() > MaxTreeNodes) return {};
  Tree tree;
  tree.reserve(objects.size());
  for (const auto& row : objects) {
    if (!row.IsMap()) return {};
    const auto links = row["object-links"];
    if (row.size() != (tree.empty() ? 2u : 3u) + (links ? 1u : 0u)) return {};
    auto asset = DecodeObject(row["object"], row["name"].as<std::string>());
    if (!asset) return {};
    std::optional<std::size_t> parent;
    if (const auto p = row["parent"]) parent = p.as<std::size_t>();
    TreeNode node{std::move(*asset), parent};
    if (links) {
      if (!links.IsSequence() || !links.size()) return {};
      for (const auto& entry : links) {
        if (!entry.IsMap()) return {};
        const auto slot = entry["slot"];
        if (entry.size() != (slot ? 3u : 2u)) return {};
        if (slot) {
          // Scene decoding tolerates invalid component rows. A skipped row must not retarget a slot index.
          const auto script = row["object"]["scripting"];
          const auto components = script ? script["components"] : YAML::Node{};
          if (!components.IsSequence() || components.size() != node.asset.settings.isScripting.components.size()) return {};
        }
        const auto name = entry["name"].as<std::string>();
        if (!scripting::IsValidName(name)) return {};
        node.objectLinks.push_back({name, entry["target"].as<std::size_t>(),
            slot ? std::optional(slot.as<std::size_t>()) : std::nullopt});
      }
    }
    tree.push_back(std::move(node));
  }
  return ValidTree(tree) ? std::optional(std::move(tree)) : std::nullopt;
}

YAML::Node EncodeObjectLinks(const TreeNode& node) {
  YAML::Node links(YAML::NodeType::Sequence);
  for (const auto& link : node.objectLinks) {
    YAML::Node item;
    item["name"] = link.name;
    item["target"] = link.target;
    if (link.slot) item["slot"] = *link.slot;
    links.push_back(item);
  }
  return links;
}

bool CaptureObjectLinks(TreeNode& node, const std::map<std::string_view, std::size_t>& localIds) {
  const auto captureLinks = [&](scripting::ScriptVariables& values, std::optional<std::size_t> slot) {
    for (auto& [name, value] : values) {
      auto* ref = std::get_if<scripting::GameObjectReference>(&value);
      if (!ref || ref->objectId.empty()) continue;
      const auto target = localIds.find(ref->objectId);
      if (target == localIds.end()) return false;
      node.objectLinks.push_back({name, target->second, slot});
      ref->objectId.clear();
    }
    return true;
  };
  auto& script = node.asset.settings.isScripting;
  if (!captureLinks(script.variables, {})) return false;
  for (std::size_t i = 0; i < script.components.size(); ++i)
    if (!captureLinks(script.components[i].overrides, i)) return false;
  return true;
}
} // namespace

bool ApplySettings(const fs::path& project, std::string_view reference, const InstanceSettings& instance) {
  try {
    const auto target = PrefabPath(project, reference);
    const auto bytes = target ? ReadBytes(*target) : std::nullopt;
    if (!bytes) return false;
    const auto documents = YAML::LoadAll(*bytes);
    if (documents.size() != 1) return false;
    auto node = documents.front();
    const auto original = DecodeAsset(node);
    if (!original) return false;
    const auto sourceModel = ResolveAsset(project, original->settings.isModelFile);
    const auto instanceModel = ResolveAsset(project, instance.isModelFile);
    if (!sourceModel || !instanceModel || !SamePath(*sourceModel, *instanceModel)) return false;
    for (const auto& [unused, audio] : instance.isAudioSources)
      if (!audio.file.empty() && !ResolveAsset(project, audio.file)) return false;

    ExtendedInstanceSettings next;
    static_cast<InstanceSettings&>(next) = RevertedInstance(original->settings, instance);
    if (!Valid({original->name, next}) || !next.isScriptNavigation.IsValid()) return false;
    const auto encoded = YAML::convert<ExtendedInstanceSettings>::encode(next);
    auto object = node["object"];
    PatchSettings(object, encoded);
    return WriteStaged(*target, YAML::Dump(node), &*bytes);
  } catch (const YAML::Exception&) { return false; }
    catch (const fs::filesystem_error&) { return false; }
}

std::optional<Tree> ReadTree(const fs::path& project, std::string_view reference) {
  try {
    const auto target = PrefabPath(project, reference);
    const auto bytes = target ? ReadBytes(*target) : std::nullopt;
    if (!bytes) return {};
    const auto documents = YAML::LoadAll(*bytes);
    if (documents.size() != 1) return {};
    const auto& root = documents.front();
    auto tree = DecodeTree(root);
    if (!tree || !HasTreeAssets(project, *tree)) return {};
    return tree;
  } catch (const YAML::Exception&) { return {}; }
    catch (const fs::filesystem_error&) { return {}; }
}

bool CreateTree(const fs::path& project, std::string_view reference, const Tree& tree) {
  try {
    const auto target = PrefabPath(project, reference);
    if (!target || reference.find('/') != reference.npos || !ValidTree(tree) || !HasTreeAssets(project, tree)) return false;
    YAML::Node root;
    root["prefab-version"] = 2;
    YAML::Node nodes(YAML::NodeType::Sequence);
    for (const auto& node : tree) {
      YAML::Node row;
      row["name"] = node.asset.name;
      row["object"] = TemplateSettings(node.asset.settings);
      if (node.parent) row["parent"] = *node.parent;
      if (!node.objectLinks.empty()) row["object-links"] = EncodeObjectLinks(node);
      nodes.push_back(row);
    }
    root["nodes"] = nodes;
    fs::create_directories(target->parent_path());
    return WriteStaged(*target, YAML::Dump(root));
  } catch (const YAML::Exception&) { return false; }
    catch (const fs::filesystem_error&) { return false; }
}

std::optional<std::vector<InstanceSettings>> ComposeTreeSettings(const Tree& tree,
    std::optional<scripting::ScriptObjectTransform> rootPose) {
  if (!ValidTree(tree) || (rootPose && !hierarchy_pose::ValidPose(*rootPose))) return {};
  std::vector<hierarchy_pose::HierarchyPose> world;
  std::vector<InstanceSettings> result;
  world.reserve(tree.size());
  result.reserve(tree.size());
  for (const auto& node : tree) {
    auto settings = TemplateSettings(node.asset.settings);
    const scripting::ScriptObjectTransform stored{settings.isWorldPosition, settings.isWorldRotation, settings.isScale};
    const auto local = hierarchy_pose::AsPose(node.parent ? stored : rootPose.value_or(stored));
    const auto pose = node.parent ? hierarchy_pose::ComposePose(world[*node.parent], local) : local;
    const auto transform = node.parent ? hierarchy_pose::AsTransform(pose) : rootPose.value_or(stored);
    if (!hierarchy_pose::ValidPose(transform)) return {};
    world.push_back(pose);
    settings.isWorldPosition = transform.position;
    settings.isWorldRotation = transform.rotation;
    settings.isScale = transform.scale;
    settings.isObjectName = node.asset.name;
    result.push_back(std::move(settings));
  }
  return result;
}

std::optional<std::vector<InstanceSettings>> PrepareTree(const Tree& tree,
    std::optional<scripting::ScriptObjectTransform> rootPose) {
  auto result = ComposeTreeSettings(tree, rootPose);
  if (!result) return {};
  try {
    for (std::size_t i = 0; i < result->size(); ++i) {
      (*result)[i].isSceneObjectId = scene_object_ids::New();
      if (tree[i].parent) (*result)[i].isSceneParentId = (*result)[*tree[i].parent].isSceneObjectId;
    }
    for (std::size_t i = 0; i < result->size(); ++i)
      for (const auto& link : tree[i].objectLinks)
        LinkValue((*result)[i].isScripting, link)->objectId = (*result)[link.target].isSceneObjectId;
  } catch (const std::runtime_error&) { return {}; }
  return result;
}

std::optional<Tree> CaptureEditorTree(std::span<const std::shared_ptr<AssimpInstance>> scene,
    AssimpInstance& root, const TreeAssetResolver& resolve) {
  if (!resolve || root.getSceneObjectId().empty()) return {};
  std::map<std::string_view, std::size_t> idCounts;
  std::map<std::string_view, std::vector<AssimpInstance*>> children;
  bool rootIsLive = false;
  for (const auto& item : scene) {
    if (!item) continue;
    rootIsLive |= item.get() == &root;
    if (!item->getSceneObjectId().empty()) ++idCounts[item->getSceneObjectId()];
    if (!item->getSceneParentId().empty()) children[item->getSceneParentId()].push_back(item.get());
  }
  if (!rootIsLive) return {};

  struct Row { AssimpInstance* instance; std::optional<std::size_t> parent; unsigned depth; };
  std::vector<Row> rows{{&root, {}, 0}};
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const auto row = rows[i];
    const auto id = row.instance->getSceneObjectId();
    // Also reject a cycle through the root; only a genuinely external parent can be dropped.
    if (id.empty() || idCounts.at(id) != 1 || id == root.getSceneParentId()) return {};
    if (const auto branch = children.find(id); branch != children.end()) {
      if (!row.instance->supportsAuthoredParenting() || row.depth == scene_object_ids::MaxParentDepth ||
          branch->second.size() > MaxTreeNodes - rows.size()) return {};
      for (auto* child : branch->second) {
        if (!child->supportsAuthoredParenting()) return {};
        rows.push_back({child, i, row.depth + 1});
      }
    }
  }

  std::map<std::string_view, std::size_t> localIds;
  for (std::size_t i = 0; i < rows.size(); ++i) localIds.emplace(rows[i].instance->getSceneObjectId(), i);
  Tree tree;
  tree.reserve(rows.size());
  std::vector<hierarchy_pose::HierarchyPose> world;
  world.reserve(rows.size());
  for (const auto& row : rows) {
    auto asset = resolve(*row.instance);
    if (!asset) return {};
    // Use the live pose as the source of truth independently of the asset resolver.
    const scripting::ScriptObjectTransform transform{row.instance->getWorldPosition(),
        row.instance->getRotation(), row.instance->getScale()};
    if (!hierarchy_pose::ValidPose(transform)) return {};
    const auto pose = hierarchy_pose::AsPose(transform);
    world.push_back(pose);
    const auto local = row.parent ? hierarchy_pose::AsTransform(hierarchy_pose::RelativePose(world[*row.parent], pose)) : transform;
    if (!hierarchy_pose::ValidPose(local)) return {};
    auto& settings = asset->settings;
    settings.isWorldPosition = local.position;
    settings.isWorldRotation = local.rotation;
    settings.isScale = local.scale;
    settings = TemplateSettings(settings);
    TreeNode node{std::move(*asset), row.parent};
    if (!CaptureObjectLinks(node, localIds)) return {};
    tree.push_back(std::move(node));
  }
  return ValidTree(tree) ? std::optional(std::move(tree)) : std::nullopt;
}

std::shared_ptr<AssimpModel> FindResidentModel(const fs::path& project, const ResidentModels& resident,
    std::string_view reference) {
  if (const auto it = resident.find(reference); it != resident.end()) return it->second;
  const auto wanted = RelativePath(reference);
  if (!wanted) return {};
  std::shared_ptr<AssimpModel> match;
  for (const auto& [key, model] : resident) {
    const auto candidate = RelativePath(key);
    if (!model || !candidate || !SamePath(*wanted, *candidate)) continue;
    const auto a = ResolveAsset(project, reference), b = ResolveAsset(project, key);
    std::error_code ec;
    if (!a || !b || !fs::equivalent(*a, *b, ec) || ec) continue;
    if (match && match != model) return {}; // Ambiguous loaded variants.
    match = model;
  }
  return match;
}

std::optional<std::vector<std::shared_ptr<AssimpInstance>>> StageEditorTree(const fs::path& project,
    const Tree& tree, const ResidentModels& resident, std::optional<glm::vec3> position, std::string* error) {
  if (error) error->clear();
  const auto reject = [error](std::string reason) -> std::optional<std::vector<std::shared_ptr<AssimpInstance>>> {
    if (error) *error = std::move(reason);
    return {};
  };
  std::optional<scripting::ScriptObjectTransform> rootPose;
  if (position && !tree.empty()) {
    const auto& root = tree.front().asset.settings;
    rootPose = scripting::ScriptObjectTransform{*position, root.isWorldRotation, root.isScale};
  }
  auto settings = PrepareTree(tree, rootPose);
  if (!settings) return reject("Invalid prefab hierarchy or placement transform.");

  std::vector<std::shared_ptr<AssimpInstance>> staged;
  staged.reserve(settings->size());
  for (std::size_t i = 0; i < settings->size(); ++i) {
    auto& object = (*settings)[i];
    const auto model = FindResidentModel(project, resident, object.isModelFile);
    if (!model) return reject("Load this model from Project first: " + object.isModelFile);
    const auto clips = model->getAnimClips().size();
    if (clips && (object.isFirstAnimClipNr >= clips || object.isSecondAnimClipNr >= clips))
      return reject("Invalid animation clip on prefab node: " + object.isObjectName);
    for (auto& [unused, source] : object.isAudioSources) {
      if (source.file.empty()) continue;
      const auto resolved = ResolveAsset(project, source.file);
      if (!resolved) return reject("Missing audio file: " + source.file);
      // ResolveAsset returns an absolute UTF-8 filesystem path inside the project.
      const auto text = resolved->generic_u8string();
      source.file.assign(text.begin(), text.end());
    }
    object.isModelFile = model->getModelFileName();
    auto instance = std::make_shared<AssimpInstance>(model);
    if (!instance->initializeSceneObjectId(object.isSceneObjectId)) return reject("Invalid prefab instance ID.");
    const auto rotation = object.isWorldRotation;
    instance->setInstanceSettings(std::move(object));
    instance->setRotation(rotation); // Preserve the composed pose, not legacy heading normalization.
    if (const auto parent = tree[i].parent;
        parent && (!instance->supportsAuthoredParenting() || !staged[*parent]->supportsAuthoredParenting()))
      return reject("Cannot parent prefab node '" + tree[i].asset.name + "': check dynamic rigid bodies and transforms on both objects.");
    staged.push_back(std::move(instance));
  }
  return staged;
}

std::vector<std::shared_ptr<AssimpInstance>> LinkedEditorMembers(
    std::span<const std::shared_ptr<AssimpInstance>> scene, const PrefabInstanceLink& link) {
  std::vector<std::shared_ptr<AssimpInstance>> members;
  if (!link.IsTree() || !link.IsValid()) return members;
  for (const auto& item : scene) {
    if (!item) continue;
    const auto& other = item->getPrefabLink();
    if (other && other->treeRoot == link.treeRoot && other->project == link.project && other->reference == link.reference)
      members.push_back(item);
  }
  return members;
}

namespace {
struct TreeMatch {
  std::map<std::string_view, std::string_view> ids; // Source identity to placed identity.
  std::map<std::string_view, std::string_view> parents; // Placed member to required placed parent (excludes root).
};

std::optional<TreeMatch> MatchEditorTree(
    std::span<const std::shared_ptr<AssimpInstance>> members,
    std::span<const std::shared_ptr<AssimpInstance>> source, const PrefabInstanceLink& link) {
  if (!link.IsTree() || !link.IsValid() || source.empty() || source.size() != members.size() || source.size() > MaxTreeNodes) return {};
  std::vector<AssimpInstance*> ordered(members.size());
  std::set<std::string_view> ids;
  for (const auto& item : members) {
    if (!item || item->getSceneObjectId().empty() || !ids.insert(item->getSceneObjectId()).second) return {};
    const auto& metadata = item->getPrefabLink();
    if (!metadata || !metadata->IsValid() || metadata->project != link.project || metadata->reference != link.reference ||
        metadata->treeRoot != link.treeRoot || metadata->treeNode >= ordered.size() || ordered[metadata->treeNode]) return {};
    ordered[metadata->treeNode] = item.get();
  }
  if (!ordered.front() || ordered.front()->getSceneObjectId() != link.treeRoot) return {};
  TreeMatch match;
  std::set<std::string> names;
  for (std::size_t i = 0; i < source.size(); ++i) {
    if (!ordered[i] || !source[i]) return {};
    const auto placed = ordered[i]->getPrefabLink();
    const auto settings = source[i]->getInstanceSettings();
    // Indices alone could retarget settings after sibling reordering; require original unique names too.
    if (settings.isObjectName != placed->sourceName || !names.insert(settings.isObjectName).second ||
        source[i]->getModel() != ordered[i]->getModel() ||
        source[i]->getSceneObjectId().empty() ||
        match.ids.contains(source[i]->getSceneObjectId())) return {};
    if (i) {
      const auto parent = match.ids.find(source[i]->getSceneParentId());
      if (parent == match.ids.end()) return {};
      match.parents.emplace(ordered[i]->getSceneObjectId(), parent->second);
    } else if (!source[i]->getSceneParentId().empty()) return {};
    match.ids.emplace(source[i]->getSceneObjectId(), ordered[i]->getSceneObjectId());
  }
  if (ids.contains(ordered.front()->getSceneParentId())) return {};
  return match;
}
} // namespace

std::optional<std::vector<InstanceSettings>> RevertEditorTree(
    std::span<const std::shared_ptr<AssimpInstance>> members,
    std::span<const std::shared_ptr<AssimpInstance>> source, const PrefabInstanceLink& link) {
  const auto match = MatchEditorTree(members, source, link);
  if (!match) return {};
  for (const auto& member : members) {
    const auto parent = match->parents.find(member->getSceneObjectId());
    if (parent != match->parents.end() && parent->second != member->getSceneParentId()) return {};
  }
  std::vector<InstanceSettings> result;
  result.reserve(members.size()); // Return in the caller's order, not template order.
  for (const auto& item : members) {
    auto settings = RevertedInstance(item->getInstanceSettings(), source[item->getPrefabLink()->treeNode]->getInstanceSettings());
    const auto rewrite = [&](scripting::ScriptVariables& values) {
      for (auto& [unused, value] : values) {
        auto* ref = std::get_if<scripting::GameObjectReference>(&value);
        if (!ref || ref->objectId.empty()) continue;
        const auto target = match->ids.find(ref->objectId);
        if (target == match->ids.end()) return false;
        ref->objectId = target->second;
      }
      return true;
    };
    if (!rewrite(settings.isScripting.variables)) return {};
    for (auto& slot : settings.isScripting.components) if (!rewrite(slot.overrides)) return {};
    result.push_back(std::move(settings));
  }
  return result;
}

std::optional<std::vector<InstanceSettings>> RestoreEditorTreeParents(
    std::span<const std::shared_ptr<AssimpInstance>> scene,
    std::span<const std::shared_ptr<AssimpInstance>> members,
    std::span<const std::shared_ptr<AssimpInstance>> source, const PrefabInstanceLink& link) {
  const auto match = MatchEditorTree(members, source, link);
  if (!match) return {};
  std::vector<scene_object_ids::Link> graph;
  graph.reserve(scene.size());
  std::map<const AssimpInstance*, std::size_t> indices;
  std::map<std::string_view, std::size_t> counts;
  for (const auto& item : scene) {
    if (item && !item->getSceneObjectId().empty()) {
      indices.emplace(item.get(), graph.size());
      ++counts[item->getSceneObjectId()];
    }
    graph.push_back(item ? scene_object_ids::Link{item->getSceneObjectId(), item->getSceneParentId(), item->supportsAuthoredParenting()}
                         : scene_object_ids::Link{});
  }
  const auto before = scene_object_ids::ResolveParents(graph);
  std::vector<std::size_t> check;
  std::vector<InstanceSettings> result;
  result.reserve(members.size());
  for (const auto& member : members) {
    const auto found = indices.find(member.get());
    if (found == indices.end() || counts.at(member->getSceneObjectId()) != 1) return {};
    const auto i = found->second;
    if (const auto parent = match->parents.find(graph[i].id); parent != match->parents.end()) graph[i].parent = parent->second;
    if (!graph[i].parent.empty()) check.push_back(i); // Also validate the root's retained external edge.
    auto settings = member->getInstanceSettings();
    settings.isSceneParentId = graph[i].parent;
    result.push_back(std::move(settings));
  }
  const auto after = scene_object_ids::ResolveParents(graph);
  for (const auto i : check) if (!after[i]) return {};
  for (std::size_t i = 0; i < before.size(); ++i) if (before[i] && !after[i]) return {};
  return result;
}

bool ApplyEditorTree(const fs::path& project, const PrefabInstanceLink& link,
    std::span<const std::shared_ptr<AssimpInstance>> members, const ResidentModels& resident,
    const TreeAssetResolver& resolve) {
  try {
    if (!resolve || !link.IsTree() || !link.IsValid()) return false;
    const auto target = PrefabPath(project, link.reference);
    const auto bytes = target ? ReadBytes(*target) : std::nullopt;
    if (!bytes) return false;
    const auto documents = YAML::LoadAll(*bytes);
    if (documents.size() != 1) return false;
    auto root = documents.front();
    auto tree = DecodeTree(root);
    if (!tree) return false;
    const auto staged = StageEditorTree(project, *tree, resident);
    if (!staged || !RevertEditorTree(members, *staged, link)) return false;

    std::map<std::string_view, std::size_t> localIds;
    for (const auto& member : members) localIds.emplace(member->getSceneObjectId(), member->getPrefabLink()->treeNode);
    for (const auto& member : members) {
      const auto i = member->getPrefabLink()->treeNode;
      auto& node = (*tree)[i];
      const auto instance = resolve(*member);
      if (!instance) return false;
      const auto templateModel = ResolveAsset(project, node.asset.settings.isModelFile);
      const auto currentModel = ResolveAsset(project, instance->settings.isModelFile);
      if (!templateModel || !currentModel || !SamePath(*templateModel, *currentModel)) return false;
      const auto clips = member->getModel()->getAnimClips().size();
      if (clips && (instance->settings.isFirstAnimClipNr >= clips || instance->settings.isSecondAnimClipNr >= clips)) return false;
      node.asset.settings = RevertedInstance(node.asset.settings, instance->settings);
      node.objectLinks.clear();
      if (!CaptureObjectLinks(node, localIds)) return false;
    }
    if (!ValidTree(*tree) || !HasTreeAssets(project, *tree)) return false;
    auto rows = root["nodes"];
    for (std::size_t i = 0; i < tree->size(); ++i) {
      const auto& node = (*tree)[i];
      auto row = rows[i];
      PatchSettings(row["object"], YAML::convert<ExtendedInstanceSettings>::encode(TemplateSettings(node.asset.settings)));
      if (node.objectLinks.empty()) row.remove("object-links");
      else row["object-links"] = EncodeObjectLinks(node);
    }
    return WriteStaged(*target, YAML::Dump(root), &*bytes);
  } catch (const YAML::Exception&) { return false; }
    catch (const fs::filesystem_error&) { return false; }
}

} // namespace prefab
