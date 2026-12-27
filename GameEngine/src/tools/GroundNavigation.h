#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <vector>
#include <glm/glm.hpp>

namespace navigation {

// Authored defaults for the script-owned follower, independent of legacy AI.
struct FollowerSettings {
  float speed = 3.0f;
  float stoppingDistance = 0.05f;
  float acceleration = 0.0f; // Zero preserves immediate target speed.
  float deceleration = 0.0f; // Zero preserves the original approach.
  float turnSpeed = 0.0f; // Degrees per scaled second; zero preserves fixed orientation.

  static bool ValidSpeed(float value) { return std::isfinite(value) && value > 0 && value <= 20; }
  static bool ValidStoppingDistance(float value) { return std::isfinite(value) && value >= 0 && value <= 10; }
  static bool ValidAcceleration(float value) { return value == 0 || (value >= 1 && value <= 100); }
  static bool ValidDeceleration(float value) { return ValidAcceleration(value); }
  static bool ValidTurnSpeed(float value) { return value == 0 || (value >= 1 && value <= 720); }
  bool IsValid() const {
    return ValidSpeed(speed) && ValidStoppingDistance(stoppingDistance) &&
        ValidAcceleration(acceleration) && ValidDeceleration(deceleration) && ValidTurnSpeed(turnSpeed);
  }
  bool operator==(const FollowerSettings&) const = default;
};

/// CPU-only surface graph. Replace on level rebuild; do not mutate during a query.
class GroundNavigation {
public:
  using Face = std::array<glm::vec3, 3>;
  static constexpr std::size_t MaxFaces = 32768;
  static constexpr std::size_t MaxVisited = 4096;
  static constexpr std::size_t MaxWaypoints = 256;

  /// Replaces the graph. Returns false (and leaves it empty) if limits/config are invalid.
  bool Rebuild(std::span<const Face> faces, float maxSlopeDegrees);
  void Clear() noexcept { mFaces.clear(); mPortals.clear(); }

  /// Vertically projects both endpoints and returns surface waypoints, or an empty result.
  std::vector<glm::vec3> FindPath(glm::vec3 start, glm::vec3 end, float maxVerticalDistance) const;

  // Ground-space endpoints and actor-origin Y offset. Nullopt aborts the search
  // (e.g. exhausted external query budget), false rejects just the segment.
  using SegmentCheck = std::function<std::optional<bool>(glm::vec3, glm::vec3, double)>;
  std::vector<glm::vec3> FindClearPath(glm::vec3 start, glm::vec3 end, float maxVerticalDistance,
                                       const SegmentCheck& check) const;
  std::vector<glm::vec3> FindLocalDetour(glm::vec3 start, glm::vec3 end, float maxVerticalDistance,
                                        const SegmentCheck& check) const;

private:
  struct Portal { glm::vec3 point; std::array<int, 2> faces; };
  struct Triangle {
    Face points;
    glm::dvec3 center;
    std::array<int, 3> neighbors{-1, -1, -1};
    std::array<int, 3> portals{-1, -1, -1};
  };
  struct Projection { int face = -1; glm::vec3 point{}; };
  Projection Project(glm::vec3 position, float maxVerticalDistance) const;
  std::vector<Triangle> mFaces;
  std::vector<Portal> mPortals;
};

} // namespace navigation
