#pragma once

#include <memory>
#include <thread>
#include <utility>
#include <glm/gtc/quaternion.hpp>

#include "ScriptTypes.h"

namespace scripting {
class ScriptContext;

namespace detail {
// Header-only API: project DLLs do not link against the renderer or engine executable.
struct ScriptHost {
  glm::vec3 (*getLocation)(void*);
  glm::vec3 (*getRotation)(void*);
  bool (*setLocation)(void*, glm::vec3);
  bool (*setRotation)(void*, glm::vec3);
  bool (*emitAudio)(void*, std::string_view);
  void (*log)(const char*, detail::DebugSeverity, std::string_view);
  float (*getScale)(void*);
  bool (*setScale)(void*, float);
  GameObjectId (*self)(void*);
  std::vector<GameObjectId> (*find)(void*, std::string_view, bool firstOnly);
  std::optional<std::string> (*objectName)(void*, GameObjectId);
  bool (*rename)(void*, GameObjectId, std::string_view);
  std::optional<ScriptObjectTransform> (*objectTransform)(void*, GameObjectId);
  bool (*objectPosition)(void*, GameObjectId, glm::vec3);
  bool (*objectRotation)(void*, GameObjectId, glm::vec3);
  bool (*objectScale)(void*, GameObjectId, float);
  std::vector<GameObjectId> (*findTag)(void*, std::string_view);
  std::optional<std::string> (*getTag)(void*, GameObjectId);
  bool (*setTag)(void*, GameObjectId, std::string_view);
  std::optional<unsigned> (*getLayer)(void*, GameObjectId);
  bool (*setLayer)(void*, GameObjectId, unsigned);
  bool (*isActive)(void*, GameObjectId);
  bool (*setActive)(void*, GameObjectId, bool);
  std::optional<bool> (*componentEnabled)(void*, GameObjectId, std::string_view);
  bool (*enableComponent)(void*, GameObjectId, std::string_view, bool);
  GameObjectId (*clone)(void*, GameObjectId);
  bool (*exists)(void*, GameObjectId);
  ScriptVariables* (*variables)(void*, GameObjectId); // internal; public API only returns copies
  const ScriptInputState& (*input)(void*);
  GameObjectId (*spawn)(void*, std::string_view, glm::vec3);
  bool (*destroy)(void*, GameObjectId, float);
  std::optional<ScriptRayHit> (*raycast)(void*, glm::vec3, glm::vec3, float);
  std::optional<ScriptRayHit> (*layerRaycast)(void*, glm::vec3, glm::vec3, float, LayerMask);
  std::optional<glm::vec3> (*velocity)(void*);
  bool (*setVelocity)(void*, glm::vec3);
  bool (*addForce)(void*, glm::vec3);
  bool (*playAudio)(void*, std::string_view);
  bool (*stopAudio)(void*, std::string_view);
  bool (*audioGain)(void*, std::string_view, float);
  ScriptAnimationState (*animation)(void*);
  bool (*animationSpeed)(void*, float);
  bool (*animationPause)(void*, bool);
  bool (*playAnimation)(void*, unsigned, bool);
  bool (*event)(void*, GameObjectId, std::string_view tag, std::string_view name, std::optional<ScriptValue>);
  bool (*subscribe)(void*, void*, std::string_view, bool);
  GameObjectId (*parent)(void*, GameObjectId);
  std::vector<GameObjectId> (*children)(void*, GameObjectId);
  bool (*setParent)(void*, GameObjectId, GameObjectId);
  ScriptObjectTransform (*localTransform)(void*);
  bool (*localPosition)(void*, glm::vec3);
  bool (*localRotation)(void*, glm::vec3);
  bool (*localScale)(void*, float);
  GameObjectId (*instantiate)(void*, std::string_view, std::optional<glm::vec3>, std::optional<glm::vec3>, GameObjectId);
  std::optional<ScriptBodyState> (*bodyState)(void*);
  bool (*bodyCommand)(void*, const BodyCommand&);
  bool (*grounded)(void*, float);
  bool (*collisionEnabled)(void*);
  std::vector<ScriptPhysicsHit> (*physicsQuery)(void*, const PhysicsQuery&, const ScriptPhysicsFilter&);
  bool (*timerCommand)(void*, void*, TimerOp, std::string_view, float, bool);
  std::optional<float> (*timerQuery)(void*, TimerQuery, std::string_view);
  ScriptTimeState (*time)(void*);
  bool (*clockCommand)(void*, ClockOp, float);
  CameraId (*activeCamera)(void*);
  CameraId (*findCamera)(void*, std::string_view);
  std::optional<ScriptCameraState> (*cameraState)(void*);
  bool (*cameraCommand)(void*, const CameraCommand&);
  std::optional<glm::vec2> (*worldToScreen)(void*, glm::vec3);
  std::optional<ScriptScreenRay> (*screenToWorldRay)(void*, glm::vec2);
  bool (*saveSet)(void*, std::string_view, ScriptSaveValue);
  std::optional<ScriptSaveValue> (*saveGet)(void*, std::string_view);
  bool (*saveCommand)(void*, SaveOp, std::string_view);
  std::vector<std::string> (*saveSlots)(void*);
  bool (*audioCommand)(void*, const AudioCommand&);
  ScriptSoundState (*soundState)(void*, std::string_view);
  std::optional<float> (*soundVolume)(void*, std::string_view);
  std::optional<float> (*audioBusVolume)(void*, ScriptAudioBus);
  bool (*audioOneShot)(void*, std::string_view, std::optional<glm::vec3>, ScriptAudioBus);
  std::optional<ScriptAnimationInfo> (*animationInfo)(void*);
  std::optional<float> (*animationDuration)(void*, std::string_view);
  bool (*playNamedAnimation)(void*, std::string_view, bool, float);
  bool (*animationSeek)(void*, float);
  std::optional<ScriptBonePose> (*bonePose)(void*, std::string_view);
  bool (*loadScene)(void*, std::string_view); // Empty name means reload.
  std::string (*currentScene)(void*);
  ScriptSceneLoadState (*sceneLoadState)(void*);
  bool (*drawDebug)(void*, const DebugPrimitive&, const ScriptDebugStyle&);
  bool (*drawDebugText)(void*, glm::vec3, std::string_view, const ScriptDebugStyle&);
  GameObjectId (*resolveObjectReference)(void*, std::string_view);
  GameObjectId (*spawnModelAsset)(void*, const ModelAssetReference&, glm::vec3);
  std::optional<ScriptEnvironmentOverrides> (*getEnvironmentOverrides)(void*);
  bool (*setEnvironmentOverrides)(void*, const ScriptEnvironmentOverrides&);
  bool (*isModelVisible)(void*, GameObjectId);
  bool (*setModelVisible)(void*, GameObjectId, bool);
  std::optional<glm::vec3> (*getMaterialColor)(void*, GameObjectId);
  bool (*setMaterialColor)(void*, GameObjectId, glm::vec3);
  UIId (*findUI)(void*, std::string_view, bool byId);
  std::optional<std::string> (*getUIText)(void*, UIId);
  bool (*setUI)(void*, UIId, const UICommand&);
  bool (*subscribeUI)(void*, void*, UIId, UIInterest, bool enabled);
  std::vector<glm::vec3> (*findNavigationPath)(void*, glm::vec3, glm::vec3, float);
  bool (*navigationCommand)(void*, void*, NavigationOp, glm::vec3, float);
  ScriptNavigationState (*navigationState)(void*);
  std::optional<glm::vec3> (*navigationDestination)(void*);
  std::vector<glm::vec3> (*navigationPath)(void*);
  std::optional<float> (*navigationRemaining)(void*);
  bool (*loadSceneAsync)(void*, std::string_view);
  float (*sceneLoadingProgress)(void*);
  bool (*setPersistent)(void*, GameObjectId, bool);
  std::optional<bool> (*getUIChecked)(void*, UIId);
  std::optional<float> (*getUISliderValue)(void*, UIId);
  std::optional<int> (*getUIDropdownOption)(void*, UIId);
  std::optional<float> (*getUIScrollY)(void*, UIId, bool limit);
};
} // namespace detail

namespace detail {
// This token is owned by ScriptContext. The API views only hold weak references;
// locking a retained view on a different thread never exposes the host data.
struct CallbackScope {
  void* actor;
  const ScriptHost& host;
  const std::string& classId;
  void* component;
};

class CallbackView {
protected:
  explicit CallbackView(const std::shared_ptr<const CallbackScope>& scope) : mScope(scope), mThread(std::this_thread::get_id()) {}
  template<class Function>
  auto Use(Function function) const {
    using Result = decltype(function(std::declval<const CallbackScope&>()));
    if (mThread == std::this_thread::get_id()) {
      if (const auto scope = mScope.lock()) return function(*scope);
    }
    if constexpr (!std::is_void_v<Result>) return Result{};
  }
private:
  std::weak_ptr<const CallbackScope> mScope;
  std::thread::id mThread;
};

template<class T>
std::optional<T> GetScriptValue(const ScriptVariables& values, std::string_view name) {
  const auto it = values.find(name);
  if (it != values.end()) if (const auto* value = std::get_if<T>(&it->second)) return *value;
  return {};
}

template<class T>
bool SetScriptValue(ScriptVariables& values, std::string_view name, T value) {
  const auto it = values.find(name);
  if (it == values.end()) return false;
  auto* existing = std::get_if<T>(&it->second);
  if (!existing) return false;
  ScriptValue candidate(std::in_place_type<T>, std::move(value));
  if (!IsValidValue(candidate)) return false;
  *existing = std::get<T>(std::move(candidate));
  return true;
}
} // namespace detail

/// Borrowed current-object transform. World axes, XYZ Euler degrees, Y up.
/// Invalid/expired views return zero vectors, zero scale or false.
class TransformApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  glm::vec3 GetPosition() const { return Use([](const auto& s) { return s.host.getLocation(s.actor); }); }
  glm::vec3 GetRotation() const { return Use([](const auto& s) { return s.host.getRotation(s.actor); }); }
  float GetScale() const { return Use([](const auto& s) { return s.host.getScale(s.actor); }); }
  /// Direct writes may be rejected for physics-owned objects.
  bool SetPosition(glm::vec3 v) const { return IsFinite(v) && Use([&](const auto& s) { return s.host.setLocation(s.actor, v); }); }
  bool SetRotation(glm::vec3 v) const { return IsFinite(v) && Use([&](const auto& s) { return s.host.setRotation(s.actor, v); }); }
  bool SetScale(float v) const { return std::isfinite(v) && v > 0 && Use([&](const auto& s) { return s.host.setScale(s.actor, v); }); }
  /// In parent space; for roots these are the world transform. Expired views return zeroes.
  glm::vec3 GetLocalPosition() const { return Use([](const auto& s) { return s.host.localTransform(s.actor).position; }); }
  glm::vec3 GetLocalRotation() const { return Use([](const auto& s) { return s.host.localTransform(s.actor).rotation; }); }
  float GetLocalScale() const { return Use([](const auto& s) { return s.host.localTransform(s.actor).scale; }); }
  bool SetLocalPosition(glm::vec3 v) const { return IsFinite(v) && Use([&](const auto& s) { return s.host.localPosition(s.actor, v); }); }
  bool SetLocalRotation(glm::vec3 v) const { return IsFinite(v) && Use([&](const auto& s) { return s.host.localRotation(s.actor, v); }); }
  bool SetLocalScale(float v) const { return std::isfinite(v) && v > 0 && Use([&](const auto& s) { return s.host.localScale(s.actor, v); }); }
  bool Translate(glm::vec3 worldDelta) const { return SetPosition(GetPosition() + worldDelta); }
  /// Adds Euler components; this is not composition with a local quaternion.
  bool Rotate(glm::vec3 eulerDelta) const { return SetRotation(GetRotation() + eulerDelta); }
  /// Gameplay basis: +Z forward, +X right, +Y up, independent of imported mesh axes.
  glm::vec3 GetForward() const { return TransformDirection({0, 0, 1}); }
  glm::vec3 GetRight() const { return TransformDirection({1, 0, 0}); }
  glm::vec3 GetUp() const { return TransformDirection({0, 1, 0}); }
  /// Rotation only; vector length is preserved.
  glm::vec3 TransformDirection(glm::vec3 v) const {
    return Use([&](const auto& s) { return Orientation(s) * v; });
  }
  glm::vec3 InverseTransformDirection(glm::vec3 v) const {
    return Use([&](const auto& s) { return glm::conjugate(Orientation(s)) * v; });
  }
  /// Uniform scale, then rotation and world translation (excluding mesh import transforms).
  glm::vec3 TransformPoint(glm::vec3 v) const {
    return Use([&](const auto& s) { return s.host.getLocation(s.actor) + Orientation(s) * (v * s.host.getScale(s.actor)); });
  }
  /// Returns empty for a singular or non-finite world transform.
  std::optional<glm::vec3> InverseTransformPoint(glm::vec3 v) const {
    return Use([&](const auto& s) -> std::optional<glm::vec3> {
      const auto scale = s.host.getScale(s.actor);
      if (!std::isfinite(scale) || scale == 0) return {};
      const auto result = glm::conjugate(Orientation(s)) * (v - s.host.getLocation(s.actor)) / scale;
      return IsFinite(result) ? std::optional(result) : std::nullopt;
    });
  }
  bool MoveForward(float d) const { return Translate(GetForward() * d); }
  bool MoveBackward(float d) const { return MoveForward(-d); }
  bool MoveRight(float d) const { return Translate(GetRight() * d); }
  bool MoveLeft(float d) const { return MoveRight(-d); }
  bool MoveUp(float d) const { return Translate(GetUp() * d); }
  bool MoveDown(float d) const { return MoveUp(-d); }
  /// Aligns +Z with the target. For a vertical target, +Z is used as the alternate up reference.
  bool LookAt(glm::vec3 position) const {
    const auto delta = position - GetPosition();
    const auto length = glm::length(delta);
    if (!std::isfinite(length) || length < 1e-6f) return false;
    const auto forward = delta / length;
    const auto up = std::abs(forward.y) > 0.999f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
    const auto right = glm::normalize(glm::cross(up, forward));
    const glm::mat3 basis(right, glm::cross(forward, right), forward);
    return SetRotation(detail::EulerDegrees(basis));
  }
  bool LookAt(GameObjectId id) const {
    const auto target = Use([&](const auto& s) { return s.host.objectTransform(s.actor, id); });
    return target && LookAt(target->position);
  }
private:
  static glm::quat Orientation(const detail::CallbackScope& state) {
    return glm::quat(glm::radians(state.host.getRotation(state.actor)));
  }
};

