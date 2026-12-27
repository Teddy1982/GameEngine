#pragma once

#include <optional>
#include <utility>

#include "ScriptApi.h"

namespace scripting {

class ScriptRuntime;

/// Valid only within the current callback, on the engine/game thread.
/// Domain views may be copied, but become inert once this context expires.
class ScriptContext {
public:
  ScriptContext(const ScriptContext&) = delete;
  ScriptContext& operator=(const ScriptContext&) = delete;

  TransformApi Transform() const { return TransformApi(Scope()); }
  GameObjectApi GameObject() const { return GameObjectApi(Scope()); }
  SceneApi Scene() const { return SceneApi(Scope()); }
  InputApi Input() const { return InputApi(Scope()); }
  PhysicsApi Physics() const { return PhysicsApi(Scope()); }
  AudioApi Audio() const { return AudioApi(Scope()); }
  AnimationApi Animation() const { return AnimationApi(Scope()); }
  UIApi UI() const { return UIApi(Scope()); }
  NavigationApi Navigation() const { return NavigationApi(Scope()); }
  EventsApi Events() const { return EventsApi(Scope()); }
  TimerApi Timer() const { return TimerApi(Scope()); }
  TimeApi Time() const { return TimeApi(Scope()); }
  CameraApi Camera() const { return CameraApi(Scope()); }
  SaveDataApi SaveData() const { return SaveDataApi(Scope()); }
  RenderingApi Rendering() const { return RenderingApi(Scope()); }
  DebugApi Debug() const { return DebugApi(Scope()); }

  // Source-compatible spellings for existing scripts. All behavior lives in the modules.
  glm::vec3 GetActorLocation() const { return Transform().GetPosition(); }
  glm::vec3 GetActorRotation() const { return Transform().GetRotation(); }
  float GetActorScale() const { return Transform().GetScale(); }
  bool SetActorLocation(glm::vec3 v) { return Transform().SetPosition(v); }
  bool SetActorRotation(glm::vec3 v) { return Transform().SetRotation(v); }
  bool SetActorScale(float v) { return Transform().SetScale(v); }
  bool Translate(glm::vec3 v) { return Transform().Translate(v); }
  bool Rotate(glm::vec3 v) { return Transform().Rotate(v); }
  GameObjectId Self() const { return GameObject().Self(); }
  GameObjectId FindGameObject(std::string_view name) const { return GameObject().FindGameObject(name); }
  bool Exists(GameObjectId id) const { return GameObject().Exists(id); }
  bool Destroy(GameObjectId id) { return GameObject().Destroy(id); }
  template<class T> std::optional<T> GetVariable(GameObjectId id, std::string_view name) const {
    return GameObject().GetVariable<T>(id, name);
  }
  template<class T> bool SetVariable(GameObjectId id, std::string_view name, T v) {
    return GameObject().SetVariable<T>(id, name, std::move(v));
  }
  GameObjectId Spawn(std::string_view model, glm::vec3 p = glm::vec3(0)) { return Scene().Spawn(model, p); }
  GameObjectId Instantiate(std::string_view prefab) { return Scene().Instantiate(prefab); }
  GameObjectId Instantiate(std::string_view prefab, glm::vec3 position) { return Scene().Instantiate(prefab, position); }
  GameObjectId Instantiate(std::string_view prefab, glm::vec3 position, glm::vec3 rotation, GameObjectId parent = {}) {
    return Scene().Instantiate(prefab, position, rotation, parent);
  }
  bool IsKeyDown(int key) const { return Input().IsKeyDown(key); }
  bool IsKeyPressed(int key) const { return Input().IsKeyPressed(key); }
  bool IsKeyReleased(int key) const { return Input().IsKeyReleased(key); }
  glm::vec2 GetMousePosition() const { return Input().GetMousePosition(); }
  glm::vec2 GetMouseDelta() const { return Input().GetMouseDelta(); }
  std::optional<ScriptRayHit> Raycast(glm::vec3 from, glm::vec3 direction, float distance) const {
    return Physics().Raycast(from, direction, distance);
  }
  std::optional<glm::vec3> GetVelocity() const { return Physics().GetVelocity(); }
  bool SetVelocity(glm::vec3 v) { return Physics().SetVelocity(v); }
  bool AddForce(glm::vec3 v) { return Physics().AddForce(v); }
  bool PlaySound(std::string_view source) { return Audio().Play(source); }
  bool StopSound(std::string_view source) { return Audio().Stop(source); }
  bool SetSoundVolume(std::string_view source, float v) { return Audio().SetVolume(source, v); }
  bool EmitAudioEvent(std::string_view event) { return Audio().Emit(event); }
  ScriptAnimationState GetAnimationState() const { return Animation().GetState(); }
  bool SetAnimationSpeed(float v) { return Animation().SetSpeed(v); }
  bool SetAnimationPaused(bool paused) { return Animation().SetPaused(paused); }
  bool PlayAnimation(unsigned clip, bool loop = true) { return Animation().Play(clip, loop); }
  bool PlayAnimation(std::string_view clip, bool loop = true) { return Animation().Play(clip, loop); }
  bool StopAnimation() { return Animation().Stop(); }
  void Log(std::string_view message) const { Debug().Log(message); }

