#pragma once
#include <string>
#include <vector>
#include <set>
#include <glm/glm.hpp>

#include "../model/InstanceSettings.h"
#include "../scripting/ScriptSerialization.h"
#include "../model/ModelSettings.h"
#include "CameraSettings.h"
#include "../model/BehaviorData.h"
#include "../model/LevelSettings.h"
#include "../vulkan/Enums.h"
#include "Logger.h"
#include "SceneObjectIds.h"

namespace YAML {
  /* support GLM types */
    template <>
    struct convert<glm::vec2> {
        static Node encode(const glm::vec2& value)
        {
            Node node(NodeType::Sequence);
            node.push_back(value.x);
            node.push_back(value.y);
            return node;
        }

        static bool decode(const Node& node, glm::vec2& value)
        {
            if (!node.IsSequence() || node.size() != 2) {
                Logger::log(1, "%s error: glm::vec2 must be a sequence and have 2 elements\n", __FUNCTION__);
                return false;
            }

            const float x = node[0].as<float>();
            const float y = node[1].as<float>();
            value = glm::vec2(x, y);
            return true;
        }
    };
    
  template<>
  struct convert<glm::vec3> {
    static Node encode(const glm::vec3& rhs) {
      Node node;
      node.push_back(rhs.x);
      node.push_back(rhs.y);
      node.push_back(rhs.z);
      return node;
    }

    static bool decode(const Node& node, glm::vec3& rhs) {
      if(!node.IsSequence() || node.size() != 3) {
        Logger::log(1, "%s error: glm::vec3 must be a sequence and have 3 elements\n", __FUNCTION__);
        return false;
      }

      rhs.x = node[0].as<float>();
      rhs.y = node[1].as<float>();
      rhs.z = node[2].as<float>();
      return true;
    }
  };

  template<>
  struct convert<glm::vec4> {
    static Node encode(const glm::vec4& rhs) {
      Node node;
      node.push_back(rhs.x);
      node.push_back(rhs.y);
      node.push_back(rhs.z);
      node.push_back(rhs.w);
      return node;
    }

    static bool decode(const Node& node, glm::vec4& rhs) {
      if(!node.IsSequence() || node.size() != 4) {
        Logger::log(1, "%s error: glm::vec4 must be a sequence and have 4 elements\n", __FUNCTION__);
        return false;
      }

      rhs.x = node[0].as<float>();
      rhs.y = node[1].as<float>();
      rhs.z = node[2].as<float>();
      rhs.w = node[3].as<float>();
      return true;
    }
  };

  /* read and write ActionAnimation */
  template<>
  struct convert<ActionAnimation> {
    static Node encode(const ActionAnimation& rhs) {
      Node node;
      node["clip"] = rhs.aaClipNr;;
      node["clip-speed"] = rhs.aaClipSpeed;
      return node;
    }

    static bool decode(const Node& node, ActionAnimation& rhs) {
      try {
        rhs.aaClipNr = node["clip"].as<int>();
        rhs.aaClipSpeed = node["clip-speed"].as<float>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse action animation mapping, using defaults\n", __FUNCTION__);
        rhs = ActionAnimation{};
      }
      return true;
    }
  };

  /* read and write moveState */
  template<>
  struct convert<moveState> {
    static Node encode(const moveState& rhs) {
      Node node;
      node = static_cast<int>(rhs);
      return node;
    }

    static bool decode(const Node& node, moveState& rhs) {
      try {
        rhs = static_cast<moveState>(node.as<int>());
      } catch (...) {
        Logger::log(1, "%s warning: could not parse move state, using default 'idle'\n", __FUNCTION__);
        rhs = moveState::idle;
      }
      return true;
    }
  };

  /* read and write moveDirection */
  template<>
  struct convert<moveDirection> {
    static Node encode(const moveDirection& rhs) {
      Node node;
      node = static_cast<int>(rhs);
      return node;
    }

    static bool decode(const Node& node, moveDirection& rhs) {
      try {
        rhs = static_cast<moveDirection>(node.as<int>());
      } catch (...) {
        Logger::log(1, "%s warning: could not parse move direction, using default 'none'\n", __FUNCTION__);
        rhs = moveDirection::none;
      }
      return true;
    }
  };

  /* read and write graphNodeType */
  template<>
  struct convert<graphNodeType> {
    static Node encode(const graphNodeType& rhs) {
      Node node;
      node = static_cast<int>(rhs);
      return node;
    }

    static bool decode(const Node& node, graphNodeType& rhs) {
      try {
        rhs = static_cast<graphNodeType>(node.as<int>());
      } catch (...) {
        Logger::log(1, "%s warning: could not parse graph node type, using default 'none'\n", __FUNCTION__);
        rhs = graphNodeType::none;
      }
      return true;
    }
  };

  /* read and write faceAnimations */
  template<>
  struct convert<faceAnimation> {
    static Node encode(const faceAnimation& rhs) {
      Node node;
      node = static_cast<int>(rhs);
      return node;
    }

    static bool decode(const Node& node, faceAnimation& rhs) {
      try {
        rhs = static_cast<faceAnimation>(node.as<int>());
      } catch (...) {
        Logger::log(1, "%s warning: could not parse face animation type, using default 'none'\n", __FUNCTION__);
        rhs = faceAnimation::none;
      }
      return true;
    }
  };

  /* read and write headMoveDirection */
  template<>
  struct convert<headMoveDirection> {
    static Node encode(const headMoveDirection& rhs) {
      Node node;
      node = static_cast<int>(rhs);
      return node;
    }

    static bool decode(const Node& node, headMoveDirection& rhs) {
      try {
        rhs = static_cast<headMoveDirection>(node.as<int>());
      } catch (...) {
        Logger::log(1, "%s warning: could not parse head move direction type, using default 'left'\n", __FUNCTION__);
        rhs = headMoveDirection::left;
      }
      return true;
    }
  };

  /* read and write timeOfDay */
  template<>
  struct convert<timeOfDay> {
    static Node encode(const timeOfDay& rhs) {
      Node node;
      node = static_cast<int>(rhs);
      return node;
    }

