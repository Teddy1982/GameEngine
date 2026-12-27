#pragma once

#include <array>
#include <functional>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include "../scripting/LayerCollisionMatrix.h"

class AssimpInstance;

struct PhysXLevelHit {
  glm::vec3 position;
  glm::vec3 normal;
  int triangleIndex;
};

struct PhysXSceneQueryHit {
  std::shared_ptr<AssimpInstance> instance;
  glm::vec3 position;
  glm::vec3 normal;
  float distance;
};

struct PhysXHitZoneHit {
  std::shared_ptr<AssimpInstance> instance;
  std::size_t zoneIndex;
  glm::vec3 position;
  float distance;
};

// Engine-only handoff. No PhysX pointers and no strong scene ownership in the queue.
// Contact data is oriented toward first; first owns the trigger for a trigger pair.
struct PhysXScriptContact {
  std::weak_ptr<AssimpInstance> first, second;
  scripting::ScriptContactPhase phase;
  bool trigger = false, firstIsLevel = false, secondIsLevel = false;
  scripting::ScriptCollision collision;
};

class PhysXWorld {
public:
  PhysXWorld();
  ~PhysXWorld();

  void update(const std::vector<std::shared_ptr<AssimpInstance>>& instances, float deltaTime, bool playing, bool gravityEnabled,
              const std::function<void(float)>& beforeSubstep = {});
  // Prepare an inactive level actor on this world. No change to queries until activation.
  struct PreparedLevel;
  std::shared_ptr<const PreparedLevel> prepareLevel(const std::vector<glm::vec3>& vertices,
      const std::vector<std::uint32_t>& indices);
  void activateLevel(std::shared_ptr<const PreparedLevel> level);
  void setLevelGeometry(std::vector<glm::vec3> vertices, std::vector<std::uint32_t> indices);
  void clear(bool restoreTransforms = false);
  // Play scene commit only, outside simulation. Keep existing actors for retained active owners,
  // discard outgoing pairs/notifications, and optionally switch to the prepared level.
  void replacePlayScene(std::span<const AssimpInstance* const> retained,
                        std::shared_ptr<const PreparedLevel> level);
  // Game thread, before update. View/Edit use the default all-enabled policy.
  void setLayerCollisions(const scripting::LayerCollisionMatrix& policy) { mLayerCollisions = policy; }
  std::optional<glm::vec3> getScriptVelocity(const AssimpInstance& instance) const;
  bool setScriptVelocity(AssimpInstance& instance, glm::vec3 value);
  bool addScriptForce(AssimpInstance& instance, glm::vec3 value);
  // Game thread only, outside simulate/fetchResults. Never changes authored ModelSettings.
  std::optional<scripting::ScriptBodyState> getScriptBodyState(const AssimpInstance& instance) const;
  bool applyScriptBodyCommand(AssimpInstance& instance, const scripting::detail::BodyCommand& command);
  bool isScriptCollisionEnabled(const AssimpInstance& instance) const;
  bool isScriptGrounded(const AssimpInstance& instance, float maxSlopeDegrees) const;
  bool supportsScriptNavigation(const AssimpInstance& instance) const;
  void setScriptNavigationOwnership(AssimpInstance& instance, bool owned) noexcept;
  bool supportsScriptNavigationTurning(AssimpInstance& instance) const;
  std::optional<float> scriptNavigationObstacleDistance(const AssimpInstance& instance, glm::vec3 to) const;
  bool isScriptNavigationSegmentClear(AssimpInstance& instance, glm::vec3 from, glm::vec3 to, bool turning = false) const;
  bool tryMoveScriptNavigation(AssimpInstance& instance, glm::vec3 position, std::optional<float> yaw);
  std::vector<scripting::ScriptPhysicsHit> queryGameplay(const scripting::detail::PhysicsQuery& query,
      const scripting::ScriptPhysicsFilter& filter, const std::function<scripting::GameObjectId(const void*)>& resolve) const;
  bool drivesTransform(const AssimpInstance* instance) const;
  std::set<std::pair<int, int>> getInstanceContacts() const;
  // Ordered (trigger instance, other instance). Other index 0 denotes the level.
  std::set<std::pair<int, int>> getTriggerOverlaps() const;
  bool hasLevelContact(const AssimpInstance* instance) const;
  void beginScriptContactDelivery(); // Publish existing pairs as Enter when entering Play from View.
  std::vector<PhysXScriptContact> takeScriptContacts(); // Game thread, after fetchResults.
  bool hasWallContact(const AssimpInstance* instance, float minGroundNormalY) const;
  std::vector<std::array<glm::vec3, 3>> getContactTriangles() const;
  std::optional<PhysXLevelHit> groundBelow(const AssimpInstance* instance) const;
  std::optional<PhysXLevelHit> raycastLevel(const glm::vec3& origin, float distance) const;
  std::optional<PhysXSceneQueryHit> raycastSceneShapes(const glm::vec3& origin, const glm::vec3& direction,
                                                       float distance, const AssimpInstance* ignore = nullptr) const;
  std::optional<PhysXSceneQueryHit> raycastGameplayLayers(const glm::vec3& origin, const glm::vec3& direction,
                                                          float distance, scripting::LayerMask layers,
                                                          const AssimpInstance* ignore) const;
  // No value for an unobstructed ray; -1 for a blocker without a level material.
  std::optional<int> traceAudioPath(const glm::vec3& listener, const glm::vec3& source,
                                   const AssimpInstance* emitter, const AssimpInstance* listenerBody) const;
  bool isAudioPathBlocked(const glm::vec3& listener, const glm::vec3& source,
                          const AssimpInstance* emitter, const AssimpInstance* listenerBody) const;
  std::optional<PhysXHitZoneHit> raycastHitZones(const glm::vec3& origin, const glm::vec3& direction,
                                               float distance, const AssimpInstance* ignore = nullptr) const;

private:
  struct State;
  std::shared_ptr<State> mState;
  std::shared_ptr<const PreparedLevel> mActivePreparedLevel;
  scripting::LayerCollisionMatrix mLayerCollisions;
#ifdef GAMEENGINE_PHYSX
  std::vector<glm::vec3> mLevelVertices;
  std::vector<std::uint32_t> mLevelIndices;
  bool mLevelGeometryChanged = false;
#endif
};