/// Generation-local object queries. Results are copied; no engine references escape.
class GameObjectApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  GameObjectId Self() const { return Use([](const auto& s) { return s.host.self(s.actor); }); }
  /// Name lookup is exact and returns handles in insertion order, including inactive objects.
  /// Resolve an authored scene reference to a live Play handle (including inactive objects).
  /// Returns an empty handle for unassigned, missing, destroyed or ambiguous targets.
  GameObjectId Resolve(const GameObjectReference& reference) const {
    if (detail::ObjectGuidForm(reference.objectId) != 1) return {};
    return Use([&](const auto& s) { return s.host.resolveObjectReference(s.actor, reference.objectId); });
  }
  GameObjectId FindGameObject(std::string_view name) const {
    const auto ids = Use([&](const auto& s) { return s.host.find(s.actor, name, true); });
    return ids.empty() ? GameObjectId{} : ids.front();
  }
  std::vector<GameObjectId> FindGameObjects(std::string_view name) const {
    return Use([&](const auto& s) { return s.host.find(s.actor, name, false); });
  }
  std::optional<std::string> GetGameObjectName(GameObjectId id) const {
    return Use([&](const auto& s) { return s.host.objectName(s.actor, id); });
  }
  /// Queues a Play-only name change. Names need not be unique.
  bool SetGameObjectName(GameObjectId id, std::string_view name) const {
    return !name.empty() && name.size() <= 256 && name.find('\0') == name.npos &&
        Use([&](const auto& s) { return s.host.rename(s.actor, id, name); });
  }
  std::optional<ScriptObjectTransform> GetTransform(GameObjectId id) const {
    return Use([&](const auto& s) { return s.host.objectTransform(s.actor, id); });
  }
  std::optional<glm::vec3> GetLocation(GameObjectId id) const {
    if (const auto t = GetTransform(id)) return t->position;
    return {};
  }
  std::optional<glm::vec3> GetRotation(GameObjectId id) const {
    if (const auto t = GetTransform(id)) return t->rotation;
    return {};
  }
  std::optional<float> GetScale(GameObjectId id) const {
    if (const auto t = GetTransform(id)) return t->scale;
    return {};
  }
  bool SetLocation(GameObjectId id, glm::vec3 v) const {
    return IsFinite(v) && Use([&](const auto& s) { return s.host.objectPosition(s.actor, id, v); });
  }
  bool SetRotation(GameObjectId id, glm::vec3 v) const {
    return IsFinite(v) && Use([&](const auto& s) { return s.host.objectRotation(s.actor, id, v); });
  }
  bool SetScale(GameObjectId id, float v) const {
    return std::isfinite(v) && v > 0 && Use([&](const auto& s) { return s.host.objectScale(s.actor, id, v); });
  }
  std::optional<float> GetDistanceTo(GameObjectId id) const {
    const auto from = GetLocation(Self()), to = GetLocation(id);
    if (!from || !to) return {};
    const auto d = glm::length(*to - *from);
    return std::isfinite(d) ? std::optional<float>(d) : std::nullopt;
  }
  /// Normalized world direction. Returns empty for missing or coincident objects.
  std::optional<glm::vec3> GetDirectionTo(GameObjectId id) const {
    const auto from = GetLocation(Self()), to = GetLocation(id);
    if (!from || !to) return {};
    const auto v = *to - *from;
    const auto length = glm::length(v);
    return std::isfinite(length) && length > 0 ? std::optional<glm::vec3>(v / length) : std::nullopt;
  }
  /// Nonempty exact tag; inactive objects are included, in insertion order.
  std::vector<GameObjectId> FindGameObjectsWithTag(std::string_view tag) const {
    if (tag.empty()) return {};
    return Use([&](const auto& s) { return s.host.findTag(s.actor, tag); });
  }
  GameObjectId FindGameObjectWithTag(std::string_view tag) const {
    const auto ids = FindGameObjectsWithTag(tag);
    return ids.empty() ? GameObjectId{} : ids.front();
  }
  std::optional<std::string> GetTag(GameObjectId id) const {
    return Use([&](const auto& s) { return s.host.getTag(s.actor, id); });
  }
  bool SetTag(GameObjectId id, std::string_view tag) const {
    return IsValidTag(tag) && Use([&](const auto& s) { return s.host.setTag(s.actor, id, tag); });
  }
  bool CompareTag(GameObjectId id, std::string_view tag) const { return GetTag(id) == tag; }
  std::optional<unsigned> GetLayer(GameObjectId id) const {
    return Use([&](const auto& s) { return s.host.getLayer(s.actor, id); });
  }
  /// Layer numbers are 0..31; the change is applied at the frame boundary.
  bool SetLayer(GameObjectId id, unsigned layer) const {
    return layer < MaxGameplayLayers && Use([&](const auto& s) { return s.host.setLayer(s.actor, id, layer); });
  }
  bool IsActive(GameObjectId id) const { return Use([&](const auto& s) { return s.host.isActive(s.actor, id); }); }
  /// Changes renderer/physics membership at the next safe frame boundary.
  bool SetActive(GameObjectId id, bool enabled) const {
    return Use([&](const auto& s) { return s.host.setActive(s.actor, id, enabled); });
  }
  /// Component type is a registered script class ID. With duplicates, queries refer to any slot.
  bool HasComponent(GameObjectId id, std::string_view type) const {
    return Use([&](const auto& s) { return s.host.componentEnabled(s.actor, id, type); }).has_value();
  }
  bool IsComponentEnabled(GameObjectId id, std::string_view type) const {
    return Use([&](const auto& s) { return s.host.componentEnabled(s.actor, id, type); }).value_or(false);
  }
  /// Queues the state change for all matching script slots, without recreating started scripts.
  bool SetComponentEnabled(GameObjectId id, std::string_view type, bool enabled) const {
    return Use([&](const auto& s) { return s.host.enableComponent(s.actor, id, type, enabled); });
  }
  /// Committed parent, or an empty handle for roots, missing or dying objects.
  GameObjectId GetParent(GameObjectId id) const { return Use([&](const auto& s) { return s.host.parent(s.actor, id); }); }
  /// Committed immediate children, in link order; excludes objects pending deletion.
  std::vector<GameObjectId> GetChildren(GameObjectId id) const {
    return Use([&](const auto& s) { return s.host.children(s.actor, id); });
  }
  /// Queues a Play-only link that preserves world pose. Pass {} to detach.
  /// Rejects cycles and unsupported bodies; deleted endpoints may cancel an accepted request.
  bool SetParent(GameObjectId id, GameObjectId parentId) const {
    return Use([&](const auto& s) { return s.host.setParent(s.actor, id, parentId); });
  }
  /// Queues a single-object copy from the current host state; not a subtree or prefab operation.
  GameObjectId Clone(GameObjectId id) const { return Use([&](const auto& s) { return s.host.clone(s.actor, id); }); }
  bool Exists(GameObjectId id) const { return Use([&](const auto& s) { return s.host.exists(s.actor, id); }); }
  template<class T> std::optional<T> GetVariable(GameObjectId id, std::string_view name) const {
    return Use([&](const auto& s) -> std::optional<T> {
      const auto* values = s.host.variables(s.actor, id);
      return values ? detail::GetScriptValue<T>(*values, name) : std::nullopt;
    });
  }
  template<class T> bool SetVariable(GameObjectId id, std::string_view name, T v) const {
    return Use([&](const auto& s) {
      auto* values = s.host.variables(s.actor, id);
      return values && detail::SetScriptValue<T>(*values, name, std::move(v));
    });
  }
  /// Queues deletion. A successfully queued target no longer resolves immediately.
  bool Destroy(GameObjectId id) const { return Destroy(id, 0); }
  /// Positive delay keeps the target live until the elapsed gameplay frame time reaches it.
  bool Destroy(GameObjectId id, float delay) const {
    return std::isfinite(delay) && delay >= 0 && Use([&](const auto& s) { return s.host.destroy(s.actor, id, delay); });
  }
};

