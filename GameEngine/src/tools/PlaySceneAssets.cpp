#include "PlaySceneAssets.h"

#include <algorithm>
#include <fstream>
#include <optional>
#include <set>
#include <string_view>

#include "PrefabAssets.h"
#include "../ui/GameUIYaml.h"
#include "YamlParserTypes.h"

namespace play_scene {
namespace {
constexpr std::size_t MaxBytes = 512 * 1024, MaxObjects = 512, MaxCameras = 32, MaxFiles = 128;
constexpr std::size_t MaxSoundAssets = 64, MaxSoundVariants = 8;
constexpr std::string_view Suffix = ".scene.yml";

std::string Utf8(const std::filesystem::path& path) {
  const auto text = path.generic_u8string();
  return {text.begin(), text.end()};
}

bool DecodeSoundAssets(const std::filesystem::path& project, const YAML::Node& node, SoundAssetMap& assets) {
  if (!node.IsDefined()) return true;
  if (!node.IsMap() || node.size() > MaxSoundAssets) return false;
  for (const auto& entry : node) {
    if (!entry.first.IsScalar() || !entry.second.IsSequence() || entry.second.size() == 0 ||
        entry.second.size() > MaxSoundVariants) return false;
    const auto id = entry.first.Scalar();
    if (id.size() > 64 || !scripting::IsValidName(id)) return false;
    auto [asset, inserted] = assets.try_emplace(id);
    if (!inserted) return false;
    for (const auto& variant : entry.second) {
      if (!variant.IsScalar()) return false;
      const auto& key = variant.Scalar();
      if (!key.starts_with("Audio/") || !scripting::detail::ValidReference(scripting::AudioAssetReference{key})) return false;
      const auto file = prefab::ResolveAsset(project, key);
      if (!file) return false;
      for (const auto& prior : asset->second.files) {
        std::error_code ec;
        if (std::filesystem::equivalent(std::filesystem::path(std::u8string(prior.begin(), prior.end())), *file, ec) || ec) return false;
      }
      asset->second.files.push_back(Utf8(*file));
    }
  }
  return true;
}

// Resolve both the directory and file against the same project-local asset policy as Prefabs.
std::optional<Asset> Read(const std::filesystem::path& project, std::string_view name) {
  try {
    const auto file = prefab::ResolveAsset(project, "Scenes/" + std::string(name) + std::string(Suffix));
    if (!file) return {};
    std::ifstream input(*file, std::ios::binary);
    if (!input) return {};
    std::string bytes(MaxBytes + 1, '\0');
    input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!input.eof() || input.bad() || input.gcount() == 0) return {};
    bytes.resize(static_cast<std::size_t>(input.gcount()));
    const auto documents = YAML::LoadAll(bytes);
    if (documents.size() != 1) return {};
    const auto& root = documents.front();
    if (!root.IsMap() || root["scene-version"].as<int>() != 1) return {};
    std::set<std::string> keys;
    for (const auto& pair : root) {
      const auto key = pair.first.as<std::string>();
      if (!keys.insert(key).second || (key != "scene-version" && key != "objects" && key != "cameras" &&
          key != "controlled-object" && key != "active-camera" && key != "game-ui" && key != "levels" &&
          key != "sound-assets")) return {};
    }
    const auto objects = root["objects"], cameras = root["cameras"];
    if (!objects.IsSequence() || objects.size() > MaxObjects ||
        (cameras && (!cameras.IsSequence() || cameras.size() > MaxCameras))) return {};
    auto ui = game_ui::Decode(root["game-ui"]);
    if (!ui) return {};
    Asset asset;
    asset.ui = std::move(*ui);
    if (!DecodeSoundAssets(project, root["sound-assets"], asset.soundAssets)) return {};
    if (const auto levels = root["levels"]; levels.IsDefined()) {
      if (!levels.IsSequence() || levels.size() > 8) return {};
      auto& paths = asset.levels.emplace();
      for (const auto& item : levels) {
        if (!item.IsScalar()) return {};
        const auto key = item.Scalar();
        if (!key.starts_with("Levels/")) return {};
        const auto file = prefab::ResolveAsset(project, key);
        if (!file) return {};
        const auto canonical = prefab::MakeAssetReference(project, *file);
        if (!canonical) return {};
        for (const auto& previous : paths) {
          const auto prior = prefab::ResolveAsset(project, previous);
          std::error_code ec;
          if (!prior || std::filesystem::equivalent(*prior, *file, ec) || ec) return {};
        }
        paths.push_back(*canonical);
      }
    }
    if (root["controlled-object"]) asset.controlled = root["controlled-object"].as<int>();
    if (root["active-camera"]) asset.selectedCamera = root["active-camera"].as<int>();
    if (asset.controlled < 0 || static_cast<std::size_t>(asset.controlled) > objects.size() || asset.selectedCamera < 0 ||
        static_cast<std::size_t>(asset.selectedCamera) >= std::max<std::size_t>(1, cameras ? cameras.size() : 0)) return {};
    if (cameras) for (const auto& row : cameras) {
      if (!row.IsMap()) return {};
      if (row["camera-type"]) {
        const auto v = row["camera-type"].as<int>();
        if (v < 0 || v > static_cast<int>(cameraType::stationaryFollowing)) return {};
      }
      if (row["camera-projection"]) {
        const auto v = row["camera-projection"].as<int>();
        if (v < 0 || v > static_cast<int>(cameraProjection::orthogonal)) return {};
      }
      auto camera = row.as<CameraSettings>();
      camera.csWorldPosition = row["position"].as<glm::vec3>();
      camera.csViewAzimuth = row["view-azimuth"].as<float>();
      camera.csViewElevation = row["view-elevation"].as<float>();
      if (camera.csCamName.empty() || camera.csCamName.size() > 256 || camera.csCamName.find('\0') != std::string::npos ||
          !scripting::IsFinite(camera.csWorldPosition) || !scripting::IsFinite(camera.csFirstPersonOffsets) ||
          !std::isfinite(camera.csViewAzimuth) || !std::isfinite(camera.csViewElevation) || std::abs(camera.csViewElevation) > 89 ||
          camera.csFieldOfView < 1 || camera.csFieldOfView > 179 || !std::isfinite(camera.csOrthoScale) || camera.csOrthoScale <= 0 ||
          !std::isfinite(camera.csThirdPersonDistance) || camera.csThirdPersonDistance <= 0 ||
          !std::isfinite(camera.csThirdPersonHeightOffset) || !std::isfinite(camera.csFollowCamHeightOffset) ||
          std::ranges::any_of(asset.cameras, [&](const auto& item) { return item.csCamName == camera.csCamName; })) return {};
      asset.cameras.push_back(std::move(camera));
    }
    if (asset.cameras.empty()) {
      CameraSettings camera;
      camera.csCamName = "FreeCam";
      camera.csWorldPosition = glm::vec3(5);
      camera.csViewAzimuth = 310;
      camera.csViewElevation = -15;
      asset.cameras.push_back(std::move(camera));
    }
    std::set<std::string, std::less<>> boundCameras, objectIds;
    for (const auto& row : objects) {
      if (!row.IsMap() || row["children"] || row["node-tree"] ||
          (row["enable-navigation"] && row["enable-navigation"].as<bool>()) ||
          (row["path-target-instance"] && row["path-target-instance"].as<int>() != -1)) return {};
      auto position = row["position"].as<glm::vec3>(), rotation = row["rotation"].as<glm::vec3>();
      const auto scale = row["scale"].as<float>();
      if (!scripting::IsFinite(position) || !scripting::IsFinite(rotation) || !std::isfinite(scale) || scale <= 0) return {};
      if (const auto gameplay = row["gameplay"]; gameplay) {
        if (!gameplay.IsMap() || !scripting::IsValidTag(gameplay["tag"].as<std::string>("")) ||
            (gameplay["layer"] && gameplay["layer"].as<unsigned>() >= scripting::MaxGameplayLayers)) return {};
        if (gameplay["active"]) (void)gameplay["active"].as<bool>();
      }
      auto settings = row.as<ExtendedInstanceSettings>();
      if (row[YAML::SceneObjectIdKey].IsDefined() &&
          (settings.isSceneObjectId.empty() || !objectIds.insert(settings.isSceneObjectId).second)) return {};
      if (!std::isfinite(settings.isAnimSpeedFactor) || !std::isfinite(settings.isAnimBlendFactor)) return {};
      const auto model = prefab::ResolveAsset(project, settings.isModelFile);
      if (!model) return {};
      const auto modelRef = prefab::MakeAssetReference(project, *model);
      if (!modelRef) return {};
      settings.isModelFile = *modelRef;
      for (auto& [unused, source] : settings.isAudioSources) {
        if (!std::isfinite(source.volume) || !std::isfinite(source.minDistance) || !std::isfinite(source.maxDistance) ||
            !std::isfinite(source.doppler) || !scripting::IsFinite(source.offset)) return {};
        if (source.file.empty()) continue;
        const auto audio = prefab::ResolveAsset(project, source.file);
        if (!audio) return {};
        source.file = Utf8(*audio);
      }
      if (row["target-of-cameras"]) settings.eisCameraNames = row["target-of-cameras"].as<std::vector<std::string>>();
      for (const auto& name : settings.eisCameraNames) {
        if (!boundCameras.insert(name).second ||
            !std::ranges::any_of(asset.cameras, [&](const auto& camera) { return camera.csCamName == name; })) return {};
      }
      asset.objects.push_back(std::move(settings));
    }
    return asset;
  } catch (const YAML::Exception&) { return {}; }
    catch (const std::filesystem::filesystem_error&) { return {}; }
}
} // namespace

