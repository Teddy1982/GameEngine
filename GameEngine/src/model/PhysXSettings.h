#pragma once

#include <glm/glm.hpp>

enum class PhysicsBodyType { none, staticBody, dynamicBody, kinematicBody };
enum class PhysicsCollider { box, sphere, capsule };

enum class PhysicsShapeRole { simulation, sceneQuery, trigger };

struct PhysXSettings {
  PhysicsBodyType type = PhysicsBodyType::none;
  bool enabled = true; // Preserve actors and hit zones in existing scenes.
  bool collideWithLevel = true;
  PhysicsCollider collider = PhysicsCollider::capsule;
  PhysicsShapeRole role = PhysicsShapeRole::simulation;

  bool hasSimulationShape() const { return enabled && role == PhysicsShapeRole::simulation && type != PhysicsBodyType::none; }
  bool usesPrimaryShape() const { return enabled && (hasSimulationShape() || role != PhysicsShapeRole::simulation); }
  PhysicsBodyType simulationBodyType() const { return hasSimulationShape() ? type : PhysicsBodyType::none; }
  glm::vec3 colliderRotation(glm::vec3 rotation) const {
    // Dynamic capsules stay upright for character movement; boxes follow all axes.
    if (simulationBodyType() == PhysicsBodyType::dynamicBody && collider == PhysicsCollider::capsule) {
      return {0.0f, rotation.y, 0.0f};
    }
    return rotation;
  }
  bool operator==(const PhysXSettings&) const = default;
};

