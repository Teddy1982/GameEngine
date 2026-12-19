#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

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

class PhysXWorld {
public:
  PhysXWorld();
  ~PhysXWorld();

  void update(const std::vector<std::shared_ptr<AssimpInstance>>& instances, float deltaTime, bool playing, bool gravityEnabled);
  void setLevelGeometry(std::vector<glm::vec3> vertices, std::vector<std::uint32_t> indices);
  void clear(bool restoreTransforms = false);
  bool drivesTransform(const AssimpInstance* instance) const;
  std::set<std::pair<int, int>> getInstanceContacts() const;
  // Ordered (trigger instance, other instance). Other index 0 denotes the level.
  std::set<std::pair<int, int>> getTriggerOverlaps() const;
  bool hasLevelContact(const AssimpInstance* instance) const;
  bool hasWallContact(const AssimpInstance* instance, float minGroundNormalY) const;
  std::vector<std::array<glm::vec3, 3>> getContactTriangles() const;
  std::optional<PhysXLevelHit> groundBelow(const AssimpInstance* instance) const;
  std::optional<PhysXLevelHit> raycastLevel(const glm::vec3& origin, float distance) const;
  std::optional<PhysXSceneQueryHit> raycastSceneShapes(const glm::vec3& origin, const glm::vec3& direction,
                                                       float distance, const AssimpInstance* ignore = nullptr) const;
  // No value for an unobstructed ray; -1 for a blocker without a level material.
  std::optional<int> traceAudioPath(const glm::vec3& listener, const glm::vec3& source,
                                   const AssimpInstance* emitter, const AssimpInstance* listenerBody) const;
  bool isAudioPathBlocked(const glm::vec3& listener, const glm::vec3& source,
                          const AssimpInstance* emitter, const AssimpInstance* listenerBody) const;
  std::optional<PhysXHitZoneHit> raycastHitZones(const glm::vec3& origin, const glm::vec3& direction,
                                               float distance, const AssimpInstance* ignore = nullptr) const;

private:
  struct State;
  std::unique_ptr<State> mState;
#ifdef GAMEENGINE_PHYSX
  std::vector<glm::vec3> mLevelVertices;
  std::vector<std::uint32_t> mLevelIndices;
  bool mLevelGeometryChanged = false;
#endif
};

