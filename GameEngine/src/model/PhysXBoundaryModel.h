#pragma once

#include <memory>
#include <set>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

#include "PhysXSettings.h"
#include "../vulkan/VkRenderData.h"

struct ModelSettings;
class AssimpInstance;

struct PhysXBoundary {
  PhysicsCollider shape = PhysicsCollider::box;
  glm::vec3 center{0.0f};
  glm::vec3 halfExtents{0.5f};
  float radius = 0.5f;
  float cylinderHeight = 1.0f;
  glm::ivec2 segments{12, 24};
};

struct PhysXPreviewBoundary {
  PhysXBoundary boundary;
  glm::vec3 color;
  bool worldAligned = false; // Only the coarse hit-zone AABB, not the box collider.
};

struct PhysXPreviewOverlaps {
  // Shape indices refer to getPreviewBoundaries() with the same options.
  std::unordered_map<int, std::set<std::size_t>> shapesByInstance;
  std::size_t pairCount = 0;
};

class PhysXBoundaryModel {
public:
  static PhysXBoundary getBoundary(const ModelSettings& settings, PhysicsCollider shape);
  static PhysXBoundary getHitZoneBounds(const ModelSettings& settings, PhysicsCollider shape);
  static float getScale(float instanceScale);
  static std::vector<PhysXPreviewBoundary> getPreviewBoundaries(const ModelSettings& settings,
      const PhysXPreviewOptions& options, bool fallbackCollider);
  static PhysXBoundary makeWorldAlignedBox(PhysXBoundary box, const glm::vec3& rotation);
#ifdef GAMEENGINE_PHYSX
  static PhysXPreviewOverlaps findPreviewOverlaps(const std::vector<std::shared_ptr<AssimpInstance>>& instances,
      const PhysXPreviewOptions& options, bool fallbackCollider);
#endif
  VkLineMesh createMesh(const PhysXBoundary& boundary, const glm::vec3& position,
                        const glm::vec3& rotation, float scale, const glm::vec3& color);
};
