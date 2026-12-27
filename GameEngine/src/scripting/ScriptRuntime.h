#pragma once

#include "ScriptRegistry.h"
#include "SaveStore.h"
#include "../ui/GameUI.h"
#include "ScriptDebugDraw.h"
#include "../tools/GroundNavigation.h"
#include <functional>
#include <span>
#include <tuple>

namespace scripting {

struct ScriptActorState;

// Host-side bridge. Script code only includes ScriptComponent.h / ScriptRegistry.h.
class ScriptActor {
public:
  virtual ~ScriptActor() = default;
  virtual glm::vec3 GetLocation() const = 0;
  virtual glm::vec3 GetRotation() const = 0;
  virtual bool SetLocation(glm::vec3 location) = 0;
  virtual bool SetRotation(glm::vec3 rotation) = 0;
  virtual bool EmitAudioEvent(std::string_view event) = 0;
  virtual float GetScale() const { return 1; }
  virtual bool SetScale(float) { return false; }
  virtual std::optional<glm::vec3> GetVelocity() { return {}; }
  virtual bool SetVelocity(glm::vec3) { return false; }
  virtual bool AddForce(glm::vec3) { return false; }
  virtual std::optional<ScriptBodyState> BodyState() const { return {}; }
  virtual bool ApplyBodyCommand(const detail::BodyCommand&) { return false; }
  virtual bool IsGrounded(float) const { return false; }
  virtual bool SupportsNavigation() const { return false; }
  virtual navigation::FollowerSettings NavigationDefaults() const { return {}; }
  virtual void SetNavigationOwnership(bool) noexcept {}
  // Outside simulate/fetchResults. False must leave the actor unmoved.
  virtual bool TryMoveNavigation(glm::vec3, std::optional<float>) { return false; }
  virtual bool SupportsNavigationTurning() const { return false; }
  virtual bool NavigationSegmentClear(glm::vec3, glm::vec3, bool) const { return false; }
  virtual std::optional<float> NavigationObstacleDistance(glm::vec3) const { return {}; }
  virtual bool IsCollisionEnabled() const { return false; }
  virtual bool PlaySound(std::string_view) { return false; }
  virtual bool StopSound(std::string_view) { return false; }
  virtual bool SetSoundVolume(std::string_view, float) { return false; }
  virtual bool ApplyAudioCommand(const detail::AudioCommand&) { return false; }
  virtual ScriptSoundState SoundState(std::string_view) const { return ScriptSoundState::Stopped; }
  virtual std::optional<float> SoundVolume(std::string_view) const { return {}; }
  virtual std::optional<float> AudioBusVolume(ScriptAudioBus) const { return {}; }
  virtual bool PlayAudioOneShot(std::string_view, std::optional<glm::vec3>, ScriptAudioBus) { return false; }
  virtual ScriptAnimationState GetAnimationState() { return {}; }
  virtual bool SetAnimationSpeed(float) { return false; }
  virtual bool SetAnimationPaused(bool) { return false; }
  virtual bool PlayAnimation(unsigned, bool) { return false; }
  virtual bool PlayNamedAnimation(std::string_view, bool, float) { return false; }
  virtual std::optional<ScriptAnimationInfo> AnimationInfo() const { return {}; }
  virtual std::optional<float> AnimationDuration(std::string_view) const { return {}; }
  virtual bool SeekAnimation(float) { return false; }
  virtual std::optional<ScriptBonePose> BonePose(std::string_view) const { return {}; }
  virtual void RestoreAnimation() {}
  virtual void ApplyLayer(unsigned) {}
  virtual void RestoreLayer() {}
  virtual bool IsModelVisible() const { return false; }
  virtual bool SetModelVisible(bool) { return false; }
  virtual std::optional<glm::vec3> MaterialColor() const { return {}; }
  virtual bool SetMaterialColor(glm::vec3) { return false; }
  virtual void RestoreModelAppearance() noexcept {}
  // Only hosts which can grant the runtime exclusive child-transform ownership opt in.
  virtual bool SupportsHierarchy() const { return false; }
  virtual bool SupportsScenePersistence() const { return false; }
  virtual void SetHierarchyChild(bool) noexcept {}
  virtual void SetHierarchyPose(const ScriptObjectTransform&) noexcept {}
};

struct ScriptBinding {
  const void* ownerKey; // Identity only; never dereferenced by ScriptRuntime.
  std::unique_ptr<ScriptActor> actor;
  ScriptSettings settings;
  std::string name;
  GameplayObjectSettings gameplay;
  std::optional<std::size_t> initialParent; // Index only within a prepared scene binding list.
  std::string sceneObjectId; // Authored scene identity, or temporary reference key for a prepared prefab.
};

struct PreparedScriptPrefab {
  ScriptBinding binding;
  std::function<void()> publish; // Staged host group; if it throws, no host membership was published.
  // Parent-first descendants. initialParent is an index in [root, descendants...].
  std::vector<ScriptBinding> descendants;
};

struct PersistentScriptObject {
  const void* ownerKey;
  bool active;
};

struct PreparedScriptScene {
  std::vector<ScriptBinding> bindings; // Includes inactive actors.
  std::function<void()> publish;      // Prebuilt host state; replaces old membership, including inactive actors.
  std::optional<std::shared_ptr<const navigation::GroundNavigation>> navigationGraph; // Engaged null clears the old graph.
  // Add retained concrete instances to private staged membership; false leaves the live scene untouched.
  std::function<bool(std::span<const PersistentScriptObject>)> retain;
};

// Game-thread-only preparation. No live membership changes before publish.
// A null step result is failure; a non-final step reports progress below one.
struct ScriptScenePreparationStep {
  float progress = 0;
  std::optional<PreparedScriptScene> ready;
};
using ScriptScenePreparation = std::function<std::optional<ScriptScenePreparationStep>(std::size_t objectBudget)>;

// Synchronous prefilter: accepts only active, live Play objects. Never calls into script code.
using PhysicsQueryResolve = std::function<GameObjectId(const void*)>;
struct ScriptWorld {
  std::function<std::optional<ScriptBinding>(std::string_view, glm::vec3)> spawn;
  std::function<void(const void*)> despawn;
  std::function<void(const void*, bool)> hide;
  std::function<std::optional<ScriptRayHit>(glm::vec3, glm::vec3, float, const void*)> raycast;
  std::function<std::optional<ScriptBinding>(const void*)> clone;
  std::function<std::optional<ScriptRayHit>(glm::vec3, glm::vec3, float, LayerMask, const void*)> layerRaycast;
  std::function<void()> prepareInitialActors;
  std::function<std::optional<PreparedScriptPrefab>(std::string_view, std::optional<glm::vec3>, std::optional<glm::vec3>)> preparePrefab;
  std::function<std::vector<ScriptPhysicsHit>(const detail::PhysicsQuery&, const ScriptPhysicsFilter&,
                                             const PhysicsQueryResolve&)> physicsQuery;
  std::function<CameraId()> activeCamera;
  std::function<CameraId(std::string_view)> findCamera;
  std::function<std::optional<ScriptCameraState>()> cameraState;
  std::function<bool(const detail::CameraCommand&, const void*)> cameraCommand;
  std::function<std::optional<glm::vec2>(glm::vec3)> worldToScreen;
  std::function<std::optional<ScriptScreenRay>(glm::vec2)> screenToWorldRay;
  std::filesystem::path projectDirectory;
  std::function<bool(std::string_view)> hasScene;
  std::function<std::optional<PreparedScriptScene>(std::string_view)> prepareScene;
  std::function<std::optional<ScriptBinding>(std::string_view, glm::vec3)> spawnModelAsset;
  game_ui::Document* ui = nullptr; // Stable host-owned Play document; only game thread uses it.
  std::function<bool(std::string_view)> hasUIImage; // Resident asset lookup only.
  std::function<std::vector<glm::vec3>(glm::vec3, glm::vec3, float)> findNavigationPath;
  std::shared_ptr<const navigation::GroundNavigation> navigationGraph;
  std::function<ScriptScenePreparation(std::string_view)> beginScenePreparation;
  bool supportsPersistentObjects = false;
  std::function<bool(std::string_view)> focusUI; // Uses the current Play viewport and modal scope.
  // Engine-only clipboard hooks, called at the UI dispatch point; never exposed to DLLs.
  std::function<std::string()> readUIClipboard;
  std::function<bool(std::string_view)> writeUIClipboard; // True only when the platform accepts the write.
  std::function<std::optional<game_ui::Rect>(bool writing)> uiScrollViewport;
};

class ScriptRuntime {
public:
  ScriptRuntime();
  ~ScriptRuntime(); // End any remaining scripts; host services must outlive the runtime.
  ScriptRuntime(const ScriptRuntime&) = delete;
  ScriptRuntime& operator=(const ScriptRuntime&) = delete;