/// Play-world operations. Requests never load files from a script callback.
class SceneApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  /// Queues a registered Play scene at the next safe frame boundary. True means queued, not committed.
  bool LoadScene(std::string_view name) const {
    return detail::IsSceneName(name) && Use([&](const auto& s) { return s.host.loadScene(s.actor, name); });
  }
  /// Queues a typed project scene; an unassigned reference is never a reload request.
  bool LoadScene(const SceneReference& ref) const { return detail::ValidReference(ref) && LoadScene(ref.name); }
  /// Queues incremental preparation of an already registered scene across render frames.
  /// The current scene stays active until commit. No asset imports or background callbacks.
  bool LoadSceneAsync(std::string_view name) const {
    return detail::IsSceneName(name) && Use([&](const auto& s) { return s.host.loadSceneAsync(s.actor, name); });
  }
  bool LoadSceneAsync(const SceneReference& ref) const { return detail::ValidReference(ref) && LoadSceneAsync(ref.name); }
  /// Staging progress (0..1), not bytes or time remaining. 1 only after commit; 0 on idle or failure.
  float GetSceneLoadingProgress() const { return Use([](const auto& s) { return s.host.sceneLoadingProgress(s.actor); }); }
  /// Keep an eligible, already live runtime object across scene replacement and reload.
  /// Marks an entire eligible runtime subtree; pass its root, not an individual child.
  /// This flag is Play-only. False indicates an unsupported, invalid or pending-destroy object.
  bool SetPersistent(GameObjectId id, bool persistent = true) const {
    return Use([&](const auto& s) { return s.host.setPersistent(s.actor, id, persistent); });
  }
  /// Recreates the active scene from its initial Play snapshot, retaining persistent objects.
  bool ReloadScene() const { return Use([](const auto& s) { return s.host.loadScene(s.actor, {}); }); }
  /// Exact name or @entry for the editor scene captured at Play Start. Empty if unavailable.
  std::string GetCurrentSceneName() const { return Use([](const auto& s) { return s.host.currentScene(s.actor); }); }
  bool IsSceneLoaded(std::string_view name) const { return detail::IsSceneName(name) && GetCurrentSceneName() == name; }
  ScriptSceneLoadState GetSceneLoadState() const { return Use([](const auto& s) { return s.host.sceneLoadState(s.actor); }); }

  /// Reserves a handle for an already loaded model. It resolves only on successful insertion.
  GameObjectId Spawn(std::string_view model, glm::vec3 position = glm::vec3(0)) const {
    if (model.empty() || !IsFinite(position)) return {};
    return Use([&](const auto& s) { return s.host.spawn(s.actor, model, position); });
  }
  /// Queue an instance of a resident project model by exact Assets-relative path.
  /// Unknown models fail at commit. No automatic import; no fallback to a basename.
  GameObjectId Spawn(const ModelAssetReference& model, glm::vec3 position = glm::vec3(0)) const {
    if (model.path.empty() || !detail::ValidReference(model) || !IsFinite(position)) return {};
    return Use([&](const auto& s) { return s.host.spawnModelAsset(s.actor, model, position); });
  }
  /// Queues a project prefab relative to Assets/Prefabs. Uses the stored world pose by default.
  GameObjectId Instantiate(std::string_view prefab) const { return QueuePrefab(prefab, {}, {}, {}); }
  GameObjectId Instantiate(std::string_view prefab, glm::vec3 position) const { return QueuePrefab(prefab, position, {}, {}); }
  /// Overrides world position and XYZ Euler degrees. A parent link preserves that world pose.
  /// The reserved handle resolves only on successful commit; no input is written to the editor scene.
  GameObjectId Instantiate(std::string_view prefab, glm::vec3 position, glm::vec3 rotation, GameObjectId parent = {}) const {
    return QueuePrefab(prefab, position, rotation, parent);
  }
  /// Typed prefab reference, with optional world-pose overrides.
  GameObjectId Instantiate(const PrefabReference& ref, std::optional<glm::vec3> position = {},
      std::optional<glm::vec3> rotation = {}, GameObjectId parent = {}) const {
    return detail::ValidReference(ref) ? QueuePrefab(ref.path, position, rotation, parent) : GameObjectId{};
  }
private:
  GameObjectId QueuePrefab(std::string_view prefab, std::optional<glm::vec3> position,
                           std::optional<glm::vec3> rotation, GameObjectId parent) const {
    if (prefab.empty() || prefab.size() > 260 || (position && !IsFinite(*position)) || (rotation && !IsFinite(*rotation))) return {};
    return Use([&](const auto& s) { return s.host.instantiate(s.actor, prefab, position, rotation, parent); });
  }
};

/// Per-frame gameplay input snapshot; keys are GLFW codes. Fixed edges are consumed once.
class InputApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  bool IsKeyDown(int key) const { return Use([&](const auto& s) { return s.host.input(s.actor).down.contains(key); }); }
  bool IsKeyPressed(int key) const { return Use([&](const auto& s) { return s.host.input(s.actor).pressed.contains(key); }); }
  bool IsKeyReleased(int key) const { return Use([&](const auto& s) { return s.host.input(s.actor).released.contains(key); }); }
  glm::vec2 GetMousePosition() const { return Use([](const auto& s) { return s.host.input(s.actor).mousePosition; }); }
  glm::vec2 GetMouseDelta() const { return Use([](const auto& s) { return s.host.input(s.actor).mouseDelta; }); }
  bool IsFocused() const { return Use([](const auto& s) { return s.host.input(s.actor).focused; }); }
  bool IsActionDown(std::string_view name) const { return Use([&](const auto& s) { return s.host.input(s.actor).actionsDown.contains(name); }); }
  bool IsActionPressed(std::string_view name) const { return Use([&](const auto& s) { return s.host.input(s.actor).actionsPressed.contains(name); }); }
  bool IsActionReleased(std::string_view name) const { return Use([&](const auto& s) { return s.host.input(s.actor).actionsReleased.contains(name); }); }
  float GetInputAxis(std::string_view name) const { return Axis(name, &ScriptInputState::axes, 0.0f); }
  glm::vec2 GetInputAxis2D(std::string_view name) const { return Axis(name, &ScriptInputState::axes2D, glm::vec2(0)); }
  glm::vec2 GetMouseScrollDelta() const { return Use([](const auto& s) { return s.host.input(s.actor).mouseScrollDelta; }); }
  bool IsGamepadConnected(int index) const {
    return index >= 0 && index < 32 && Use([&](const auto& s) { return (s.host.input(s.actor).connectedGamepads & (std::uint32_t(1) << index)) != 0; });
  }