    static bool decode(const Node& node, timeOfDay& rhs) {
      try {
        rhs = static_cast<timeOfDay>(node.as<int>());
      } catch (...) {
        Logger::log(1, "%s warning: could not parse head move direction type, using default 'noon'\n", __FUNCTION__);
        rhs = timeOfDay::noon;
      }
      return true;
    }
  };

  template<>
  struct convert<SoundAsset> {
    static Node encode(const SoundAsset& rhs) { return convert<std::vector<std::string>>::encode(rhs.files); }
    static bool decode(const Node& node, SoundAsset& rhs) { return convert<std::vector<std::string>>::decode(node, rhs.files); }
  };

  template<>
  struct convert<AudioSurface> {
    static Node encode(const AudioSurface& rhs) {
      Node n;
      n["footstep-asset"] = rhs.footstepAsset;
      n["transmission"] = rhs.transmission;
      n["color"] = rhs.color;
      return n;
    }
    static bool decode(const Node& n, AudioSurface& rhs) {
      if (!n.IsMap()) return false;
      rhs.footstepAsset = n["footstep-asset"].as<std::string>("");
      rhs.transmission = n["transmission"].as<glm::vec3>(rhs.transmission);
      rhs.color = n["color"].as<glm::vec3>(rhs.color);
      return true;
    }
  };

  template<>
  struct convert<AudioAnimationMarker> {
    static Node encode(const AudioAnimationMarker& rhs) {
      Node n;
      n["clip"] = rhs.clip;
      n["phase"] = rhs.phase;
      n["event"] = rhs.event;
      return n;
    }
    static bool decode(const Node& n, AudioAnimationMarker& rhs) {
      if (!n.IsMap()) return false;
      rhs.clip = n["clip"].as<int>(0);
      rhs.phase = n["phase"].as<float>(0.5f);
      rhs.event = n["event"].as<std::string>("");
      return true;
    }
  };

  template<>
  struct convert<GameplayAnimationMarker> {
    static Node encode(const GameplayAnimationMarker& rhs) {
      Node n;
      n["clip"] = rhs.clip;
      n["phase"] = rhs.phase;
      n["name"] = rhs.name;
      if (rhs.includeMixer) n["include-mixer"] = true;
      return n;
    }
    static bool decode(const Node& n, GameplayAnimationMarker& rhs) {
      if (!n.IsMap()) return false;
      rhs.clip = n["clip"].as<unsigned>(0);
      rhs.phase = n["phase"].as<float>(0.5f);
      rhs.name = n["name"].as<std::string>("");
      rhs.includeMixer = n["include-mixer"].as<bool>(false);
      return true;
    }
  };

  inline Node EncodeGameplayAnimationMarkers(const InstanceSettings& instance) {
    if (instance.isGameplayAnimationMarkers.empty()) return Node(NodeType::Undefined);
    return convert<std::vector<GameplayAnimationMarker>>::encode(instance.isGameplayAnimationMarkers);
  }

  // The editor's .acfg writer emits fields directly; the Node codec is used by prefab and Play-scene assets.
  inline void EmitGameplayAnimationMarkers(Emitter& out, const InstanceSettings& instance) {
    if (const auto markers = EncodeGameplayAnimationMarkers(instance)) {
      out << Key << "gameplay-animation-markers" << Value << markers;
    }
  }

  template<>
  struct convert<AudioSourceSettings> {
    static Node encode(const AudioSourceSettings& rhs) {
      Node node;
      node["file"] = rhs.file;
      if (!rhs.asset.empty()) node["asset"] = rhs.asset;
      if (!rhs.event.empty()) node["event"] = rhs.event;
      if (!rhs.stateLoop.empty()) node["state-loop"] = rhs.stateLoop;
      const char* type = "sound-3d";
      switch (rhs.type) {
        case AudioSourceType::dialog3D: type = "dialog-3d"; break;
        case AudioSourceType::dialog2D: type = "dialog-2d"; break;
        case AudioSourceType::music2D: type = "music-2d"; break;
        default: break;
      }
      node["type"] = type;
      node["volume"] = rhs.volume;
      node["loop"] = rhs.loop;
      node["play-on-start"] = rhs.playOnStart;
      node["min-distance"] = rhs.minDistance;
      node["max-distance"] = rhs.maxDistance;
      node["doppler"] = rhs.doppler;
      node["occlusion"] = rhs.occlusion;
      node["offset"] = rhs.offset;
      return node;
    }

    static bool decode(const Node& node, AudioSourceSettings& rhs) {
      if (!node.IsMap()) return false;
      rhs = AudioSourceSettings{};
      rhs.file = node["file"].as<std::string>("");
      rhs.asset = node["asset"].as<std::string>("");
      rhs.event = node["event"].as<std::string>("");
      rhs.stateLoop = node["state-loop"].as<std::string>("");
      const auto type = node["type"].as<std::string>("sound-3d");
      if (type == "dialog-3d") rhs.type = AudioSourceType::dialog3D;
      else if (type == "dialog-2d") rhs.type = AudioSourceType::dialog2D;
      else if (type == "music-2d") rhs.type = AudioSourceType::music2D;
      rhs.volume = node["volume"].as<float>(rhs.volume);
      rhs.loop = node["loop"].as<bool>(rhs.loop);
      rhs.playOnStart = node["play-on-start"].as<bool>(rhs.playOnStart);
      rhs.minDistance = node["min-distance"].as<float>(rhs.minDistance);
      rhs.maxDistance = node["max-distance"].as<float>(rhs.maxDistance);
      rhs.doppler = node["doppler"].as<float>(rhs.doppler);
      rhs.occlusion = node["occlusion"].as<bool>(rhs.occlusion);
      rhs.offset = node["offset"].as<glm::vec3>(rhs.offset);
      return true;
    }
  };

  // Share the field name and canonical form with the editor's direct .acfg writer.
  inline constexpr auto SceneObjectIdKey = "object-id";
  inline constexpr auto SceneParentIdKey = "parent-id";
  inline void EmitSceneObjectIds(Emitter& out, const InstanceSettings& instance) {
    if (const auto key = scene_object_ids::Canonical(instance.isSceneObjectId); !key.empty())
      out << Key << SceneObjectIdKey << Value << key;
    if (const auto key = scene_object_ids::Canonical(instance.isSceneParentId); !key.empty())
      out << Key << SceneParentIdKey << Value << key;
  }

