#pragma once

#include <filesystem>
#include <functional>
#include <span>
#include "../scripting/ScriptTypes.h"
#include <memory>
#include <string_view>
#include "../model/AudioSourceSettings.h"
#include <string>
#include <vector>

class AssimpInstance;
class Camera;
class PhysXWorld;

// Main/game thread only. The audio device pulls from miniaudio's graph on its own thread.
class AudioManager {
public:
  enum class SourceState { stopped, queued, playing, loadFailed, paused };

  AudioManager();
  ~AudioManager();
  bool init(bool noDevice = false);
  bool renderOffline(std::span<float> stereoSamples); // Only with noDevice.
  bool isInitialized() const;
  void cleanup();

  void updateScene(const std::vector<std::shared_ptr<AssimpInstance>>& instances, Camera& camera,
                   const PhysXWorld& physics, float deltaTime, bool playing);
  using SurfaceLookup = std::function<const AudioSurface*(int)>;
  void setSoundAssets(const SoundAssetMap& assets);
  void setSurfaceLookup(SurfaceLookup lookup);
  // Dispatch a custom event, including manually triggered animation events.
  bool emitEvent(const std::shared_ptr<AssimpInstance>& instance, std::string_view event);
  bool hasFootstepBinding(const AssimpInstance& instance) const;
  void clearScene();
  void clearSceneVoices();
  // Replace the immutable scene overlay and discard outgoing voices except named voices on retained,
  // eligible active owners. Temporary one-shots remain scene-local. Call before incoming startup.
  void replacePlaySceneAudio(std::shared_ptr<const SoundAssetMap> assets,
                             std::span<const AssimpInstance* const> retained = {});
  static bool supportsPersistentSources(const AudioSourceSettingsMap& sources);
  void beginPlay(const std::filesystem::path& project);
  bool queueOneShot(const std::shared_ptr<AssimpInstance>& owner, std::string_view reference,
                    std::optional<glm::vec3> position, scripting::ScriptAudioBus bus);
  std::size_t temporaryVoiceCount() const;
  bool applyScriptAudio(const std::shared_ptr<AssimpInstance>& owner, const scripting::detail::AudioCommand& command);
  std::optional<float> sourceVolume(const AssimpInstance& owner, std::string_view name) const;
  std::optional<float> scriptBusVolume(scripting::ScriptAudioBus bus) const;
  // Queues a named source (restarts if playing). Check getSourceState() after the next update.
  bool playSource(const std::shared_ptr<AssimpInstance>& instance, const std::string& name);
  void stopSource(const AssimpInstance& instance, const std::string& name);
  SourceState getSourceState(const AssimpInstance& instance, std::string_view name) const;
  // Runtime gain override (linear 0..2), before distance/occlusion and bus gain.
  bool setSourceVolume(const std::shared_ptr<AssimpInstance>& instance, const std::string& name, float gain);
  void resetSourceVolume(const AssimpInstance& instance, const std::string& name);

  bool loadMusicFromFolder(std::string folderName, std::string extension);
  bool loadMusicTitle(std::string fileName);
  std::vector<std::string> getPlayList() const;
  void shuffleMusicTitles();
  void clearAllMusic();
  void setMusicVolume(int volume);
  int getMusicVolume() const;
  void setSoundVolume(int volume);
  int getSoundVolume() const;
  void setDialogVolume(int volume);
  int getDialogVolume() const;
  void playRandomMusic();
  void playTitle(std::string title);
  void playNextTitle();
  void playPrevTitle();
  void pauseMusic(bool pauseOrResume);
  void stopMusic();
  std::string getCurrentTitle() const;
  bool isMusicPaused() const;
  bool isMusicPlaying() const;
  void updateMusic();

  bool loadWalkFootsteps(std::string fileName);
  void playWalkFootsteps(bool looping = true);
  bool loadRunFootsteps(std::string fileName);
  void playRunFootsteps(bool looping = true);
  void stopFootsteps();

private:
  void updateEvents(const std::vector<std::shared_ptr<AssimpInstance>>& instances, const PhysXWorld& physics,
                    float deltaTime, const SurfaceLookup& surfaceAt);
  struct State;
  std::unique_ptr<State> mState;
  int mMusicVolume = 64;
  int mSoundVolume = 24;
  int mDialogVolume = 128;
  void refreshBus(std::size_t index);
  void doPlayMusic(int step);
  void playFootsteps(bool run, bool looping);
};