private:
  template<class Map, class T> T Axis(std::string_view name, Map ScriptInputState::*field, T fallback) const {
    return Use([&](const auto& s) {
      const auto& axes = s.host.input(s.actor).*field;
      const auto it = axes.find(name);
      return it != axes.end() ? it->second : fallback;
    });
  }
};

/// Physics bridge for the current actor. Unavailable bodies/queries return empty or false.
class PhysicsApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  /// Tests primary object shapes, excluding the owning object. Distance must be positive.
  std::optional<ScriptRayHit> Raycast(glm::vec3 origin, glm::vec3 direction, float distance) const {
    if (!IsFinite(origin) || !IsFinite(direction) || !std::isfinite(distance) || distance <= 0) return {};
    return Use([&](const auto& s) { return s.host.raycast(s.actor, origin, direction, distance); });
  }
  /// Layer-filtered query of primary simulation and query shapes, excluding Self, level and triggers.
  std::optional<ScriptRayHit> Raycast(glm::vec3 origin, glm::vec3 direction, float distance, LayerMask layers) const {
    if (!layers || !IsFinite(origin) || !IsFinite(direction) || !std::isfinite(distance) || distance <= 0) return {};
    return Use([&](const auto& s) { return s.host.layerRaycast(s.actor, origin, direction, distance, layers); });
  }
  std::optional<glm::vec3> GetVelocity() const { return Use([](const auto& s) { return s.host.velocity(s.actor); }); }
  bool SetVelocity(glm::vec3 v) const { return IsFinite(v) && Use([&](const auto& s) { return s.host.setVelocity(s.actor, v); }); }
  bool AddForce(glm::vec3 v) const { return IsFinite(v) && Use([&](const auto& s) { return s.host.addForce(s.actor, v); }); }

  /// Filtered nearest ray hit, with optional level/trigger information.
  std::optional<ScriptPhysicsHit> Raycast(glm::vec3 origin, glm::vec3 direction, float distance, const ScriptPhysicsFilter& filter) const {
    return Nearest({.shape=Shape::Ray, .center=origin, .direction=direction, .distance=distance}, filter);
  }
  /// Returns up to maxHits (1..128) closest primary-shape hits in ascending distance order.
  std::vector<ScriptPhysicsHit> RaycastAll(glm::vec3 origin, glm::vec3 direction, float distance,
      const ScriptPhysicsFilter& filter = {}, unsigned maxHits = 32) const {
    return Query({.shape=Shape::Ray, .center=origin, .direction=direction, .distance=distance, .multiple=true, .maxHits=maxHits}, filter);
  }
  /// Sweeps a sphere from its center along direction (normalized internally).
  std::optional<ScriptPhysicsHit> SphereCast(glm::vec3 center, float radius, glm::vec3 direction, float distance,
      const ScriptPhysicsFilter& filter = {}) const {
    return Nearest({.shape=Shape::Sphere, .center=center, .direction=direction, .distance=distance, .radius=radius}, filter);
  }
  /// Sweeps a capsule along direction; halfHeight is half the straight section, axis +Y before Euler rotation.
  std::optional<ScriptPhysicsHit> CapsuleCast(glm::vec3 center, float radius, float halfHeight, glm::vec3 rotation,
      glm::vec3 direction, float distance, const ScriptPhysicsFilter& filter = {}) const {
    return Nearest({.shape=Shape::Capsule, .center=center, .direction=direction, .rotation=rotation,
                    .distance=distance, .radius=radius, .halfHeight=halfHeight}, filter);
  }
  /// Sweeps an oriented box with positive halfExtents and XYZ Euler degrees.
  std::optional<ScriptPhysicsHit> BoxCast(glm::vec3 center, glm::vec3 halfExtents, glm::vec3 rotation,
      glm::vec3 direction, float distance, const ScriptPhysicsFilter& filter = {}) const {
    return Nearest({.shape=Shape::Box, .center=center, .direction=direction, .rotation=rotation,
                    .halfExtents=halfExtents, .distance=distance}, filter);
  }
  /// Tests a volume without movement. Results are ordered by Play handle; no contact point/normal.
  std::vector<ScriptPhysicsHit> OverlapSphere(glm::vec3 center, float radius, const ScriptPhysicsFilter& filter = {}, unsigned maxHits = 32) const {
    return Query({.shape=Shape::Sphere, .center=center, .radius=radius, .overlap=true, .maxHits=maxHits}, filter);
  }
  std::vector<ScriptPhysicsHit> OverlapCapsule(glm::vec3 center, float radius, float halfHeight, glm::vec3 rotation,
      const ScriptPhysicsFilter& filter = {}, unsigned maxHits = 32) const {
    return Query({.shape=Shape::Capsule, .center=center, .rotation=rotation, .radius=radius, .halfHeight=halfHeight,
                  .overlap=true, .maxHits=maxHits}, filter);
  }
  std::vector<ScriptPhysicsHit> OverlapBox(glm::vec3 center, glm::vec3 halfExtents, glm::vec3 rotation,
      const ScriptPhysicsFilter& filter = {}, unsigned maxHits = 32) const {
    return Query({.shape=Shape::Box, .center=center, .rotation=rotation, .halfExtents=halfExtents, .overlap=true, .maxHits=maxHits}, filter);
  }

  /// Empty without an active dynamic or kinematic simulation body.
  std::optional<ScriptBodyState> GetBodyState() const { return Use([](const auto& s) { return s.host.bodyState(s.actor); }); }
  /// World-space impulse (N*s) applied at the center of mass; dynamic bodies only.
  bool AddImpulse(glm::vec3 v) const { return IsFinite(v) && Apply({Op::Impulse, v}); }
  /// World-space torque (N*m); dynamic boxes only. Hands rotation control to physics for this body.
  bool AddTorque(glm::vec3 v) const { return IsFinite(v) && Apply({Op::Torque, v}); }
  /// World-space angular velocity in radians/second; empty outside dynamic bodies.
  std::optional<glm::vec3> GetAngularVelocity() const {
    if (const auto state = GetBodyState(); state && !state->kinematic) return state->angularVelocity;
    return {};
  }
  /// Dynamic boxes only; enables physics rotation as with AddTorque.
  bool SetAngularVelocity(glm::vec3 v) const { return IsFinite(v) && Apply({Op::AngularVelocity, v}); }
  /// Mass in kg, for dynamic bodies. A write recalculates inertia. Writes require enabled collision.
  std::optional<float> GetMass() const { return DynamicValue(&ScriptBodyState::mass); }
  bool SetMass(float v) const { return std::isfinite(v) && v >= 0.001f && v <= 1e6f && Apply({.op=Op::Mass, .scalar=v}); }
  /// Nonnegative decay in inverse seconds, for dynamic bodies.
  std::optional<float> GetLinearDamping() const { return DynamicValue(&ScriptBodyState::linearDamping); }
  bool SetLinearDamping(float v) const { return SetDamping(Op::LinearDamping, v); }
  std::optional<float> GetAngularDamping() const { return DynamicValue(&ScriptBodyState::angularDamping); }
  bool SetAngularDamping(float v) const { return SetDamping(Op::AngularDamping, v); }
  /// Overrides global gravity for this dynamic body until the body is removed/recreated.
  bool SetGravityEnabled(bool enabled) const { return Apply({.op=Op::Gravity, .flag=enabled}); }
  bool IsGravityEnabled() const { const auto state = GetBodyState(); return state && state->gravityEnabled; }
  bool IsKinematic() const { const auto state = GetBodyState(); return state && state->kinematic; }
  /// Switches a live dynamic/kinematic root in place. Resets momentum and pending kinematic targets.
  /// A parent with children cannot become dynamic. Static bodies and triggers are not convertible.
  bool SetKinematic(bool enabled) const { return Apply({.op=Op::Kinematic, .flag=enabled}); }
  /// Toggles the primary simulation/trigger shape; scene queries are unaffected.
  bool SetCollisionEnabled(bool enabled) const { return Apply({.op=Op::CollisionEnabled, .flag=enabled}); }
  /// False for unavailable, disabled and query-only primary shapes.
  bool IsCollisionEnabled() const { return Use([](const auto& s) { return s.host.collisionEnabled(s.actor); }); }
  /// Checks the existing short level-mesh probe at the collider bottom (not support by other objects).
  bool IsGrounded(float maxSlopeDegrees = 45) const {
    return std::isfinite(maxSlopeDegrees) && maxSlopeDegrees >= 0 && maxSlopeDegrees < 90 &&
        Use([&](const auto& s) { return s.host.grounded(s.actor, maxSlopeDegrees); });
  }
  /// Places a dynamic/kinematic body immediately without sweeping. Clears dynamic momentum by default.
  bool Teleport(glm::vec3 position, bool preserveVelocity = false) const { return PoseCommand(Op::Teleport, position, {}, preserveVelocity); }
  /// Explicit orientation is in XYZ Euler degrees. Upright capsule collision uses yaw only.
  bool Teleport(glm::vec3 position, glm::vec3 rotation, bool preserveVelocity = false) const {
    return PoseCommand(Op::Teleport, position, rotation, preserveVelocity);
  }
  /// Sets a world-space target for the next PhysX step. Only kinematic simulation roots.
  bool MoveKinematic(glm::vec3 position) const { return PoseCommand(Op::MoveKinematic, position); }
  bool MoveKinematic(glm::vec3 position, glm::vec3 rotation) const { return PoseCommand(Op::MoveKinematic, position, rotation); }
  bool WakeUp() const { return Apply({Op::Wake}); }
  bool Sleep() const { return Apply({Op::Sleep}); }
  bool IsSleeping() const { const auto state = GetBodyState(); return state && !state->kinematic && state->sleeping; }