bool ReserveLevelImport(const std::filesystem::path& file, std::uintmax_t& remainingBytes) {
  if (file.extension() != ".glb") return false;
  std::error_code ec;
  const auto size = std::filesystem::file_size(file, ec);
  constexpr std::uintmax_t MaxFileBytes = 32ull * 1024 * 1024;
  if (ec || size < 12 || size > MaxFileBytes || size > remainingBytes) return false;
  // Require GLB v2 magic and matching container length before invoking Assimp.
  std::ifstream input(file, std::ios::binary);
  unsigned char header[12]{};
  if (!input.read(reinterpret_cast<char*>(header), sizeof(header))) return false;
  const auto word = [&](int i) {
    return std::uint32_t(header[i]) | (std::uint32_t(header[i+1]) << 8) |
        (std::uint32_t(header[i+2]) << 16) | (std::uint32_t(header[i+3]) << 24);
  };
  if (word(0) != 0x46546c67u || word(4) != 2 || word(8) != size) return false;
  remainingBytes -= size;
  return true;
}

Catalog ReadCatalog(const std::filesystem::path& project) {
  namespace fs = std::filesystem;
  Catalog catalog;
  if (project.empty() || !project.is_absolute()) return catalog;
  std::error_code ec;
  const auto home = fs::canonical(project, ec);
  if (ec) return catalog;
  const auto folder = home / "Assets" / "Scenes";
  if (fs::weakly_canonical(folder, ec) != folder || ec) return catalog;
  std::vector<std::string> names;
  std::size_t visited = 0;
  for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    if (++visited > MaxFiles) {
      Logger::log(1, "Scene: too many entries in Assets/Scenes; skipping its catalog\n");
      return {};
    }
    auto name = Utf8(it->path().filename());
    if (!name.ends_with(Suffix)) continue;
    name.resize(name.size() - Suffix.size());
    if (name.size() <= 64 && scripting::IsValidName(name)) names.push_back(std::move(name));
  }
  if (ec) return {};
  for (auto& name : names) {
    if (auto asset = Read(project, name)) catalog.emplace(std::move(name), std::move(*asset));
    else Logger::log(1, "Scene: ignoring invalid Play asset '%s'\n", name.c_str());
  }
  return catalog;
}
} // namespace play_scene