  void Start(const ScriptRegistry& registry, std::vector<ScriptBinding> bindings, std::string_view project = {}, std::shared_ptr<void> module = {}, ScriptWorld world = {}, ScriptInputState initialInput = {}, bool visibilityPrepared = false);
  void Tick(float unscaledSeconds); // BeginFrame + TickFrame; dispatch events and timers separately.
  float BeginFrame(float unscaledSeconds); // Commits the Play clock and returns simulation delta.
  void TickFrame();                       // Run once after BeginFrame.
  void StepNavigation(float fixedDelta);  // Engine only; before each PhysX substep.
  void DispatchAnimationEvent(GameObjectId owner, const ScriptAnimationEvent& event);
  const ScriptEnvironmentOverrides& EnvironmentOverrides() const noexcept { return mEnvironmentOverrides; }
  void DispatchLateUpdate(); // At most once after frame, physics and queued notifications.
  void DispatchTimers();                  // After gameplay events, at most once per frame.
  ScriptDebugDraw::Batch SampleDebugDraw(unsigned categories) { return mDebugDraw.Sample(mTime.gameTime, categories); }
  bool IsPaused() const { return mTime.paused; }
  bool QueueUIActivation(std::string_view guid);
  bool QueueUISliderSample(std::string_view guid, float fraction);
  bool QueueUISliderStep(std::string_view guid, bool increase);
  bool QueueUIDropdownOption(std::string_view guid, int index);
  enum class UITextAction { Append, Backspace, Submit, Delete, Left, Right, Home, End, SelectAll, Copy, Paste, Cut };
  bool QueueUITextAction(std::string_view guid, UITextAction action, char32_t character = 0, bool extend = false);
  // Engine-only sample from the modal-aware layout. Empty GUID means no hovered control.
  void SampleUIPointer(std::string_view guid);
  void UpdateUIBindings();
  void DispatchUIEvents(); // Also while gameplay is paused.
  void DispatchEvents(); // Once per rendered Play frame after contacts.
  void SetInput(ScriptInputState input);
  GameObjectId FindOwner(const void* ownerKey) const;
  void DispatchContacts(const std::set<std::tuple<GameObjectId, GameObjectId, bool>>& contacts);
  // Host resolves the captured weak identities after fetch. The second side owns
  // the negated vectors, and either side may become unavailable during dispatch.
  void DispatchPhysicsContact(GameObjectId first, GameObjectId second, bool firstIsLevel, bool secondIsLevel,
                              ScriptContactPhase phase, bool trigger, const ScriptCollision& towardFirst);
  bool FlushSceneChange(); // Game thread, after renderer fences; never from within a callback.
  bool FlushCommands(); // True when the host scene changed; new components start at the next Tick.
  void Remove(const void* ownerKey);
  // Pass false only if the host will discard every outgoing instance (active and hidden).
  void Stop(bool restoreHostMembership = true);

private:
  friend struct ScriptActorState;
  void AddActor(ScriptBinding binding, GameObjectId id, bool spawned, bool deferVisibility = false);
  void BeginActor(ScriptActorState& actor);
  GameObjectId QueueSpawn(std::string_view model, glm::vec3 location, bool asset = false);
  GameObjectId QueuePrefab(std::string_view asset, std::optional<glm::vec3> position, std::optional<glm::vec3> rotation, GameObjectId parent);
  bool QueueDestroy(GameObjectId id, float delay = 0);
  GameObjectId QueueClone(GameObjectId id);
  void ExpireDestroys(float deltaSeconds);
  bool QueueParent(GameObjectId id, GameObjectId parent);
  void SyncHierarchy();
  ScriptActorState* FindActor(GameObjectId id) const;
  void DispatchDisable(ScriptActorState& actor, void* component);
  void EndActor(ScriptActorState& actor);
  void Update(float deltaSeconds, bool fixed);
  float mFixedAccumulator = 0.0f;
  ScriptTimeState mTime;
  float mNextScale = 1;
  bool mNextPaused = false, mFrameTicked = false, mFrameTimersDispatched = false, mFrameLateDispatched = false;
  std::uint64_t mFrameSerial = 0;
  std::shared_ptr<void> mModule; // Declared first so factories/instances die before the DLL.
  std::vector<std::unique_ptr<ScriptActorState>> mActors;
  std::map<std::string, GameObjectId, std::less<>> mSceneObjectHandles;
  std::map<std::string, GameObjectId, std::less<>> mPrefabObjectHandles;
  ScriptRegistry mRegistry;
  std::string mProject;
  ScriptWorld mWorld;
  struct NavigationQuery {
    glm::vec3 start, end;
    float tolerance;
    std::vector<glm::vec3> path;
  };
  std::vector<NavigationQuery> mNavigationCache;
  unsigned mNewNavigationQueries = 0, mNavigationOwners = 0, mNavigationClearanceTests = 0, mNavigationLookaheadTests = 0;
  std::vector<glm::vec3> FindNavigationPath(glm::vec3 start, glm::vec3 end, float tolerance);
  SaveStore mSaveStore;
  ScriptDebugDraw mDebugDraw;
  ScriptEnvironmentOverrides mEnvironmentOverrides;
  ScriptInputState mInput, mFixedInput;
  bool mFixedDispatch = false, mStopping = false;
  std::uint64_t mGeneration = 0, mNextSerial = 0;
  enum class Operation { Spawn, Destroy, Clone, Rename, Active, ComponentEnabled, Tag, Layer, Parent, Prefab };
  struct Command {
    Operation op;
    GameObjectId id;
    std::string text;
    glm::vec3 location{0};
    GameObjectId source;
    bool enabled = false;
    unsigned layer = 0;
    std::optional<glm::vec3> prefabPosition, prefabRotation;
    bool modelAsset = false;
  };
  bool QueueChange(Command command);
  bool QueueScene(std::string_view name, bool incremental = false);
  bool SetPersistent(GameObjectId id, bool persistent);
  void EndScene(bool restoreHostMembership, bool retainPersistent = false);
  void BeginScene(std::vector<ScriptBinding> bindings, bool visibilityPrepared);
  std::string mCurrentScene, mQueuedScene;
  ScriptSceneLoadState mSceneLoadState = ScriptSceneLoadState::Idle;
  bool mIncrementalScene = false;
  float mSceneProgress = 0;
  ScriptScenePreparation mScenePreparation;
  std::map<GameObjectId, double> mDelayedDestroy;
  std::vector<Command> mCommands;
  struct QueuedEvent { GameObjectId target; std::string tag; ScriptEvent message; unsigned hops; };
  std::vector<QueuedEvent> mEvents;
  struct UIInput { UIId id; std::optional<float> sliderFraction; int sliderStep = 0;
    std::optional<UITextAction> textAction; char32_t character = 0; bool extendSelection = false; std::optional<int> dropdownOption; };
  std::vector<UIInput> mUIEvents;
  UIId mSampledUIHover, mDispatchedUIHover;
  void DeliverUIEvent(UIId, std::string_view name, detail::UIInterest, std::optional<ScriptValue> payload = {});
  UIId FindUI(std::string_view key, bool byId) const;
  game_ui::Node* GetUI(UIId id) const;
  bool ApplyUI(UIId id, const detail::UICommand&);
  unsigned mEventHops = 0;
  bool mDispatchingEvents = false;
  std::set<std::tuple<GameObjectId, GameObjectId, bool>> mContacts;
};

} // namespace scripting