  inline constexpr auto PrefabLinkKey = "prefab-link";
  inline Node EncodePrefabLink(const InstanceSettings& instance) {
    if (!instance.isPrefabLink || !instance.isPrefabLink->IsValid()) return Node(NodeType::Undefined);
    Node node(NodeType::Map);
    node["project"] = instance.isPrefabLink->project;
    node["reference"] = instance.isPrefabLink->reference;
    if (instance.isPrefabLink->IsTree()) {
      node["tree-root"] = instance.isPrefabLink->treeRoot;
      node["tree-node"] = instance.isPrefabLink->treeNode;
      node["source-name"] = instance.isPrefabLink->sourceName;
    }
    return node;
  }
  inline void EmitPrefabLink(Emitter& out, const InstanceSettings& instance) {
    if (const auto link = EncodePrefabLink(instance)) out << Key << PrefabLinkKey << Value << link;
  }
  inline std::optional<PrefabInstanceLink> DecodePrefabLink(const Node& node) {
    if (!node || !node.IsMap() || (node.size() != 2 && node.size() != 5)) return {};
    const auto project = node["project"], reference = node["reference"];
    if (!project || !reference || !project.IsScalar() || !reference.IsScalar()) return {};
    PrefabInstanceLink link{project.Scalar(), reference.Scalar()};
    if (node.size() == 5) {
      const auto root = node["tree-root"], index = node["tree-node"], name = node["source-name"];
      if (!root || !root.IsScalar() || root.Scalar().empty() || !index || !index.IsScalar() || !name || !name.IsScalar()) return {};
      link.sourceName = name.Scalar();
      link.treeRoot = root.Scalar();
      link.treeNode = index.as<std::size_t>(128);
    }
    return link.IsValid() ? std::optional(std::move(link)) : std::nullopt;
  }

  inline constexpr auto ScriptNavigationKey = "script-navigation";

  inline Node EncodeScriptNavigation(const InstanceSettings& instance) {
    const auto& settings = instance.isScriptNavigation;
    if (!settings.IsValid() || settings == navigation::FollowerSettings{}) return Node(NodeType::Undefined);
    Node result(NodeType::Map);
    result["speed"] = settings.speed;
    result["stopping-distance"] = settings.stoppingDistance;
    if (settings.acceleration != 0) result["acceleration"] = settings.acceleration;
    if (settings.deceleration != 0) result["deceleration"] = settings.deceleration;
    if (settings.turnSpeed != 0) result["turn-speed"] = settings.turnSpeed;
    return result;
  }

  inline void EmitScriptNavigation(Emitter& out, const InstanceSettings& instance) {
    if (const auto profile = EncodeScriptNavigation(instance)) out << Key << ScriptNavigationKey << Value << profile;
  }

  inline navigation::FollowerSettings DecodeScriptNavigation(const Node& profile) {
    if (!profile) return {};
    try {
      if (profile.IsMap()) {
        navigation::FollowerSettings settings;
        if (profile["speed"]) settings.speed = profile["speed"].as<float>();
        if (profile["stopping-distance"]) settings.stoppingDistance = profile["stopping-distance"].as<float>();
        if (profile["acceleration"]) settings.acceleration = profile["acceleration"].as<float>();
        if (profile["deceleration"]) settings.deceleration = profile["deceleration"].as<float>();
        if (profile["turn-speed"]) settings.turnSpeed = profile["turn-speed"].as<float>();
        if (settings.IsValid()) return settings;
      }
    } catch (const Exception&) {}
    Logger::log(1, "Navigation: ignoring invalid authored follower profile\n");
    return {};
  }

  /* read and write InstanceSettings */
  template<>
  struct convert<ExtendedInstanceSettings> {
    static Node encode(const ExtendedInstanceSettings& rhs) {
      Node node;
      node["model-file"] = rhs.isModelFile;
      if (const auto key = scene_object_ids::Canonical(rhs.isSceneObjectId); !key.empty()) node[SceneObjectIdKey] = key;
      if (const auto key = scene_object_ids::Canonical(rhs.isSceneParentId); !key.empty()) node[SceneParentIdKey] = key;
      if (const auto link = EncodePrefabLink(rhs)) node[PrefabLinkKey] = link;
      if (!rhs.isObjectName.empty()) node["object-name"] = rhs.isObjectName;
      node["position"] = rhs.isWorldPosition;
      node["rotation"] = rhs.isWorldRotation;
      node["scale"] = rhs.isScale;
      node["swap-axes"] = rhs.isSwapYZAxis;
      node["1st-anim-clip-number"] = rhs.isFirstAnimClipNr;
      node["2nd-anim-clip-number"] = rhs.isSecondAnimClipNr;
      node["anim-clip-speed"] = rhs.isAnimSpeedFactor;
      node["anim-blend-factor"] = rhs.isAnimBlendFactor;
      node["target-of-cameras"] = rhs.eisCameraNames;
      if (!rhs.isGameplay.empty()) node["gameplay"] = scripting::EncodeGameplayObject(rhs.isGameplay);
      if (!rhs.isScripting.empty()) node["scripting"] = scripting::EncodeScriptSettings(rhs.isScripting);
      if (!rhs.isAudioSources.empty()) node["audio-sources"] = rhs.isAudioSources;
      if (!rhs.isAudioAnimationMarkers.empty()) node["audio-animation-markers"] = rhs.isAudioAnimationMarkers;
      if (const auto markers = EncodeGameplayAnimationMarkers(rhs)) node["gameplay-animation-markers"] = markers;
      if (!rhs.isNodeTreeName.empty()) {
        node["node-tree"] = rhs.isNodeTreeName;
      }
      if (rhs.isFaceAnimType != faceAnimation::none) {
        node["face-anim"] = rhs.isFaceAnimType;
        node["face-anim-weight"] = rhs.isFaceAnimWeight;
      }
      if (rhs.isHeadLeftRightMove != 0.0f) {
        node["head-anim-left-right-timestamp"] = rhs.isHeadLeftRightMove;
      }
      if (rhs.isHeadUpDownMove != 0.0f) {
        node["head-anim-up-down-timestamp"] = rhs.isHeadUpDownMove;
      }
      if (const auto profile = EncodeScriptNavigation(rhs)) node[ScriptNavigationKey] = profile;
      node["enable-navigation"] = rhs.isNavigationEnabled;
      node["path-target-instance"] = rhs.isPathTargetInstance;
      return node;
    }