  // Variables belong to the GameObject and are shared by all its components.
  template<class T>
  std::optional<T> GetVariable(std::string_view name) const { return detail::GetScriptValue<T>(mVariables, name); }

  template<class T>
  bool SetVariable(std::string_view name, T value) {
    return detail::SetScriptValue<T>(mVariables, name, std::move(value));
  }

  // Properties are declared by the C++ class and resolved per component.
  template<class T>
  std::optional<T> GetProperty(std::string_view name) const { return detail::GetScriptValue<T>(mProperties, name); }

  template<class T>
  bool SetProperty(std::string_view name, T value) {
    const auto meta = mMetadata.find(name);
    ScriptValue candidate(std::in_place_type<T>, std::move(value));
    if (!PropertyValueAllowed(candidate, meta == mMetadata.end() ? nullptr : &meta->second)) return false;
    return detail::SetScriptValue<T>(mProperties, name, std::get<T>(std::move(candidate)));
  }

private:
  friend class ScriptRuntime;
  ScriptContext(void* actor, const detail::ScriptHost& host, ScriptVariables& variables,
                ScriptVariables& properties, const ScriptPropertyMetadataMap& metadata, const std::string& classId, void* component)
      : mCallback{actor, host, classId, component}, mVariables(variables), mProperties(properties), mMetadata(metadata) {}

  const std::shared_ptr<const detail::CallbackScope>& Scope() const {
    if (!mScope) mScope = std::make_shared<const detail::CallbackScope>(mCallback);
    return mScope;
  }

  const detail::CallbackScope mCallback;
  mutable std::shared_ptr<const detail::CallbackScope> mScope;
  ScriptVariables& mVariables;
  ScriptVariables& mProperties;
  const ScriptPropertyMetadataMap& mMetadata;
};

class ScriptComponent {
public:
  virtual ~ScriptComponent() = default;
  virtual void BeginPlay(ScriptContext&) {}
  virtual void Tick(ScriptContext&, float /*deltaSeconds*/) {}
  virtual void FixedTick(ScriptContext&, float /*deltaSeconds*/) {}
  virtual void EndPlay(ScriptContext&) {}
  virtual void Contact(ScriptContext&, const ScriptContact&) {}
  virtual void Event(ScriptContext&, const ScriptEvent&) {}
  /// Rich contact stream, separate from legacy Contact(). Only invoked after PhysX fetch.
  virtual void Collision(ScriptContext&, ScriptContactPhase, const ScriptCollision&) {}
  virtual void Trigger(ScriptContext&, ScriptContactPhase, const ScriptTrigger&) {}
  virtual void TimerExpired(ScriptContext&, std::string_view) {}
  virtual void PausedTick(ScriptContext&, float /*unscaledDelta*/) {}
  virtual void AnimationEvent(ScriptContext&, const ScriptAnimationEvent&) {}
  /// Called once, on first eligible activation, before Enable and BeginPlay.
  virtual void Awake(ScriptContext&) {}
  virtual void Enable(ScriptContext&) {}
  virtual void Disable(ScriptContext&) {}
  /// Runs after deferred gameplay notifications, immediately before render snapshots.
  virtual void LateTick(ScriptContext&, float /*scaledDelta*/) {}
};

} // namespace scripting
