#include "ScriptInstanceActor.h"

#include "../model/AssimpInstance.h"
#include "../model/PhysXWorld.h"
#include "../tools/AudioManager.h"

namespace scripting {
namespace {

class ScriptInstanceActor final : public ScriptActor {
public:
  ScriptInstanceActor(std::shared_ptr<AssimpInstance> instance, AudioManager* audio, PhysXWorld* physics)
    : mInstance(std::move(instance)), mAudio(audio), mPhysics(physics) {}

  glm::vec3 GetLocation() const override { return mInstance->getWorldPosition(); }
  glm::vec3 GetRotation() const override { return mInstance->getRotation(); }

  bool SetLocation(glm::vec3 location) override {
    if (IsDynamic()) return false;
    mInstance->setWorldPosition(location);
    return true;
  }

  bool SetRotation(glm::vec3 rotation) override {
    if (IsDynamic()) return false;
    mInstance->setRotation(rotation);
    return true;
  }

  bool EmitAudioEvent(std::string_view event) override {
    return !mInstance->scriptInactive && mAudio && mAudio->emitEvent(mInstance, event);
  }

  float GetScale() const override { return mInstance->getScale(); }
  bool SetScale(float scale) override {
    if (IsDynamic() || !std::isfinite(scale) || scale <= 0) return false;
    mInstance->setScale(scale); return true;
  }
  std::optional<glm::vec3> GetVelocity() override { return mPhysics ? mPhysics->getScriptVelocity(*mInstance) : std::nullopt; }
  bool SetVelocity(glm::vec3 value) override { return mPhysics && mPhysics->setScriptVelocity(*mInstance, value); }
  bool AddForce(glm::vec3 value) override { return mPhysics && mPhysics->addScriptForce(*mInstance, value); }
  std::optional<ScriptBodyState> BodyState() const override { return mPhysics ? mPhysics->getScriptBodyState(*mInstance) : std::nullopt; }
  bool ApplyBodyCommand(const detail::BodyCommand& command) override { return mPhysics && mPhysics->applyScriptBodyCommand(*mInstance, command); }
  bool IsCollisionEnabled() const override { return mPhysics && mPhysics->isScriptCollisionEnabled(*mInstance); }
  bool IsGrounded(float slope) const override { return mPhysics && mPhysics->isScriptGrounded(*mInstance, slope); }
  bool SupportsNavigation() const override { return mPhysics && mPhysics->supportsScriptNavigation(*mInstance); }
  navigation::FollowerSettings NavigationDefaults() const override { return mInstance->getScriptNavigationSettings(); }
  void SetNavigationOwnership(bool owned) noexcept override {
    if (mPhysics) mPhysics->setScriptNavigationOwnership(*mInstance, owned);
  }
  bool SupportsNavigationTurning() const override { return mPhysics && mPhysics->supportsScriptNavigationTurning(*mInstance); }
  std::optional<float> NavigationObstacleDistance(glm::vec3 to) const override {
    return mPhysics ? mPhysics->scriptNavigationObstacleDistance(*mInstance, to) : std::nullopt;
  }
  bool NavigationSegmentClear(glm::vec3 from, glm::vec3 to, bool turning) const override {
    return mPhysics && mPhysics->isScriptNavigationSegmentClear(*mInstance, from, to, turning);
  }
  bool TryMoveNavigation(glm::vec3 position, std::optional<float> yaw) override {
    return mPhysics && mPhysics->tryMoveScriptNavigation(*mInstance, position, yaw);
  }
  bool PlaySound(std::string_view name) override { return !mInstance->scriptInactive && mAudio && mAudio->playSource(mInstance, std::string(name)); }
  bool StopSound(std::string_view name) override {
    if (!mAudio || !mInstance->getAudioSources().contains(std::string(name))) return false;
    mAudio->stopSource(*mInstance, std::string(name)); return true;
  }
  bool SetSoundVolume(std::string_view name, float gain) override { return !mInstance->scriptInactive && mAudio && mAudio->setSourceVolume(mInstance, std::string(name), gain); }
  bool ApplyAudioCommand(const detail::AudioCommand& command) override { return mAudio && mAudio->applyScriptAudio(mInstance, command); }
  ScriptSoundState SoundState(std::string_view name) const override {
    if (!mAudio) return ScriptSoundState::Stopped;
    switch (mAudio->getSourceState(*mInstance, name)) {
      case AudioManager::SourceState::queued: return ScriptSoundState::Queued;
      case AudioManager::SourceState::playing: return ScriptSoundState::Playing;
      case AudioManager::SourceState::paused: return ScriptSoundState::Paused;
      case AudioManager::SourceState::loadFailed: return ScriptSoundState::LoadFailed;
      default: return ScriptSoundState::Stopped;
    }
  }
  std::optional<float> SoundVolume(std::string_view name) const override { return mAudio ? mAudio->sourceVolume(*mInstance, name) : std::nullopt; }
  std::optional<float> AudioBusVolume(ScriptAudioBus bus) const override { return mAudio ? mAudio->scriptBusVolume(bus) : std::nullopt; }
  bool PlayAudioOneShot(std::string_view path, std::optional<glm::vec3> position, ScriptAudioBus bus) override {
    return mAudio && mAudio->queueOneShot(mInstance, path, position, bus);
  }
  ScriptAnimationState GetAnimationState() override { return mInstance->getScriptAnimationState(); }
  bool SetAnimationSpeed(float speed) override {
    if (!mInstance->getModel()->hasAnimations() || speed > 100) return false;
    mInstance->setScriptAnimationSpeed(speed); return true;
  }
  bool SetAnimationPaused(bool paused) override {
    if (!mInstance->getModel()->hasAnimations()) return false;
    mInstance->setScriptAnimationPaused(paused); return true;
  }
  bool PlayAnimation(unsigned clip, bool loop) override { return mInstance->playScriptAnimation(clip, loop); }
  bool PlayNamedAnimation(std::string_view name, bool loop, float transition) override {
    return mInstance->playNamedScriptAnimation(name, loop, transition);
  }
  std::optional<ScriptAnimationInfo> AnimationInfo() const override { return mInstance->animationInfo(); }
  std::optional<float> AnimationDuration(std::string_view name) const override { return mInstance->animationDuration(name); }
  bool SeekAnimation(float seconds) override { return mInstance->seekScriptAnimation(seconds); }
  std::optional<ScriptBonePose> BonePose(std::string_view name) const override { return mInstance->getScriptBonePose(name); }
  void RestoreAnimation() override { mInstance->resetScriptAnimation(); mInstance->scriptOwnsVelocity = false; }