private:
  using Op = detail::BodyOp;
  using Shape = detail::QueryShape;
  std::optional<ScriptPhysicsHit> Nearest(const detail::PhysicsQuery& query, const ScriptPhysicsFilter& filter) const {
    auto hits = Query(query, filter);
    return hits.empty() ? std::nullopt : std::optional(hits.front());
  }
  std::vector<ScriptPhysicsHit> Query(const detail::PhysicsQuery& query, const ScriptPhysicsFilter& filter) const {
    if (!IsValidTag(filter.tag) || !query.maxHits || query.maxHits > detail::MaxPhysicsQueryHits) return {};
    return Use([&](const auto& s) { return s.host.physicsQuery(s.actor, query, filter); });
  }
  bool Apply(const detail::BodyCommand& command) const { return Use([&](const auto& s) { return s.host.bodyCommand(s.actor, command); }); }
  bool SetDamping(Op op, float v) const { return std::isfinite(v) && v >= 0 && v <= 1000 && Apply({.op=op, .scalar=v}); }
  std::optional<float> DynamicValue(float ScriptBodyState::* member) const {
    if (const auto state = GetBodyState(); state && !state->kinematic) return (*state).*member;
    return {};
  }
  bool PoseCommand(Op op, glm::vec3 position, std::optional<glm::vec3> rotation = {}, bool preserve = false) const {
    return IsFinite(position) && (!rotation || IsFinite(*rotation)) && Apply({.op=op, .vector=position, .rotation=rotation, .flag=preserve});
  }
};

/// Operations on the current object's configured audio sources (not file paths).
class AudioApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  bool Play(std::string_view source) const { return Use([&](const auto& s) { return s.host.playAudio(s.actor, source); }); }
  bool Stop(std::string_view source) const { return Use([&](const auto& s) { return s.host.stopAudio(s.actor, source); }); }
  /// Linear gain in [0,2]. Returns false if the source cannot be controlled.
  bool SetVolume(std::string_view source, float v) const {
    return std::isfinite(v) && v >= 0 && v <= 2 && Use([&](const auto& s) { return s.host.audioGain(s.actor, source, v); });
  }
  bool Emit(std::string_view event) const {
    return !event.empty() && Use([&](const auto& s) { return s.host.emitAudio(s.actor, event); });
  }
  ScriptSoundState GetSoundState(std::string_view name) const { return Use([&](const auto& s) { return s.host.soundState(s.actor, name); }); }
  bool IsSoundPlaying(std::string_view name) const { return GetSoundState(name) == ScriptSoundState::Playing; }
  bool IsSoundPaused(std::string_view name) const { return GetSoundState(name) == ScriptSoundState::Paused; }
  bool PauseSound(std::string_view name) const { return Apply({.op=Op::Pause, .name=name}); }
  bool ResumeSound(std::string_view name) const { return Apply({.op=Op::Resume, .name=name}); }
  bool SetSoundPitch(std::string_view name, float pitch) const { return Apply({.op=Op::Pitch, .name=name, .value=pitch}); }
  bool SetSoundLoop(std::string_view name, bool enabled) const { return Apply({.op=Op::Loop, .name=name, .flag=enabled}); }
  bool SetSoundVolume(std::string_view name, float gain) const { return SetVolume(name, gain); }
  std::optional<float> GetSoundVolume(std::string_view name) const { return Use([&](const auto& s) { return s.host.soundVolume(s.actor, name); }); }
  bool SetSoundPosition(std::string_view name, glm::vec3 worldPosition) const {
    return Apply({.op=Op::Position, .name=name, .position=worldPosition});
  }
  bool FadeIn(std::string_view name, float seconds) const { return Apply({.op=Op::FadeIn, .name=name, .value=seconds}); }
  bool FadeOut(std::string_view name, float seconds) const { return Apply({.op=Op::FadeOut, .name=name, .value=seconds}); }
  bool CrossFade(std::string_view from, std::string_view to, float seconds) const {
    return Apply({.op=Op::CrossFade, .name=from, .destination=to, .value=seconds});
  }
  bool SetAudioBusVolume(ScriptAudioBus bus, float gain) const { return Apply({.op=Op::BusVolume, .value=gain, .bus=bus}); }
  bool SetAudioBusMuted(ScriptAudioBus bus, bool muted) const { return Apply({.op=Op::BusMute, .flag=muted, .bus=bus}); }
  std::optional<float> GetAudioBusVolume(ScriptAudioBus bus) const { return Use([&](const auto& s) { return s.host.audioBusVolume(s.actor, bus); }); }
  /// Accepts an Assets-relative audio reference, not an Inspector source name. True means queued.
  bool PlayOneShot(std::string_view asset, ScriptAudioBus bus = ScriptAudioBus::Effects) const { return OneShot(asset, {}, bus); }
  bool PlayAtLocation(std::string_view asset, glm::vec3 position, ScriptAudioBus bus = ScriptAudioBus::Effects) const {
    return IsFinite(position) && OneShot(asset, position, bus);
  }
  bool PlayOneShot(const AudioAssetReference& ref, ScriptAudioBus bus = ScriptAudioBus::Effects) const {
    return detail::ValidReference(ref) && PlayOneShot(ref.path, bus);
  }
  bool PlayAtLocation(const AudioAssetReference& ref, glm::vec3 position, ScriptAudioBus bus = ScriptAudioBus::Effects) const {
    return detail::ValidReference(ref) && PlayAtLocation(ref.path, position, bus);
  }
private:
  using Op = detail::AudioOp;
  bool Apply(const detail::AudioCommand& command) const { return Use([&](const auto& s) { return s.host.audioCommand(s.actor, command); }); }
  bool OneShot(std::string_view asset, std::optional<glm::vec3> position, ScriptAudioBus bus) const {
    return !asset.empty() && Use([&](const auto& s) { return s.host.audioOneShot(s.actor, asset, position, bus); });
  }
};

/// Skeletal animation control through the existing instance mixer.
class AnimationApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  ScriptAnimationState GetState() const { return Use([](const auto& s) { return s.host.animation(s.actor); }); }
  bool SetSpeed(float v) const {
    return std::isfinite(v) && v >= 0 && Use([&](const auto& s) { return s.host.animationSpeed(s.actor, v); });
  }
  bool SetPaused(bool paused) const { return Use([&](const auto& s) { return s.host.animationPause(s.actor, paused); }); }
  bool Play(unsigned clip, bool loop = true) const { return Use([&](const auto& s) { return s.host.playAnimation(s.actor, clip, loop); }); }
  bool Play(std::string_view clip, bool loop = true) const {
    return !clip.empty() && Use([&](const auto& s) { return s.host.playNamedAnimation(s.actor, clip, loop, 0); });
  }
  bool Pause() const { return SetPaused(true); }
  bool Resume() const { return SetPaused(false); }
  /// Blends from a script-owned pose into the named clip over scaled gameplay seconds.
  bool CrossFadeAnimation(std::string_view clip, float seconds, bool loop = true) const {
    return !clip.empty() && std::isfinite(seconds) && seconds >= 0.001f && seconds <= 60 &&
      Use([&](const auto& s) { return s.host.playNamedAnimation(s.actor, clip, loop, seconds); });
  }
  std::optional<ScriptAnimationInfo> GetCurrentAnimation() const { return Use([](const auto& s) { return s.host.animationInfo(s.actor); }); }
  std::optional<float> GetAnimationDuration(std::string_view name) const {
    return Use([&](const auto& s) { return s.host.animationDuration(s.actor, name); });
  }
  std::optional<float> GetAnimationProgress() const {
    if (const auto info = GetCurrentAnimation(); info && info->duration > 0) return info->seconds / info->duration;
    return {};
  }
  bool IsAnimationPlaying(std::string_view name) const {
    const auto info = GetCurrentAnimation(); return info && info->playing && info->name == name;
  }
  /// Seek without generating crossed markers. Only for explicit playback.
  bool SetAnimationTime(float seconds) const {
    return std::isfinite(seconds) && seconds >= 0 && Use([&](const auto& s) { return s.host.animationSeek(s.actor, seconds); });
  }
  /// Joint frame in world space, sampled from the current base animation (not inverse bind, head overlay or IK).
  /// Returns empty for missing bones, invalid samples, or calls outside the current callback.
  std::optional<glm::mat4> GetBoneTransform(std::string_view name) const {
    if (const auto pose = GetBonePose(name)) return pose->transform;
    return {};
  }
  /// World-space origin of the joint frame.
  std::optional<glm::vec3> GetBonePosition(std::string_view name) const {
    if (const auto pose = GetBonePose(name)) return glm::vec3(pose->transform[3]);
    return {};
  }
  /// Unit world quaternion; empty for a missing joint or a degenerate matrix.
  std::optional<glm::quat> GetBoneRotation(std::string_view name) const {
    if (const auto pose = GetBonePose(name)) return pose->rotation;
    return {};
  }
  /// Stops advancement, retaining the current pose.
  bool Stop() const { return SetPaused(true); }
