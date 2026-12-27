#pragma once

#include <filesystem>
#include <cstdint>
#include <map>
#include <optional>
#include <string>

#include "CameraSettings.h"
#include "../ui/GameUI.h"
#include "../model/InstanceSettings.h"

namespace play_scene {

struct Asset {
  std::vector<ExtendedInstanceSettings> objects;
  std::vector<CameraSettings> cameras;
  game_ui::Document ui;
  SoundAssetMap soundAssets; // Scene-local overrides of the authored sound table.
  std::optional<std::vector<std::string>> levels; // Absent: entry levels; empty: no level geometry.
  int controlled = 0, selectedCamera = 0; // 1-based object (0 = none), 0-based camera.
};

// Versioned, flat scene variants under Assets/Scenes. No editor or GPU ownership.
using Catalog = std::map<std::string, Asset, std::less<>>;
Catalog ReadCatalog(const std::filesystem::path& project);
// Call only with a resolved project-local path. Reject non-GLB and oversized imports; charge attempted imports.
bool ReserveLevelImport(const std::filesystem::path& file, std::uintmax_t& remainingBytes);

} // namespace play_scene
