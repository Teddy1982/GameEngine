#include "PhysXBoundaryModel.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "CapsuleModel.h"
#include "ModelSettings.h"
#include "SphereModel.h"
#include "../tools/AABB.h"

#ifdef GAMEENGINE_PHYSX
#include <PxPhysicsAPI.h>
#include "AssimpInstance.h"
#endif

namespace {
float sizeOrDefault(float value) {
  return std::isfinite(value) ? std::max(value, 0.001f) : 1.0f;
}
}

PhysXBoundary PhysXBoundaryModel::getBoundary(const ModelSettings& settings, PhysicsCollider shape) {
  PhysXBoundary result;
  result.shape = shape;
  switch (result.shape) {
    case PhysicsCollider::box: {
      const auto minimum = settings.mManualAabbMinPhysX;
      const auto maximum = settings.mManualAabbMaxPhysX;
      result.center = minimum * 0.5f + maximum * 0.5f;
      const auto half = glm::abs(maximum * 0.5f - minimum * 0.5f);
      result.halfExtents = glm::vec3(sizeOrDefault(half.x), sizeOrDefault(half.y), sizeOrDefault(half.z));
      break;
    }
    case PhysicsCollider::sphere:
      result.center = glm::vec3(settings.BoundingSphereAdjustmentPhysX);
      result.radius = sizeOrDefault(settings.BoundingSphereAdjustmentPhysX.w);
      break;
    case PhysicsCollider::capsule:
      result.center = settings.mCapsuleOffsetPhysX;
      result.radius = sizeOrDefault(settings.mCapsuleDimensionsPhysX.x);
      result.cylinderHeight = sizeOrDefault(settings.mCapsuleDimensionsPhysX.y);
      result.segments = glm::clamp(glm::ivec2(settings.mCapsuleSegmentsPhysX), glm::ivec2(1, 3), glm::ivec2(32, 64));
      break;
  }
  for (int axis = 0; axis < 3; ++axis) {
    if (!std::isfinite(result.center[axis])) {
      result.center[axis] = 0.0f;
    }
  }
  return result;
}

PhysXBoundary PhysXBoundaryModel::getHitZoneBounds(const ModelSettings& settings, PhysicsCollider shape) {
  auto bounds = getBoundary(settings, shape);
  auto minimum = bounds.center - bounds.halfExtents;
  auto maximum = bounds.center + bounds.halfExtents;
  // The coarse test must never discard a hit in a zone outside the authored bounds.
  for (const auto& zone : settings.msPhysXHitZones) {
    if (!std::isfinite(zone.x) || !std::isfinite(zone.y) || !std::isfinite(zone.z) ||
        !std::isfinite(zone.w) || zone.w <= 0.0f) continue;
    const glm::vec3 center(zone);
    if (shape == PhysicsCollider::sphere) {
      bounds.radius = std::max(bounds.radius, glm::length(center - bounds.center) + zone.w);
    } else {
      minimum = glm::min(minimum, center - zone.w);
      maximum = glm::max(maximum, center + zone.w);
    }
  }
  if (shape == PhysicsCollider::box) {
    bounds.center = minimum * 0.5f + maximum * 0.5f;
    bounds.halfExtents = maximum * 0.5f - minimum * 0.5f;
  }
  return bounds;
}

float PhysXBoundaryModel::getScale(float instanceScale) {
  return sizeOrDefault(std::abs(instanceScale));
}

std::vector<PhysXPreviewBoundary> PhysXBoundaryModel::getPreviewBoundaries(const ModelSettings& settings,
    const PhysXPreviewOptions& options, bool fallbackCollider) {
  std::vector<PhysXPreviewBoundary> shapes;
  if (options.box) {
    shapes.push_back({getHitZoneBounds(settings, PhysicsCollider::box), PhysXPreviewOptions::boxColor, true});
  }
  if (options.boxCollider) {
    shapes.push_back({getBoundary(settings, PhysicsCollider::box), PhysXPreviewOptions::boxColliderColor});
  }
  if (options.sphere) {
    shapes.push_back({getHitZoneBounds(settings, PhysicsCollider::sphere), PhysXPreviewOptions::sphereColor});
  }
  if (options.hitZones) {
    for (const auto& sphere : settings.msPhysXHitZones) {
      if (!std::isfinite(sphere.x) || !std::isfinite(sphere.y) || !std::isfinite(sphere.z) ||
          !std::isfinite(sphere.w) || sphere.w <= 0.0f) continue;
      PhysXBoundary zone;
      zone.shape = PhysicsCollider::sphere;
      zone.center = glm::vec3(sphere);
      zone.radius = sphere.w;
      shapes.push_back({zone, PhysXPreviewOptions::hitZoneColor});
    }
  }
  if (options.capsule) {
    shapes.push_back({getBoundary(settings, PhysicsCollider::capsule), PhysXPreviewOptions::capsuleColor});
  }
  if (fallbackCollider && shapes.empty()) {
    const auto collider = settings.isPhysX.collider;
    shapes.push_back({getBoundary(settings, collider), collider == PhysicsCollider::box ?
        PhysXPreviewOptions::boxColliderColor : PhysXPreviewOptions::capsuleColor});
  }
  return shapes;
}

PhysXBoundary PhysXBoundaryModel::makeWorldAlignedBox(PhysXBoundary box, const glm::vec3& rotation) {
  const glm::quat orientation(glm::radians(rotation));
  const auto axes = glm::mat3_cast(orientation);
  box.center = orientation * box.center;
  box.halfExtents = glm::abs(axes[0]) * box.halfExtents.x + glm::abs(axes[1]) * box.halfExtents.y +
      glm::abs(axes[2]) * box.halfExtents.z;
  return box;
}

