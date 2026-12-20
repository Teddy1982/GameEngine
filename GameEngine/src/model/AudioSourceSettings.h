#pragma once

#include <map>
#include <string>
#include <vector>

#include <glm/glm.hpp>

struct AudioMixSettings {
  int musicVolume = 64;
  int soundVolume = 24;
  int dialogVolume = 128;
  std::string selectedMusicTrack;

  bool operator==(const AudioMixSettings&) const = default;
};

struct SoundAsset {
  std::vector<std::string> files; // One variant is selected for each new playback instance.
};
using SoundAssetMap = std::map<std::string, SoundAsset>;

struct AudioSurface {
  std::string footstepAsset; // Optional asset replacing the source file for footstep events.
  glm::vec3 transmission{0.32f, 0.12f, 0.035f}; // Low, mid, high band gains.
  glm::vec3 color{0.3f, 0.8f, 1.0f};
};
using AudioSurfaceMap = std::map<std::string, AudioSurface>;

struct AudioAnimationMarker {
  int clip = 0;
  float phase = 0.5f;
  std::string event;
};

enum class AudioSourceType { sound3D, dialog3D, dialog2D, music2D };

struct AudioSourceSettings {
  std::string file; // UTF-8 path, relative to the engine working directory or absolute.
  std::string asset; // Scene asset ID. The direct file is the fallback.
  std::string event; // One-shot binding; state loop takes precedence when present.
  std::string stateLoop; // Active while this activity is current (e.g. "walk").
  AudioSourceType type = AudioSourceType::sound3D;
  float volume = 1.0f;
  bool loop = false;
  bool playOnStart = false;
  float minDistance = 1.0f;
  float maxDistance = 50.0f;
  float doppler = 1.0f;
  bool occlusion = true;
  glm::vec3 offset{0.0f}; // World-axis offset from the instance origin, in meters.

  bool isSpatial() const { return type == AudioSourceType::sound3D || type == AudioSourceType::dialog3D; }
};

using AudioSourceSettingsMap = std::map<std::string, AudioSourceSettings>;