private:
  std::optional<ScriptBonePose> GetBonePose(std::string_view name) const {
    if (name.empty()) return {};
    return Use([&](const auto& s) { return s.host.bonePose(s.actor, name); });
  }
};

/// Callback-scoped access to the current Play scene's Game UI.
class UIApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  /// Find an unambiguous exact name, or resolve an authored GUID explicitly.
  UIId Find(std::string_view name) const { return Use([&](const auto& s) { return s.host.findUI(s.actor, name, false); }); }
  UIId Resolve(std::string_view guid) const { return Use([&](const auto& s) { return s.host.findUI(s.actor, guid, true); }); }
  /// Reads display text or the current TextInput value; empty optional on invalid access.
  std::optional<std::string> GetUIText(UIId id) const { return Use([&](const auto& s) { return s.host.getUIText(s.actor, id); }); }
  /// Silent write. TextInput accepts single-line UTF-8 of at most 256 bytes.
  bool SetUIText(UIId id, std::string_view text) const { return Set(id, {Op::Text, text}); }
  bool SetUIVisible(UIId id, bool value) const { return Set(id, {.op=Op::Visible, .flag=value}); }
  bool SetUIEnabled(UIId id, bool value) const { return Set(id, {.op=Op::Enabled, .flag=value}); }
  bool SetUIProgressBarValue(UIId id, float value) const { return Set(id, {.op=Op::Value, .vector={value,0,0,0}}); }
  bool SetUIProgressBarMax(UIId id, float max) const { return Set(id, {.op=Op::Maximum, .vector={max,0,0,0}}); }
  bool SetUIColor(UIId id, glm::vec4 rgba) const { return Set(id, {.op=Op::Color, .vector=rgba}); }
  bool SetUIImage(UIId id, std::string_view asset) const { return Set(id, {Op::Image, asset}); }
  /// Set an Image node to an already resident PNG/JPEG asset. Empty clears it.
  /// Returns false for an invalid path, missing asset, invalid node or expired callback.
  bool SetImage(UIId id, const TextureAssetReference& asset) const {
    return detail::ValidReference(asset) && SetUIImage(id, asset.path);
  }
  bool SetUIPosition(UIId id, glm::vec2 value) const { return Set(id, {.op=Op::Position, .vector={value,0,0}}); }
  bool SetUISize(UIId id, glm::vec2 value) const { return Set(id, {.op=Op::Size, .vector={value,0,0}}); }
  /// Focus a visible, enabled control in the current viewport and modal scope.
  /// Returns false without changing focus if the target or current layout is unavailable.
  /// Does not activate the control or synthesize input.
  bool SetFocus(UIId id) const { return Set(id, {.op=Op::Focus}); }
  /// Subscribe this component's OnEvent to UI activations, including while paused.
  bool SubscribeButton(UIId id, bool enabled = true) const {
    return Use([&](const auto& s) { return s.host.subscribeUI(s.actor, s.component, id, detail::UIInterest::Button, enabled); });
  }
  /// Current checkbox state; empty for a stale/invalid handle, wrong widget type or expired view.
  std::optional<bool> GetChecked(UIId id) const {
    return Use([&](const auto& s) { return s.host.getUIChecked(s.actor, id); });
  }
  /// Set the Play copy without emitting UIValueChanged. Returns false if the handle/view is invalid.
  bool SetChecked(UIId id, bool checked) const { return Set(id, {.op=Op::Checked, .flag=checked}); }
  /// Current slider value in authored units; empty for an invalid handle, type or view.
  std::optional<float> GetSliderValue(UIId id) const {
    return Use([&](const auto& s) { return s.host.getUISliderValue(s.actor, id); });
  }
  /// Set a finite slider value in its inclusive authored range without sending an event.
  bool SetSliderValue(UIId id, float value) const { return Set(id, {.op=Op::SliderValue, .vector={value,0,0,0}}); }
  /// Reads the zero-based selected option, or nullopt for a stale handle or non-dropdown.
  std::optional<int> GetDropdownOption(UIId id) const {
    return Use([&](const auto& s) { return s.host.getUIDropdownOption(s.actor, id); });
  }
  /// Effective vertical offset in local units, or nullopt without a visible Play layout.
  std::optional<float> GetScrollY(UIId id) const {
    return Use([&](const auto& s) { return s.host.getUIScrollY(s.actor, id, false); });
  }
  /// Maximum vertical offset in local units. Zero means the content fits.
  std::optional<float> GetScrollMaxY(UIId id) const {
    return Use([&](const auto& s) { return s.host.getUIScrollY(s.actor, id, true); });
  }
  /// Silently clamps a finite offset to [0, GetScrollMaxY(id)]. False on invalid access or mouse capture.
  bool SetScrollY(UIId id, float offset) const { return Set(id, {.op=Op::ScrollY, .vector={offset,0,0,0}}); }
  /// Silent write. Rejects indices outside the authored options.
  bool SetDropdownOption(UIId id, int index) const {
    return Set(id, {.op=Op::DropdownOption, .vector={static_cast<float>(index),0,0,0}});
  }
  /// Subscribe to user-driven checkbox, slider or text input changes, including while paused.
  bool SubscribeValueChanged(UIId id, bool enabled = true) const {
    return Use([&](const auto& s) { return s.host.subscribeUI(s.actor, s.component, id, detail::UIInterest::Value, enabled); });
  }
  /// Observe sampled mouse hover transitions on a Button, Checkbox, Slider or TextInput, also in pause.
  /// Both notifications use OnEvent. A new subscription does not replay the current hover.
  /// Returns false for invalid views/IDs, unsupported widgets or an exhausted node limit.
  bool SubscribePointer(UIId id, bool enabled = true) const {
    return Use([&](const auto& s) { return s.host.subscribeUI(s.actor, s.component, id, detail::UIInterest::Pointer, enabled); });
  }
  /// Observe Enter on a TextInput via UISubmit in OnEvent (including while paused).
  /// Carries a copy of the current text. Returns false on an invalid handle/type/view.
  bool SubscribeSubmit(UIId id, bool enabled = true) const {
    return Use([&](const auto& s) { return s.host.subscribeUI(s.actor, s.component, id, detail::UIInterest::Submit, enabled); });
  }
private:
  using Op = detail::UIOp;
  bool Set(UIId id, const detail::UICommand& command) const {
    return Use([&](const auto& s) { return s.host.setUI(s.actor, id, command); });
  }
};

/// Static ground queries and opt-in kinematic path following for the calling object.
class NavigationApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  /// Project both world-space endpoints vertically (up or down) within maxVerticalDistance.
  /// Returns copied ground waypoints or an empty vector on failure, including when the
  /// query budget is exhausted. This does not move the actor or test agent clearance.
  std::vector<glm::vec3> FindPath(glm::vec3 start, glm::vec3 end, float maxVerticalDistance = 1.0f) const {
    return Use([&](const auto& s) { return s.host.findNavigationPath(s.actor, start, end, maxVerticalDistance); });
  }
  /// Only one active component may claim a supported kinematic actor. Disable releases it.
  bool SetNavigationEnabled(bool enabled) const { return Command(enabled ? Op::Enable : Op::Disable); }
  bool IsNavigationEnabled() const { return GetState() != ScriptNavigationState::Disabled; }
  /// Compute and replace the owned route synchronously; on failure the previous route is unchanged.
  bool SetDestination(glm::vec3 destination, float maxVerticalDistance = 1.0f) const {
    return Command(Op::Destination, destination, maxVerticalDistance);
  }
  /// Like SetDestination, but reject unless the current primary collider can traverse the
  /// entire candidate to the projected goal. Bounded and synchronous; no alternate route search.
  /// Failure preserves the current route. Runtime movement still sweeps every step.
  bool SetClearDestination(glm::vec3 destination, float maxVerticalDistance = 1.0f) const {
    return Command(Op::ClearDestination, destination, maxVerticalDistance);
  }
  /// Search for a collider-checked route, including alternate shared-edge crossings.
  /// Synchronous and budgeted. Failure preserves the current route; no automatic replanning.
  bool SetAlternateDestination(glm::vec3 destination, float maxVerticalDistance = 1.0f) const {
    return Command(Op::AlternateDestination, destination, maxVerticalDistance);
  }
  /// Opt in to one automatic alternate search per explicitly accepted destination.
  /// Only the controlling slot can write. A blocked sweep queues the search for a
  /// later gameplay frame. Stop(), disabling this option or releasing ownership cancels it.
  bool SetReplanOnBlock(bool enabled) const { return Command(Op::ReplanOnBlock, {}, enabled ? 1.0f : 0.0f); }
  /// Retry blocked routes every 0.25 to 10 scaled seconds using alternate routing.
  /// Zero disables periodic retries; the separate one-shot setting applies again.
  /// Owner only. Changing the interval replaces pending work; zero cancels it.
  bool SetReplanInterval(float seconds) const { return Command(Op::ReplanInterval, {}, seconds); }
  /// Brake for obstacles ahead of the next waypoint. Zero disables; range [0.25, 4] world units.
  /// Only the controlling slot can write. Prediction is advisory; the movement sweep still runs.
  bool SetObstacleLookahead(float distance) const { return Command(Op::ObstacleLookahead, {}, distance); }
  /// Allow checked lateral detours across a bounded chain of connected faces when alternate search fails.
  /// Owner only. Applies to subsequent explicit or automatic alternate searches, not steering.
  bool SetLocalDetours(bool enabled) const { return Command(Op::LocalDetours, {}, enabled ? 1.0f : 0.0f); }
  /// Allow one alternate search per explicit goal on an obstacle-lookahead hit while moving.
  /// Owner only; requires a Play ground graph and a positive obstacle lookahead to trigger.
  bool SetProactiveDetours(bool enabled) const { return Command(Op::ProactiveDetours, {}, enabled ? 1.0f : 0.0f); }
  std::optional<glm::vec3> GetDestination() const {
    return Use([](const auto& s) { return s.host.navigationDestination(s.actor); });
  }
  /// Copy of the planned ground path, including traversed waypoints.
  std::vector<glm::vec3> GetCurrentPath() const {
    return Use([](const auto& s) { return s.host.navigationPath(s.actor); });
  }
  bool HasPath() const { return GetDestination().has_value(); }
  bool HasReachedDestination() const { return GetState() == ScriptNavigationState::Reached; }
  ScriptNavigationState GetState() const { return Use([](const auto& s) { return s.host.navigationState(s.actor); }); }
  /// Distance along the remaining route to the projected destination; empty without a route.
  std::optional<float> GetRemainingDistance() const {
    return Use([](const auto& s) { return s.host.navigationRemaining(s.actor); });
  }
  /// Positive world units per scaled second (maximum 20).
  bool SetSpeed(float speed) const { return Command(Op::Speed, {}, speed); }
  /// Ramp speed up by 1 to 100 world units per scaled second squared; 0 restores immediate speed.
  /// Only the controlling slot can write. Invalid values leave the profile unchanged.
  bool SetAcceleration(float acceleration) const { return Command(Op::Acceleration, {}, acceleration); }
  /// Set approach braking (1 to 100 world units per scaled second squared; 0 disables it).
  /// Only the controlling slot can write. Stop() and blocked sweeps still stop immediately.
  bool SetDeceleration(float deceleration) const { return Command(Op::Deceleration, {}, deceleration); }
  /// Face horizontal travel at 1 to 720 degrees/sec (scaled time); 0 disables turning.
  /// Only the controlling slot can write. Positive values require a supported collider.
  bool SetTurnSpeed(float degreesPerSecond) const { return Command(Op::TurnSpeed, {}, degreesPerSecond); }
  /// Stop this many world units short, measured along the path (0 to 10).
  bool SetStoppingDistance(float distance) const { return Command(Op::StoppingDistance, {}, distance); }
  bool Stop() const { return Command(Op::Stop); }
  /// Resume a stopped/blocked route. The next movement still performs a fresh sweep.
  bool Resume() const { return Command(Op::Resume); }