#ifdef GAMEENGINE_PHYSX
PhysXPreviewOverlaps PhysXBoundaryModel::findPreviewOverlaps(const std::vector<std::shared_ptr<AssimpInstance>>& instances,
    const PhysXPreviewOptions& options, bool fallbackCollider) {
  using namespace physx;
  const auto toPx = [](const glm::vec3& v) { return PxVec3(v.x, v.y, v.z); };
  struct Shape {
    std::size_t previewIndex;
    PxGeometryHolder geometry;
    PxTransform pose{PxIdentity};
    PxBounds3 bounds;
  };
  struct InstanceShapes {
    int id;
    PxBounds3 bounds = PxBounds3::empty();
    std::vector<Shape> shapes;
  };

  std::vector<InstanceShapes> candidates;
  for (const auto& instance : instances) {
    if (!instance || instance->getInstanceIndexPosition() <= 0 || !instance->getModel()) continue;
    const auto& model = instance->getModel()->getModelSettings();
    const auto settings = instance->getInstanceSettings();
    const auto rotation = model.isPhysX.colliderRotation(settings.isWorldRotation);
    const glm::quat orientation(glm::radians(rotation));
    const float scale = getScale(settings.isScale);
    InstanceShapes candidate{instance->getInstanceIndexPosition()};
    const auto boundaries = getPreviewBoundaries(model, options, fallbackCollider);
    for (std::size_t index = 0; index < boundaries.size(); ++index) {
      const auto& [boundary, color, worldAligned] = boundaries[index];
      Shape shape{index};
      switch (boundary.shape) {
        case PhysicsCollider::box: {
          const auto box = worldAligned ? makeWorldAlignedBox(boundary, rotation) : boundary;
          shape.geometry.storeAny(PxBoxGeometry(toPx(box.halfExtents * scale)));
          if (!worldAligned) shape.pose.q = PxQuat(orientation.x, orientation.y, orientation.z, orientation.w);
          const auto center = worldAligned ? box.center : orientation * box.center;
          shape.pose.p = toPx(settings.isWorldPosition + center * scale);
          break;
        }
        case PhysicsCollider::sphere:
          shape.geometry.storeAny(PxSphereGeometry(boundary.radius * scale));
          shape.pose.p = toPx(settings.isWorldPosition + orientation * (boundary.center * scale));
          break;
        case PhysicsCollider::capsule:
          shape.geometry.storeAny(PxCapsuleGeometry(boundary.radius * scale, boundary.cylinderHeight * 0.5f * scale));
          shape.pose.p = toPx(settings.isWorldPosition + orientation * (boundary.center * scale));
          shape.pose.q = PxQuat(orientation.x, orientation.y, orientation.z, orientation.w) *
              PxQuat(PxHalfPi, PxVec3(0.0f, 0.0f, 1.0f));
          break;
      }
      if (!shape.pose.isValid() || !PxGeometryQuery::computeGeomBounds(shape.bounds, shape.geometry.any(), shape.pose) ||
          !shape.bounds.isValid()) continue;
      candidate.bounds.include(shape.bounds);
      candidate.shapes.push_back(shape);
    }
    if (!candidate.shapes.empty()) candidates.push_back(std::move(candidate));
  }

  std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
    return a.bounds.minimum.x < b.bounds.minimum.x;
  });
  PhysXPreviewOverlaps result;
  for (std::size_t i = 0; i < candidates.size(); ++i) {
    const auto& a = candidates[i];
    for (std::size_t j = i + 1; j < candidates.size() && candidates[j].bounds.minimum.x <= a.bounds.maximum.x; ++j) {
      const auto& b = candidates[j];
      if (!a.bounds.intersects(b.bounds)) continue;
      bool pairOverlaps = false;
      for (const auto& lhs : a.shapes) {
        for (const auto& rhs : b.shapes) {
          if (!lhs.bounds.intersects(rhs.bounds) || !PxGeometryQuery::overlap(lhs.geometry.any(), lhs.pose,
                                                                            rhs.geometry.any(), rhs.pose)) continue;
          result.shapesByInstance[a.id].insert(lhs.previewIndex);
          result.shapesByInstance[b.id].insert(rhs.previewIndex);
          pairOverlaps = true;
        }
      }
      if (pairOverlaps) ++result.pairCount;
    }
  }
  return result;
}
#endif

VkLineMesh PhysXBoundaryModel::createMesh(const PhysXBoundary& boundary, const glm::vec3& position,
                                          const glm::vec3& rotation, float scale, const glm::vec3& color) {
  VkLineMesh mesh;
  switch (boundary.shape) {
    case PhysicsCollider::box: {
      AABB box;
      box.create(-boundary.halfExtents);
      box.addPoint(boundary.halfExtents);
      mesh = *box.getAABBLines(color);
      break;
    }
    case PhysicsCollider::sphere: {
      SphereModel sphere(boundary.radius, 8, 16, color);
      mesh = sphere.getVertexData();
      break;
    }
    case PhysicsCollider::capsule: {
      CapsuleModel capsule;
      mesh = capsule.createCapsuleLineMesh(glm::vec3(0.0f),
          glm::vec2(boundary.radius, boundary.cylinderHeight), boundary.segments, color);
      break;
    }
  }
  const glm::quat orientation(glm::radians(rotation));
  for (auto& vertex : mesh.vertices) {
    vertex.position = glm::vec4(position + orientation *
        ((glm::vec3(vertex.position) + boundary.center) * scale), 1.0f);
  }
  return mesh;
}