    static bool decode(const Node& node, ExtendedInstanceSettings& rhs) {
      InstanceSettings defaultSettings{};
      rhs.isModelFile = node["model-file"].as<std::string>();
      const auto objectId = node[SceneObjectIdKey];
      rhs.isSceneObjectId = (objectId && objectId.IsScalar()) ? scene_object_ids::Canonical(objectId.Scalar()) : std::string{};
      const auto parentId = node[SceneParentIdKey];
      rhs.isSceneParentId = (parentId && parentId.IsScalar()) ? scene_object_ids::Canonical(parentId.Scalar()) : std::string{};
      rhs.isPrefabLink = DecodePrefabLink(node[PrefabLinkKey]);
      rhs.isObjectName = node["object-name"].as<std::string>("");
      if (rhs.isObjectName.size() > 256 || rhs.isObjectName.find('\0') != rhs.isObjectName.npos) rhs.isObjectName.clear();
      rhs.isGameplay = scripting::DecodeGameplayObject(node["gameplay"]);
      rhs.isScripting = scripting::DecodeScriptSettings(node["scripting"]);
      rhs.isAudioSources.clear();
      rhs.isAudioAnimationMarkers = node["audio-animation-markers"].as<std::vector<AudioAnimationMarker>>(std::vector<AudioAnimationMarker>{});
      rhs.isGameplayAnimationMarkers.clear();
      if (const auto markers = node["gameplay-animation-markers"]; markers && markers.IsSequence()) {
        for (std::size_t i = 0; i < std::min(markers.size(), MaxGameplayAnimationMarkers); ++i) {
          try { rhs.isGameplayAnimationMarkers.push_back(markers[i].as<GameplayAnimationMarker>()); }
          catch (const YAML::Exception&) { /* Ignore malformed optional rows, not the instance. */ }
        }
      }
      const auto sources = node["audio-sources"];
      if (sources && sources.IsMap()) {
        for (const auto& entry : sources) {
          const auto name = entry.first.as<std::string>("");
          if (name.empty() || !entry.second.IsMap()) continue;
          try {
            rhs.isAudioSources.emplace(name, entry.second.as<AudioSourceSettings>());
          } catch (const YAML::Exception&) {
            Logger::log(1, "Audio: ignoring invalid source '%s' on model '%s'\n", name.c_str(), rhs.isModelFile.c_str());
          }
        }
      }
      try {
        rhs.isWorldPosition = node["position"].as<glm::vec3>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse position of an instance of model '%s', init with a default value\n", __FUNCTION__, rhs.isModelFile.c_str());
        rhs.isWorldPosition = defaultSettings.isWorldPosition;
      }
      try {
        rhs.isWorldRotation = node["rotation"].as<glm::vec3>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse rotation of an instance of model '%s', init with a default value\n", __FUNCTION__, rhs.isModelFile.c_str());
        rhs.isWorldRotation = defaultSettings.isWorldRotation;
      }
      try {
        rhs.isScale = node["scale"].as<float>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse scaling of an instance of model '%s', init with a default value\n", __FUNCTION__, rhs.isModelFile.c_str());
        rhs.isScale = defaultSettings.isScale;
      }
      try {
        rhs.isSwapYZAxis = node["swap-axes"].as<bool>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse Y-Z axis swapping oof an instance f model '%s', init with a default value\n", __FUNCTION__, rhs.isModelFile.c_str());
        rhs.isSwapYZAxis = defaultSettings.isSwapYZAxis;
      }
      /* migrate from old config */
      if (node["anim-clip-number"]) {
        Logger::log(1, "%s: found old (single) anim clip number, using it as first and second clip\n", __FUNCTION__);
        try {
          rhs.isFirstAnimClipNr = node["anim-clip-number"].as<int>();
          rhs.isSecondAnimClipNr = node["anim-clip-number"].as<int>();
          rhs.isAnimBlendFactor = 0.0f;
        } catch (...) {
          Logger::log(1, "%s warning: could not parse old anim clip number of an instance of model '%s', init with a default value\n", __FUNCTION__, rhs.isModelFile.c_str());
          rhs.isFirstAnimClipNr = defaultSettings.isFirstAnimClipNr;
          rhs.isSecondAnimClipNr = defaultSettings.isSecondAnimClipNr;
          rhs.isAnimBlendFactor = defaultSettings.isAnimBlendFactor;
        }
      } else {
        try {
          rhs.isFirstAnimClipNr = node["1st-anim-clip-number"].as<int>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse first anim clip number of an instance of model '%s', init with a default value\n", __FUNCTION__, rhs.isModelFile.c_str());
          rhs.isFirstAnimClipNr = defaultSettings.isFirstAnimClipNr;
        }
        try {
          rhs.isSecondAnimClipNr = node["2nd-anim-clip-number"].as<int>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse anim clip number of an instance of model '%s', init with a default value\n", __FUNCTION__, rhs.isModelFile.c_str());
          rhs.isSecondAnimClipNr = defaultSettings.isSecondAnimClipNr;
        }
      }
      try {
        rhs.isAnimSpeedFactor = node["anim-clip-speed"].as<float>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse anim clip speed of an instance of model '%s', init with a default value\n", __FUNCTION__, rhs.isModelFile.c_str());
        rhs.isAnimSpeedFactor = defaultSettings.isAnimSpeedFactor;
      }
      try {
        rhs.isAnimBlendFactor = node["anim-blend-factor"].as<float>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse anim blend factor of an instance of model '%s', init with a default value\n", __FUNCTION__, rhs.isModelFile.c_str());
        rhs.isAnimBlendFactor = defaultSettings.isAnimBlendFactor;
      }
      if (node["target-of-cameras"]) {
        try {
          rhs.eisCameraNames = node["target-of-cameras"].as<std::vector<std::string>>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse target camera of an instance of model '%s', ignoring\n", __FUNCTION__, rhs.isModelFile.c_str());
        }
      }
      if (node["node-tree"]) {
        try {
          rhs.isNodeTreeName = node["node-tree"].as<std::string>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse mode tree name of an instance of model '%s', ignoring\n", __FUNCTION__, rhs.isModelFile.c_str());
        }
      }
      if (node["face-anim"]) {
        try {
          rhs.isFaceAnimType = node["face-anim"].as<faceAnimation>();
          rhs.isFaceAnimWeight = node["face-anim-weight"].as<float>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse face anim settings of an instance of model '%s', ignoring\n", __FUNCTION__, rhs.isModelFile.c_str());
          rhs.isFaceAnimType = faceAnimation::none;
          rhs.isFaceAnimWeight = defaultSettings.isFaceAnimWeight;
        }
      }
      if (node["head-anim-left-right-timestamp"]) {
        try {
          rhs.isHeadLeftRightMove = node["head-anim-left-right-timestamp"].as<float>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse head left/right anim settings of an instance of model '%s', ignoring\n", __FUNCTION__, rhs.isModelFile.c_str());
          rhs.isHeadLeftRightMove = defaultSettings.isHeadLeftRightMove;
        }
      }
      if (node["head-anim-up-down-timestamp"]) {
        try {
          rhs.isHeadUpDownMove = node["head-anim-up-down-timestamp"].as<float>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse head up/down anim settings of an instance of model '%s', ignoring\n", __FUNCTION__, rhs.isModelFile.c_str());
          rhs.isHeadUpDownMove = defaultSettings.isHeadUpDownMove;
        }
      }
      rhs.isScriptNavigation = DecodeScriptNavigation(node[ScriptNavigationKey]);
      if (node["enable-navigation"]) {
        try {
          rhs.isNavigationEnabled = node["enable-navigation"].as<bool>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse navigation status of an instance of model '%s', ignoring\n", __FUNCTION__, rhs.isModelFile.c_str());
          rhs.isNavigationEnabled = false;
        }
      }
      if (node["path-target-instance"]) {
        try {
          rhs.isPathTargetInstance = node["path-target-instance"].as<int>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse navigation target of an instance of model '%s', ignoring\n", __FUNCTION__, rhs.isModelFile.c_str());
          rhs.isPathTargetInstance = defaultSettings.isPathTargetInstance;
        }
      }
      return true;
    }
  };