private:
  using Op = detail::NavigationOp;
  bool Command(Op op, glm::vec3 point = glm::vec3(0), float value = 0) const {
    return Use([&](const auto& s) { return s.host.navigationCommand(s.actor, s.component, op, point, value); });
  }
};

/// Bounded queued gameplay messages. Audio events are independent.
class EventsApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  bool Emit(std::string_view name, std::optional<ScriptValue> value = {}) const {
    return Queue({}, {}, name, std::move(value));
  }
  bool Send(GameObjectId id, std::string_view name, std::optional<ScriptValue> value = {}) const {
    return id && Queue(id, {}, name, std::move(value));
  }
  bool SendToTag(std::string_view tag, std::string_view name, std::optional<ScriptValue> value = {}) const {
    return !tag.empty() && IsValidTag(tag) && Queue({}, tag, name, std::move(value));
  }
  /// Only subscribed components receive broadcasts/tag messages. Targeted messages are delivered directly.
  bool Subscribe(std::string_view name) const {
    return Use([&](const auto& s) { return s.host.subscribe(s.actor, s.component, name, true); });
  }
  bool Unsubscribe(std::string_view name) const {
    return Use([&](const auto& s) { return s.host.subscribe(s.actor, s.component, name, false); });
  }
private:
  bool Queue(GameObjectId id, std::string_view tag, std::string_view name, std::optional<ScriptValue> value) const {
    return Use([&](const auto& s) { return s.host.event(s.actor, id, tag, name, std::move(value)); });
  }
};

/// Named, component-owned timers. Durations use scaled gameplay seconds.
class TimerApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  bool SetTimer(std::string_view name, float seconds, bool repeat = false) const { return Apply(detail::TimerOp::Set, name, seconds, repeat); }
  bool CancelTimer(std::string_view name) const { return Apply(detail::TimerOp::Cancel, name); }
  bool PauseTimer(std::string_view name) const { return Apply(detail::TimerOp::Pause, name); }
  bool ResumeTimer(std::string_view name) const { return Apply(detail::TimerOp::Resume, name); }
  bool ResetTimer(std::string_view name) const { return Apply(detail::TimerOp::Reset, name); }
  bool IsTimerRunning(std::string_view name) const { return Query(detail::TimerQuery::Running, name).value_or(0) != 0; }
  std::optional<float> GetTimerRemaining(std::string_view name) const { return Query(detail::TimerQuery::Remaining, name); }
  std::optional<float> GetTimerElapsed(std::string_view name) const { return Query(detail::TimerQuery::Elapsed, name); }
private:
  bool Apply(detail::TimerOp op, std::string_view name, float duration = 0, bool repeat = false) const {
    return Use([&](const auto& s) { return s.host.timerCommand(s.actor, s.component, op, name, duration, repeat); });
  }
  std::optional<float> Query(detail::TimerQuery op, std::string_view name) const {
    return Use([&](const auto& s) { return s.host.timerQuery(s.component, op, name); });
  }
};

/// The Play-session clock is independent of the editor time-of-day setting.
class TimeApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  float GetDeltaTime() const { return State().delta; }
  float GetFixedDeltaTime() const { return Use([](const auto&) { return ScriptFixedStep; }); }
  float GetUnscaledDeltaTime() const { return State().unscaledDelta; }
  double GetGameTime() const { return State().gameTime; }
  double GetRealTime() const { return State().realTime; }
  float GetTimeScale() const { return Use([](const auto& s) { return s.host.time(s.actor).scale; }); }
  bool IsGamePaused() const { return State().paused; }
  bool SetTimeScale(float scale) const { return Apply(detail::ClockOp::Scale, scale); }
  bool PauseGame() const { return Apply(detail::ClockOp::Pause); }
  bool ResumeGame() const { return Apply(detail::ClockOp::Resume); }
private:
  ScriptTimeState State() const { return Use([](const auto& s) { return s.host.time(s.actor); }); }
  bool Apply(detail::ClockOp op, float scale = 0) const { return Use([&](const auto& s) { return s.host.clockCommand(s.actor, op, scale); }); }
};

/// The active Play camera. Authored cameras are never modified by these operations.
class CameraApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
  using Op = detail::CameraOp;
public:
  CameraId GetActiveCamera() const { return Use([](const auto& s) { return s.host.activeCamera(s.actor); }); }
  CameraId FindCamera(std::string_view name) const { return Use([&](const auto& s) { return s.host.findCamera(s.actor, name); }); }
  bool SetActiveCamera(CameraId id) const { return id && Apply({.op=Op::Activate, .camera=id}); }
  /// Select a destination now and blend from the last presented pose over scaled seconds.
  /// Zero cuts immediately. Positive durations (up to 60 s) require the same projection type.
  bool BlendToCamera(CameraId id, float duration) const {
    return id && std::isfinite(duration) && duration >= 0 && duration <= 60 &&
        Apply({.op=Op::Blend, .camera=id, .value=duration});
  }
  /// Replace visual shake (local translation bounded by intensity in world units, 0..10).
  /// Duration is in scaled seconds (0..60); either argument zero cancels the effect.
  bool ShakeCamera(float intensity, float duration) const {
    return std::isfinite(intensity) && intensity >= 0 && intensity <= 10 &&
        std::isfinite(duration) && duration >= 0 && duration <= 60 &&
        Apply({.op=Op::Shake, .vector={intensity, 0, 0}, .value=duration});
  }
  std::optional<ScriptCameraState> GetState() const { return Use([](const auto& s) { return s.host.cameraState(s.actor); }); }
  std::optional<glm::vec3> GetCameraPosition() const { return Get(&ScriptCameraState::position); }
  std::optional<glm::vec2> GetCameraRotation() const { return Get(&ScriptCameraState::rotation); }
  std::optional<float> GetCameraFOV() const { return Get(&ScriptCameraState::fov); }
  /// Read the active Play camera's model layer mask. Empty without a live camera/callback.
  std::optional<LayerMask> GetVisibilityMask() const { return Get(&ScriptCameraState::visibilityMask); }
  /// Set the active Play camera mask. Zero hides all models; AllGameplayLayers restores all layers.
  /// Does not change per-model visibility, gameplay, level meshes, UI or editor camera state.
  bool SetVisibilityMask(LayerMask mask) const { return Apply({.op=Op::VisibilityMask, .visibilityMask=mask}); }
  /// Set the mask of a specific current-scene Play camera without activating it.
  /// Returns false for empty/stale handles or outside a usable gameplay callback.
  bool SetVisibilityMask(CameraId id, LayerMask mask) const {
    return id && Apply({.op=Op::VisibilityMask, .camera=id, .visibilityMask=mask});
  }
  bool SetCameraPosition(glm::vec3 value) const { return IsFinite(value) && Apply({.op=Op::Position, .vector=value}); }
  bool SetCameraRotation(glm::vec2 yawPitch) const {
    const glm::vec3 value(yawPitch, 0);
    return IsFinite(value) && Apply({.op=Op::Rotation, .vector=value});
  }
  bool SetCameraTarget(GameObjectId object) const { return Apply({.op=Op::Target, .target=object}); }
  bool SetCameraFOV(float v) const { return std::isfinite(v) && Apply({.op=Op::Fov, .value=v}); }
  bool SetCameraDistance(float v) const { return std::isfinite(v) && Apply({.op=Op::Distance, .value=v}); }
  bool SetCameraOffset(glm::vec3 value) const { return IsFinite(value) && Apply({.op=Op::Offset, .vector=value}); }
  bool SetCameraType(ScriptCameraType type) const { return Apply({.op=Op::Type, .type=type}); }
  std::optional<glm::vec2> WorldToScreen(glm::vec3 position) const {
    if (!IsFinite(position)) return {};
    return Use([&](const auto& s) { return s.host.worldToScreen(s.actor, position); });
  }
  std::optional<ScriptScreenRay> ScreenToWorldRay(glm::vec2 pixel) const {
    if (!IsFinite(glm::vec3(pixel, 0))) return {};
    return Use([&](const auto& s) { return s.host.screenToWorldRay(s.actor, pixel); });
  }
