/* model specific settings */
#pragma once

#include <string>
#include <vector>
#include <memory>
#include <optional>
#include <algorithm>

#include <glm/glm.hpp>

#include "../vulkan/Enums.h"
#include "../tools/AABB.h"
#include "../tools/GroundNavigation.h"
#include "AudioSourceSettings.h"
#include "../scripting/ScriptTypes.h"

struct MeshTriangle;
struct GameplayAnimationMarker {
  unsigned clip = 0;
  float phase = 0.5f;
  std::string name;
  bool includeMixer = false; // Opt in, so older scenes do not gain additional callbacks.
};
inline constexpr std::size_t MaxGameplayAnimationMarkers = 64;

// Authoring metadata only. The scene snapshot is authoritative until an explicit Revert.
struct PrefabInstanceLink {
  std::string project, reference;
  std::string treeRoot; // Empty for v1; otherwise the authored GUID of the placed root.
  std::size_t treeNode = 0;
  std::string sourceName;
  bool IsTree() const { return !treeRoot.empty(); }
  bool IsValid() const {
    return (IsTree() ? scripting::detail::ObjectGuidForm(treeRoot) == 1 && treeNode < 128 && !sourceName.empty() && sourceName.size() <= 256 && sourceName.find('\0') == sourceName.npos
        : treeNode == 0 && sourceName.empty()) &&
        !project.empty() && project.size() <= 255 && project.back() != '.' && project.back() != ' ' &&
        project.find_first_of("/\\:\"<>|?*;[]") == project.npos &&
        std::ranges::none_of(project, [](unsigned char ch) { return ch < 32; }) &&
        scripting::detail::IsAssetReferencePath(reference) && reference.ends_with(".prefab");
  }
  bool operator==(const PrefabInstanceLink&) const = default;
};

struct InstanceSettings {
  std::string isModelFile;
  std::string isSceneParentId; // Optional authored relation; pose fields remain world-space.
  std::string isSceneObjectId; // Authoring metadata; never a Play handle.
  std::string isObjectName; // Optional authoring name; old scenes fall back to the model name.
  std::optional<PrefabInstanceLink> isPrefabLink;
  scripting::ScriptSettings isScripting;
  scripting::GameplayObjectSettings isGameplay;
  AudioSourceSettingsMap isAudioSources;
  std::vector<AudioAnimationMarker> isAudioAnimationMarkers;
  std::vector<GameplayAnimationMarker> isGameplayAnimationMarkers;

  glm::vec3 isWorldPosition = glm::vec3(0.0f);
  glm::vec3 isWorldRotation = glm::vec3(0.0f);
  float isScale = 1.0f;
  bool isSwapYZAxis = false;
  
  unsigned int isFirstAnimClipNr = 0;
  unsigned int isSecondAnimClipNr = 0;
  float isFirstClipAnimPlayTimePos = 0.0f;
  float isSecondClipAnimPlayTimePos = 0.0f;
  float isAnimSpeedFactor = 1.0f;
  float isAnimBlendFactor = 0.0f;

  float isHeadLeftRightMove = 0.0f;
  float isHeadUpDownMove = 0.0f;

  int isInstanceIndexPosition = -1;
  int isInstancePerModelIndexPosition = -1;

  bool isNoMovement = false;
  glm::vec3 isAccel = glm::vec3(0.0f);
  bool isMoveKeyPressed = false;
  glm::vec3 isSpeed = glm::vec3(0.0f);
  moveDirection isMoveDirection = moveDirection::none;
  moveState isMoveState = moveState::idle;

  std::string isNodeTreeName;

  faceAnimation isFaceAnimType = faceAnimation::none;
  float isFaceAnimWeight = 0.0f;

  bool isInstanceOnGround = false;
  int isCurrentGroundTriangleIndex = -1;
  std::vector<int> isNeighborGroundTriangles{};

  navigation::FollowerSettings isScriptNavigation;
  bool isNavigationEnabled = false;
  int isPathTargetInstance = -1;
  int isPathStartTriangleIndex = -1;
  int isPathTargetTriangleIndex = -1;
  std::vector<int> isPathToTarget{};
};

/* temporary struct to catch the camera names from the save file */
struct ExtendedInstanceSettings : InstanceSettings {
  std::vector<std::string> eisCameraNames{};
};