  inline constexpr auto PlayVisibilityMaskKey = "play-visibility-mask";

  inline bool HasCustomPlayVisibilityMask(const CameraSettings& settings) {
    return settings.csPlayVisibilityMask != scripting::AllGameplayLayers;
  }

  inline void EmitPlayVisibilityMask(Emitter& out, const CameraSettings& settings) {
    if (HasCustomPlayVisibilityMask(settings)) out << Key << PlayVisibilityMaskKey << Value << settings.csPlayVisibilityMask;
  }

  /* read and write CameraSettings */
  template<>
  struct convert<CameraSettings> {
    static Node encode(const CameraSettings& rhs) {
      Node node;
      node["camera-name"] = rhs.csCamName;
      if (HasCustomPlayVisibilityMask(rhs)) node[PlayVisibilityMaskKey] = rhs.csPlayVisibilityMask;
      node["position"] = rhs.csWorldPosition;
      node["view-azimuth"] = rhs.csViewAzimuth;
      node["view-elevation"] = rhs.csViewElevation;
      if (rhs.csCamProjection == cameraProjection::perspective) {
        node["field-of-view"] = rhs.csFieldOfView;
      }
      if (rhs.csCamProjection == cameraProjection::orthogonal) {
        node["ortho-scale"] = rhs.csOrthoScale;
      }
      node["camera-type"] = static_cast<int>(rhs.csCamType);
      node["camera-projection"] = static_cast<int>(rhs.csCamProjection);
      if (rhs.csCamType == cameraType::firstPerson) {
        node["1st-person-view-lock"] = rhs.csFirstPersonLockView;
        node["1st-person-bone-to-follow"] = rhs.csFirstPersonBoneToFollow;
        node["1st-person-view-offsets"] = rhs.csFirstPersonOffsets;
      }
      if (rhs.csCamType == cameraType::thirdPerson) {
        node["3rd-person-view-distance"] = rhs.csThirdPersonDistance ;
        node["3rd-person-height-offset"] = rhs.csThirdPersonHeightOffset;
      }
      if (rhs.csCamType == cameraType::stationaryFollowing) {
        node["follow-cam-height-offset"] = rhs.csFollowCamHeightOffset;
      }
      return node;
    }