private:
  bool Apply(const detail::CameraCommand& command) const {
    return Use([&](const auto& s) { return s.host.cameraCommand(s.actor, command); });
  }
  template<class T> std::optional<T> Get(T ScriptCameraState::*field) const {
    if (const auto state = GetState()) return (*state).*field;
    return {};
  }
};

/// Explicit project-local persistence, independent of GameObject variables and Script properties.
class SaveDataApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
  using Op = detail::SaveOp;
public:
  template<class T> bool Set(std::string_view name, T value) const {
    return Use([&](const auto& s) { return s.host.saveSet(s.actor, name, ScriptSaveValue(std::in_place_type<T>, std::move(value))); });
  }
  template<class T> std::optional<T> Get(std::string_view name) const {
    const auto value = Read(name);
    if (value) if (const auto* typed = std::get_if<T>(&*value)) return *typed;
    return {};
  }
  bool Exists(std::string_view name) const { return Read(name).has_value(); }
  bool Remove(std::string_view name) const { return Apply(Op::Remove, name); }
  bool Clear() const { return Apply(Op::Clear, {}); }
  bool Save(std::string_view slot) const { return Apply(Op::Save, slot); }
  bool Load(std::string_view slot) const { return Apply(Op::Load, slot); }
  bool DeleteSave(std::string_view slot) const { return Apply(Op::Delete, slot); }
  std::vector<std::string> GetSaveSlots() const { return Use([](const auto& s) { return s.host.saveSlots(s.actor); }); }
private:
  std::optional<ScriptSaveValue> Read(std::string_view name) const {
    return Use([&](const auto& s) { return s.host.saveGet(s.actor, name); });
  }
  bool Apply(Op op, std::string_view name) const {
    return Use([&](const auto& s) { return s.host.saveCommand(s.actor, op, name); });
  }
};

/// Scene-local environment and per-instance model overrides for the Play renderer.
class RenderingApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  /// Read overrides, not the effective renderer values. Empty optional outside a live callback.
  std::optional<ScriptEnvironmentOverrides> GetEnvironmentOverrides() const {
    return Use([](const auto& s) { return s.host.getEnvironmentOverrides(s.actor); });
  }
  /// Replace all overrides atomically. Omitted fields restore the scene's defaults.
  bool SetEnvironmentOverrides(const ScriptEnvironmentOverrides& overrides) const {
    if (!detail::ValidEnvironmentOverrides(overrides)) return false;
    return Use([&](const auto& s) { return s.host.setEnvironmentOverrides(s.actor, overrides); });
  }
  bool ClearEnvironmentOverrides() const { return SetEnvironmentOverrides({}); }

  /// Read the model's draw flag, independent of GameObject activity or camera visibility.
  /// Returns false for an invalid target, a target without a model, or an expired callback view.
  bool IsVisible(GameObjectId id) const {
    return Use([&](const auto& s) { return s.host.isModelVisible(s.actor, id); });
  }
  /// Change only this instance's draw flag. Does not affect scripts, physics, audio or animations.
  /// Returns false if the target or calling context is unavailable. The change is Play-only.
  bool SetVisible(GameObjectId id, bool visible) const {
    return Use([&](const auto& s) { return s.host.setModelVisible(s.actor, id, visible); });
  }
  /// Read the instance-wide linear RGB multiplier (white by default), not the imported base color.
  /// Returns an empty optional if the model or callback is unavailable.
  std::optional<glm::vec3> GetMaterialColor(GameObjectId id) const {
    return Use([&](const auto& s) { return s.host.getMaterialColor(s.actor, id); });
  }
  /// Multiply the existing diffuse color by a linear RGB tint, each channel finite in [0,1].
  /// A white tint restores the imported appearance. Does not write materials, textures or alpha.
  bool SetMaterialColor(GameObjectId id, glm::vec3 tint) const {
    return Use([&](const auto& s) { return s.host.setMaterialColor(s.actor, id, tint); });
  }
};

/// Class-labelled logging and scene-local, world-space debug geometry.
class DebugApi : private detail::CallbackView {
  friend class ScriptContext;
  using CallbackView::CallbackView;
public:
  void Log(std::string_view message) const { Write(detail::DebugSeverity::Legacy, message); }
  void LogInfo(std::string_view message) const { Write(detail::DebugSeverity::Info, message); }
  void LogWarning(std::string_view message) const { Write(detail::DebugSeverity::Warning, message); }
  void LogError(std::string_view message) const { Write(detail::DebugSeverity::Error, message); }

  /// Returns false for invalid geometry, a full batch or an expired context.
  bool DrawLine(glm::vec3 start, glm::vec3 end, ScriptDebugStyle style = {}) const {
    return Draw({detail::DebugShape::Line, start, end}, style);
  }
  bool DrawLine(glm::vec3 start, glm::vec3 end, glm::vec3 color, float duration = 0) const {
    return DrawLine(start, end, ScriptDebugStyle{color, duration});
  }
  /// Direction includes length; it is not normalized and does not run a physics query.
  bool DrawRay(glm::vec3 origin, glm::vec3 direction, ScriptDebugStyle style = {}) const {
    return DrawLine(origin, origin + direction, style);
  }
  bool DrawRay(glm::vec3 origin, glm::vec3 direction, glm::vec3 color, float duration = 0) const {
    return DrawRay(origin, direction, ScriptDebugStyle{color, duration});
  }
  bool DrawSphere(glm::vec3 center, float radius, ScriptDebugStyle style = {}) const {
    return Draw({.shape=detail::DebugShape::Sphere, .origin=center, .radius=radius}, style);
  }
  bool DrawSphere(glm::vec3 center, float radius, glm::vec3 color, float duration = 0) const {
    return DrawSphere(center, radius, ScriptDebugStyle{color, duration});
  }
  /// Full edge lengths and XYZ Euler degrees.
  bool DrawBox(glm::vec3 center, glm::vec3 size, glm::vec3 rotation, ScriptDebugStyle style = {}) const {
    return Draw({detail::DebugShape::Box, center, size, rotation}, style);
  }
  bool DrawBox(glm::vec3 center, glm::vec3 size, glm::vec3 rotation, glm::vec3 color, float duration = 0) const {
    return DrawBox(center, size, rotation, ScriptDebugStyle{color, duration});
  }
  /// Y-up capsule. Height includes both hemispheres; height == 2*radius is a sphere.
  bool DrawCapsule(glm::vec3 center, float radius, float height, ScriptDebugStyle style = {}) const {
    return Draw({.shape=detail::DebugShape::Capsule, .origin=center, .radius=radius, .height=height}, style);
  }
  bool DrawCapsule(glm::vec3 center, float radius, float height, glm::vec3 color, float duration = 0) const {
    return DrawCapsule(center, radius, height, ScriptDebugStyle{color, duration});
  }
  bool DrawPoint(glm::vec3 point, ScriptDebugStyle style = {}) const {
    return Draw({detail::DebugShape::Point, point}, style);
  }
  bool DrawPoint(glm::vec3 point, glm::vec3 color, float duration = 0) const {
    return DrawPoint(point, ScriptDebugStyle{color, duration});
  }
  bool DrawArrow(glm::vec3 start, glm::vec3 end, ScriptDebugStyle style = {}) const {
    return Draw({detail::DebugShape::Arrow, start, end}, style);
  }
  bool DrawArrow(glm::vec3 start, glm::vec3 end, glm::vec3 color, float duration = 0) const {
    return DrawArrow(start, end, ScriptDebugStyle{color, duration});
  }
  /// Queues a UTF-8 label at a world position. It is projected as an overlay (no depth test).
  /// Returns false for empty/invalid text, over 256 bytes, or if the batch cannot accept it.
  bool DrawText(glm::vec3 position, std::string_view text, ScriptDebugStyle style = {}) const {
    return Use([&](const auto& s) { return s.host.drawDebugText(s.actor, position, text, style); });
  }
  bool DrawText(glm::vec3 position, std::string_view text, glm::vec3 color, float duration = 0) const {
    return DrawText(position, text, ScriptDebugStyle{color, duration});
  }
private:
  bool Draw(const detail::DebugPrimitive& command, const ScriptDebugStyle& style) const {
    return Use([&](const auto& s) { return s.host.drawDebug(s.actor, command, style); });
  }
  void Write(detail::DebugSeverity level, std::string_view message) const {
    Use([&](const auto& s) { s.host.log(s.classId.c_str(), level, message); });
  }
};

} // namespace scripting
