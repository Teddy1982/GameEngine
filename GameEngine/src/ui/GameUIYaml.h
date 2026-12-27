#pragma once
#include "GameUI.h"
#include <yaml-cpp/yaml.h>

namespace game_ui {
// Undefined field means an empty UI; malformed or unsupported data returns nullopt.
std::optional<Document> Decode(const YAML::Node& field);
YAML::Node Encode(const Document& nodes);
}