    static bool decode(const Node& node, CameraSettings& rhs) {
      CameraSettings defaultSettings{};
      rhs.csCamName = node["camera-name"].as<std::string>();
      rhs.csPlayVisibilityMask = scripting::AllGameplayLayers;
      if (const auto mask = node[PlayVisibilityMaskKey]) {
        try {
          rhs.csPlayVisibilityMask = mask.as<scripting::LayerMask>();
        } catch (const YAML::Exception&) {
          Logger::log(1, "%s warning: invalid Play visibility mask for camera '%s', using all layers\n", __FUNCTION__, rhs.csCamName.c_str());
        }
      }
      try {
        rhs.csWorldPosition = node["position"].as<glm::vec3>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse position of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
        rhs.csWorldPosition = defaultSettings.csWorldPosition;
      }
      try {
        rhs.csViewAzimuth = node["view-azimuth"].as<float>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse azimuth of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
        rhs.csViewAzimuth = defaultSettings.csViewAzimuth;
      }
      try {
        rhs.csViewElevation = node["view-elevation"].as<float>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse elevation of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
        rhs.csViewElevation = defaultSettings.csViewElevation;
      }
      if (node["field-of-view"]) {
        try {
          rhs.csFieldOfView = node["field-of-view"].as<int>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse field of view of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
          rhs.csFieldOfView = defaultSettings.csFieldOfView;
        }
      }
      if (node["ortho-scale"]) {
        try {
          rhs.csOrthoScale = node["ortho-scale"].as<float>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse orthogonal scale of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
          rhs.csOrthoScale = defaultSettings.csOrthoScale;
        }
      }
      try {
        rhs.csCamType = static_cast<cameraType>(node["camera-type"].as<int>());
      } catch (...) {
        Logger::log(1, "%s warning: could not parse default type of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
        rhs.csCamType = defaultSettings.csCamType;
      }

      if (rhs.csCamType == cameraType::free || rhs.csCamType == cameraType::stationary || rhs.csCamType == cameraType::stationaryFollowing) {
        try {
          rhs.csCamProjection = static_cast<cameraProjection>(node["camera-projection"].as<int>());
        } catch (...) {
          Logger::log(1, "%s warning: could not parse projection mode of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
          rhs.csCamProjection = defaultSettings.csCamProjection;
        }
      }
      if (rhs.csCamType == cameraType::firstPerson) {
        if (node["1st-person-view-lock"]) {
          try {
            rhs.csFirstPersonLockView = node["1st-person-view-lock"].as<bool>();
          } catch (...) {
            Logger::log(1, "%s warning: could not parse first person view lock of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
            rhs.csFirstPersonLockView = defaultSettings.csFirstPersonLockView;
          }
        }
        if (node["1st-person-bone-to-follow"]) {
          try {
            rhs.csFirstPersonBoneToFollow = node["1st-person-bone-to-follow"].as<int>();
          } catch (...) {
            Logger::log(1, "%s warning: could not parse first person bone to follow of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
            rhs.csFirstPersonBoneToFollow = defaultSettings.csFirstPersonBoneToFollow;
          }
        }
        if (node["1st-person-view-offsets"]) {
          try {
            rhs.csFirstPersonOffsets = node["1st-person-view-offsets"].as<glm::vec3>();
          } catch (...) {
            Logger::log(1, "%s warning: could not parse first person view offset of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
            rhs.csFirstPersonOffsets = defaultSettings.csFirstPersonOffsets;
          }
        }
      }
      if (rhs.csCamType == cameraType::thirdPerson) {
        if (node["3rd-person-view-distance"]) {
          try {
            rhs.csThirdPersonDistance = node["3rd-person-view-distance"].as<float>();
          } catch (...) {
            Logger::log(1, "%s warning: could not parse third person view distance of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
            rhs.csThirdPersonDistance = defaultSettings.csThirdPersonDistance;
          }
        }
        if (node["3rd-person-view-height-offset"]) {
          try {
            rhs.csThirdPersonHeightOffset = node["3rd-person-height-offset"].as<float>();
          } catch (...) {
            Logger::log(1, "%s warning: could not parse third person view height offset of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
            rhs.csThirdPersonHeightOffset = defaultSettings.csThirdPersonHeightOffset;
          }
        }
      }
      if (rhs.csCamType == cameraType::stationaryFollowing) {
        if (node["follow-cam-height-offset"]) {
          try {
            rhs.csFollowCamHeightOffset = node["follow-cam-height-offset"].as<float>();
          } catch (...) {
            Logger::log(1, "%s warning: could not parse follow cam height offset of camera '%s', init with a default value\n", __FUNCTION__, rhs.csCamName.c_str());
            rhs.csFollowCamHeightOffset = defaultSettings.csFollowCamHeightOffset;
          }
        }
      }
      return true;
    }
  };

  /* read and write IdleWalkRunBlending */
  template<>
  struct convert<IdleWalkRunBlending> {
    static Node encode(const IdleWalkRunBlending& rhs) {
      Node node;
      node["idle-clip"] = rhs.iwrbIdleClipNr;
      node["idle-clip-speed"] = rhs.iwrbIdleClipSpeed;
      node["walk-clip"] = rhs.iwrbWalkClipNr;
      node["walk-clip-speed"] = rhs.iwrbWalkClipSpeed;
      node["run-clip"] = rhs.iwrbRunClipNr;
      node["run-clip-speed"] = rhs.iwrbRunClipSpeed;
      return node;
    }

    static bool decode(const Node& node, IdleWalkRunBlending& rhs) {
      try {
        rhs.iwrbIdleClipNr = node["idle-clip"].as<int>();
        rhs.iwrbIdleClipSpeed = node["idle-clip-speed"].as<float>();
        rhs.iwrbWalkClipNr = node["walk-clip"].as<int>();
        rhs.iwrbWalkClipSpeed = node["walk-clip-speed"].as<float>();
        rhs.iwrbRunClipNr = node["run-clip"].as<int>();
        rhs.iwrbRunClipSpeed = node["run-clip-speed"].as<float>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse idle/walk/run blendings, using defaults\n", __FUNCTION__);
        rhs = IdleWalkRunBlending{};
      }
      return true;
    }
  };

  inline Node encodePhysXModelSettings(const ModelSettings& settings) {
    Node node;
    node["body"] = static_cast<int>(settings.isPhysX.type);
    node["enabled"] = settings.isPhysX.enabled;
    node["collide-with-level"] = settings.isPhysX.collideWithLevel;
    node["collider"] = settings.isPhysX.collider == PhysicsCollider::box ? "box" :
        settings.isPhysX.collider == PhysicsCollider::sphere ? "sphere" : "capsule";
    const auto role = settings.isPhysX.role;
    node["shape-role"] = role == PhysicsShapeRole::trigger ? "trigger" :
        role == PhysicsShapeRole::sceneQuery ? "scene-query" : "simulation";
    node["box-min"] = settings.mManualAabbMinPhysX;
    node["box-max"] = settings.mManualAabbMaxPhysX;
    node["sphere"] = settings.BoundingSphereAdjustmentPhysX;
    node["capsule-dimensions"] = settings.mCapsuleDimensionsPhysX;
    node["capsule-offset"] = settings.mCapsuleOffsetPhysX;
    node["capsule-segments"] = settings.mCapsuleSegmentsPhysX;
    node["mass"] = settings.massPhysX;
    node["hit-zones"] = settings.msPhysXHitZones;
    return node;
  }

  inline void decodePhysXModelSettings(const Node& node, ModelSettings& settings) {
    if (!node || !node.IsMap()) {
      return;
    }
    const int body = node["body"].as<int>(0);
    if (body >= 0 && body <= static_cast<int>(PhysicsBodyType::kinematicBody)) {
      settings.isPhysX.type = static_cast<PhysicsBodyType>(body);
    }
    settings.isPhysX.enabled = node["enabled"].as<bool>(true);
    settings.isPhysX.collideWithLevel = node["collide-with-level"].as<bool>(true);
    const auto collider = node["collider"].as<std::string>("capsule");
    settings.isPhysX.collider = collider == "box" ? PhysicsCollider::box :
        collider == "sphere" ? PhysicsCollider::sphere : PhysicsCollider::capsule;
    const auto role = node["shape-role"].as<std::string>("simulation");
    settings.isPhysX.role = role == "trigger" ? PhysicsShapeRole::trigger :
        role == "scene-query" ? PhysicsShapeRole::sceneQuery : PhysicsShapeRole::simulation;
    const auto offset = node["offset"].as<glm::vec3>(glm::vec3(0.0f));
    const auto extents = node["half-extents"].as<glm::vec3>(glm::vec3(0.5f));
    const float radius = node["radius"].as<float>(0.5f);
    const float halfHeight = node["half-height"].as<float>(0.5f);
    settings.mManualAabbMinPhysX = node["box-min"].as<glm::vec3>(offset - extents);
    settings.mManualAabbMaxPhysX = node["box-max"].as<glm::vec3>(offset + extents);
    settings.BoundingSphereAdjustmentPhysX = node["sphere"].as<glm::vec4>(glm::vec4(offset, radius));
    settings.mCapsuleDimensionsPhysX = node["capsule-dimensions"].as<glm::vec2>(glm::vec2(radius, 2.0f * halfHeight));
    settings.mCapsuleOffsetPhysX = node["capsule-offset"].as<glm::vec3>(offset);
    settings.mCapsuleSegmentsPhysX = node["capsule-segments"].as<glm::vec2>(settings.mCapsuleSegmentsPhysX);
    settings.massPhysX = node["mass"].as<float>(settings.massPhysX);
    settings.msPhysXHitZones = node["hit-zones"].as<std::vector<glm::vec4>>(std::vector<glm::vec4>{});
  }

  /* read and write ModelSettings */
  template<>
  struct convert<ModelSettings> {
    static Node encode(const ModelSettings& rhs) {
      Node node;
      node["model-file"] = rhs.msModelFilenamePath;
      node["model-name"] = rhs.msModelFilename;
      node["is-nav-target"] = rhs.msUseAsNavigationTarget;
      Node clips = node["idle-walk-run-clips"];
      for (const auto& blend : rhs.msIWRBlendings) {
        clips[blend.first] = blend.second;
      }
      clips = node["action-clips"];
      for (const auto& blend : rhs.msActionClipMappings) {
        clips[blend.first] = blend.second;
      }
      clips = node["action-sequences"];
      for (const auto& state : rhs.msAllowedStateOrder) {
        clips[state.first] = state.second;
      }
      node["forward-speed-factor"] = rhs.msForwardSpeedFactor;
      node["physx"] = encodePhysXModelSettings(rhs);
      clips = node["head-movement-mappings"];
      for (const auto& state : rhs.msHeadMoveClipMappings) {
        clips[state.first] = state.second;
      }
      return node;
    }

    static bool decode(const Node& node, ModelSettings& rhs) {
      ModelSettings defaultSettings{};
      decodePhysXModelSettings(node["physx"], rhs);
      try {
        rhs.msModelFilenamePath = node["model-file"].as<std::string>();
        rhs.msModelFilename = node["model-name"].as<std::string>();
      } catch (...) {
        Logger::log(1, "%s error: could not parse model file or model name\n", __FUNCTION__);
        return false;
      }
      if (Node clipNode = node["idle-walk-run-clips"]) {
        try {
          for (size_t i = 0; i < clipNode.size(); ++i) {
            std::map<moveDirection, IdleWalkRunBlending> entry = clipNode[i].as<std::map<moveDirection, IdleWalkRunBlending>>();
            rhs.msIWRBlendings.insert(entry.begin(), entry.end());
          }
        } catch (...) {
          Logger::log(1, "%s warning: could not parse idle/walk/run blendings of model '%s', using empty defaults'\n", __FUNCTION__, rhs.msModelFilename.c_str());
          rhs.msIWRBlendings = defaultSettings.msIWRBlendings;
        }
      }
      if (Node clipNode = node["action-clips"]) {
        try {
          for (size_t i = 0; i < clipNode.size(); ++i) {
            std::map<moveState, ActionAnimation> entry = clipNode[i].as<std::map<moveState, ActionAnimation>>();
            rhs.msActionClipMappings.insert(entry.begin(), entry.end());
          }
        } catch(...) {
          Logger::log(1, "%s warning: could not parse action clip mappings of model '%s', using empty defaults'\n", __FUNCTION__, rhs.msModelFilename.c_str());
          rhs.msActionClipMappings = defaultSettings.msActionClipMappings;
        }
      }
      if (Node clipNode = node["action-sequences"]) {
        try {
          for (size_t i = 0; i < clipNode.size(); ++i) {
            /* std::set does not work, but std::map does... */
            std::map<moveState, moveState> entry = clipNode[i].as<std::map<moveState, moveState>>();
            std::pair<moveState, moveState> state = std::make_pair(entry.begin()->first, entry.begin()->second);
            rhs.msAllowedStateOrder.insert(state);
          }
        } catch (...) {
          Logger::log(1, "%s warning: could not parse allowed clip order of model '%s', using empty defaults'\n", __FUNCTION__, rhs.msModelFilename.c_str());
          rhs.msAllowedStateOrder = defaultSettings.msAllowedStateOrder;
        }
      }
      if (Node clipNode = node["forward-speed-factor"]) {
        try {
          rhs.msForwardSpeedFactor = node["forward-speed-factor"].as<float>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse forward speed factor of model '%s', using empty defaults'\n", __FUNCTION__, rhs.msModelFilename.c_str());
          rhs.msForwardSpeedFactor = defaultSettings.msForwardSpeedFactor;
        }
      }
      if (Node clipNode = node["head-movement-mappings"]) {
        try {
          for (size_t i = 0; i < clipNode.size(); ++i) {
            std::map<headMoveDirection, int> entry = clipNode[i].as<std::map<headMoveDirection, int>>();
            rhs.msHeadMoveClipMappings.insert(entry.begin(), entry.end());
          }
        } catch (...) {
          Logger::log(1, "%s warning: could not parse head move clip mappings of model '%s', using empty defaults'\n", __FUNCTION__, rhs.msModelFilename.c_str());
          rhs.msHeadMoveClipMappings = defaultSettings.msHeadMoveClipMappings;
        }
      }
      if (Node clipNode = node["left-foot-ik-chain"]) {
        try {
          for (size_t i = 0; i < clipNode.size(); ++i) {
            int entry = clipNode[i].as<int>();
            rhs.msFootIKChainNodes.at(0).emplace_back(entry);
          }
          rhs.msFootIKChainPair.at(0).first = rhs.msFootIKChainNodes.at(0).at(0);
          rhs.msFootIKChainPair.at(0).second = rhs.msFootIKChainNodes.at(0).at(rhs.msFootIKChainNodes.at(0).size() - 1);
        } catch (...) {
          Logger::log(1, "%s warning: could not parse left foot ik chain of model '%s', ignoring\n", __FUNCTION__, rhs.msModelFilename.c_str());
          rhs.msFootIKChainNodes.at(0).clear();
        }
      }
      if (Node clipNode = node["right-foot-ik-chain"]) {
        try {
          for (size_t i = 0; i < clipNode.size(); ++i) {
            int entry = clipNode[i].as<int>();
            rhs.msFootIKChainNodes.at(1).emplace_back(entry);
          }
          rhs.msFootIKChainPair.at(1).first = rhs.msFootIKChainNodes.at(1).at(0);
          rhs.msFootIKChainPair.at(1).second = rhs.msFootIKChainNodes.at(1).at(rhs.msFootIKChainNodes.at(1).size() - 1);
        } catch (...) {
          Logger::log(1, "%s warning: could not parse right foot ik chain of model '%s', ignoring\n", __FUNCTION__, rhs.msModelFilename.c_str());
          rhs.msFootIKChainNodes.at(1).clear();
        }
      }
      if (node["is-nav-target"]) {
        try {
          rhs.msUseAsNavigationTarget = node["is-nav-target"].as<bool>();
        } catch (...) {
          Logger::log(1, "%s warning: could not parse nav target status of model '%s', disabling\n", __FUNCTION__, rhs.msModelFilename.c_str());
          rhs.msUseAsNavigationTarget = false;
        }
      }
      return true;
    }
  };

  /* read and write Behavior data */
  template<>
  struct convert<ExtendedBehaviorData> {
    static Node encode(const ExtendedBehaviorData& rhs) {
      Node node;
      node["node-tree-name"] = rhs.bdName;
      node["editor-settings"] = rhs.bdEditorSettings;
      Node links = node["links"];
      /* TODO: node creation for nodes */
      for (const auto& link : rhs.bdGraphLinks) {
        links[link.first] = link.second;
      }
      return node;
    }

    static bool decode(const Node& node, ExtendedBehaviorData& rhs) {
      rhs.bdName = node["node-tree-name"].as<std::string>();
      rhs.bdEditorSettings = node["editor-settings"].as<std::string>();
      if (Node nodesNode = node["nodes"]) {
        for (size_t i = 0; i < nodesNode.size(); ++i) {
          PerNodeImportData nodeData;
          nodeData.nodeType = nodesNode[i]["node-type"].as<graphNodeType>();
          nodeData.nodeId = nodesNode[i]["node-id"].as<int>();

          if (Node nodeDataNode = nodesNode[i]["node-data"]) {
            std::vector<std::map<std::string, std::string>> entry = nodeDataNode.as<std::vector<std::map<std::string, std::string>>>();
            if (!entry.empty()) {
              for (const auto& mapEntry : entry) {
                nodeData.nodeProperties.insert(mapEntry.begin(), mapEntry.end());
              }
            }
          }
          rhs.nodeImportData.emplace_back(nodeData);
        }
      }
      if (Node linkNode = node["links"]) {
        for (size_t i = 0; i < linkNode.size(); ++i) {
          std::map<int, std::pair<int, int>> entry = linkNode[i].as<std::map<int, std::pair<int, int>>>();
          rhs.bdGraphLinks.insert(entry.begin(), entry.end());
        }
      }
      return true;
    }
  };


  /* read and write LevelSettings */
  template<>
  struct convert<LevelSettings> {
    static Node encode(const LevelSettings& rhs) {
      Node node;
      node["level-file"] = rhs.lsLevelFilenamePath;
      node["level-name"] = rhs.lsLevelFilename;
      node["position"] = rhs.lsWorldPosition;
      node["rotation"] = rhs.lsWorldRotation;
      node["scale"] = rhs.lsWorldRotation;
      node["swap-axes"] = rhs.lsSwapYZAxis;
      if (!rhs.lsAudioSurfaces.empty()) node["audio-surfaces"] = rhs.lsAudioSurfaces;
      return node;
    }

    static bool decode(const Node& node, LevelSettings& rhs) {
      LevelSettings defaultSettings{};
      rhs.lsAudioSurfaces = node["audio-surfaces"].as<AudioSurfaceMap>(AudioSurfaceMap{});
      rhs.lsLevelFilenamePath = node["level-file"].as<std::string>();
      rhs.lsLevelFilename = node["level-name"].as<std::string>();
      try {
        rhs.lsWorldPosition = node["position"].as<glm::vec3>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse position of level '%s', init with a default value\n", __FUNCTION__, rhs.lsLevelFilename.c_str());
        rhs.lsWorldPosition = defaultSettings.lsWorldPosition;
      }
      try {
        rhs.lsWorldRotation = node["rotation"].as<glm::vec3>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse rotation of level '%s', init with a default value\n", __FUNCTION__, rhs.lsLevelFilename.c_str());
        rhs.lsWorldRotation = defaultSettings.lsWorldRotation;
      }
      try {
        rhs.lsScale = node["scale"].as<float>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parses caling of level '%s', init with a default value\n", __FUNCTION__, rhs.lsLevelFilename.c_str());
        rhs.lsScale = defaultSettings.lsScale;
      }
      try {
        rhs.lsSwapYZAxis = node["swap-axes"].as<bool>();
      } catch (...) {
        Logger::log(1, "%s warning: could not parse Y-Z axis swappin of level '%s', init with a default value\n", __FUNCTION__, rhs.lsLevelFilename.c_str());
        rhs.lsSwapYZAxis = defaultSettings.lsSwapYZAxis;
      }
      return true;
    }
  };
}