  void ApplyLayer(unsigned layer) override { mInstance->scriptLayer = layer; }
  void RestoreLayer() override { mInstance->scriptLayer.reset(); }
  bool IsModelVisible() const override { return mInstance->getModel() && mInstance->scriptModelVisible; }
  bool SetModelVisible(bool visible) override {
    if (!mInstance->getModel()) return false;
    mInstance->scriptModelVisible = visible;
    return true;
  }
  std::optional<glm::vec3> MaterialColor() const override {
    if (!mInstance->getModel()) return {};
    return mInstance->scriptMaterialColor;
  }
  bool SetMaterialColor(glm::vec3 tint) override {
    if (!mInstance->getModel()) return false;
    mInstance->scriptMaterialColor = tint;
    return true;
  }
  void RestoreModelAppearance() noexcept override {
    mInstance->scriptModelVisible = true;
    mInstance->scriptMaterialColor = glm::vec3(1.0f);
  }

  bool SupportsScenePersistence() const override {
    const auto model = mInstance->getModel();
    if (!model || !AudioManager::supportsPersistentSources(mInstance->getAudioSources())) return false;
    const auto settings = mInstance->getInstanceSettings();
    return settings.isNodeTreeName.empty() && !mInstance->isNavigationEnabled() && settings.isPathTargetInstance < 0;
  }

  bool SupportsHierarchy() const override {
    // Rebuilding a scaled/reactivated actor restores its authored body type.
    // A runtime kinematic override must not leave a dynamic body in the graph.
    return !IsDynamic() && mInstance->getModel()->getPhysXSettings().simulationBodyType() != PhysicsBodyType::dynamicBody;
  }
  void SetHierarchyChild(bool child) noexcept override { mInstance->scriptParented = child; }
  void SetHierarchyPose(const ScriptObjectTransform& pose) noexcept override { mInstance->setHierarchyWorldPose(pose); }

private:
  bool IsDynamic() const {
    if (const auto state = BodyState()) return !state->kinematic;
    return mInstance->getModel()->getPhysXSettings().simulationBodyType() == PhysicsBodyType::dynamicBody;
  }

  std::shared_ptr<AssimpInstance> mInstance;
  AudioManager* mAudio;
  PhysXWorld* mPhysics;
};

} // namespace

void DispatchScriptPhysicsContacts(PhysXWorld& physics, ScriptRuntime& runtime) {
  for (const auto& event : physics.takeScriptContacts()) {
    // Do not keep either object alive across a gameplay callback. Each identity
    // is resolved against the current Play generation immediately before dispatch.
    const auto first = runtime.FindOwner(event.first.lock().get());
    const auto second = runtime.FindOwner(event.second.lock().get());
    runtime.DispatchPhysicsContact(first, second, event.firstIsLevel, event.secondIsLevel,
                                  event.phase, event.trigger, event.collision);
  }
}

ScriptBinding BindScriptInstance(const std::shared_ptr<AssimpInstance>& instance, AudioManager* audio, PhysXWorld* physics,
                                 std::string name) {
  if (name.empty()) name = instance->getModel()->getModelFileName();
  return {instance.get(), std::make_unique<ScriptInstanceActor>(instance, audio, physics), instance->getScriptSettings(), std::move(name), instance->getInstanceSettings().isGameplay, {}, instance->getSceneObjectId()};
}

std::vector<ScriptBinding> BuildScriptBindings(const std::vector<std::shared_ptr<AssimpInstance>>& instances,
                                               AudioManager* audio, PhysXWorld* physics) {
  std::vector<ScriptBinding> bindings;
  for (std::size_t index = 1; index < instances.size(); ++index) {
    const auto& instance = instances[index];
    if (instance && instance->getModel()) bindings.push_back(BindScriptInstance(instance, audio, physics));
  }
  return bindings;
}

} // namespace scripting
