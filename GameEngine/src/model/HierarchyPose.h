#pragma once

#include "../scripting/ScriptTypes.h"

namespace hierarchy_pose {

struct HierarchyPose {
  glm::vec3 position;
  glm::quat rotation;
  float scale;
};

inline bool ValidPose(const scripting::ScriptObjectTransform& p) {
  return scripting::IsFinite(p.position) && scripting::IsFinite(p.rotation) && std::isfinite(p.scale) && p.scale > 0;
}
inline HierarchyPose AsPose(const scripting::ScriptObjectTransform& p) {
  return {p.position, glm::quat(glm::radians(p.rotation)), p.scale};
}
inline scripting::ScriptObjectTransform AsTransform(const HierarchyPose& p) {
  return {p.position, scripting::detail::EulerDegrees(glm::mat3_cast(p.rotation)), p.scale};
}
inline HierarchyPose RelativePose(const HierarchyPose& parent, const HierarchyPose& world) {
  const auto inverse = glm::conjugate(parent.rotation);
  return {inverse * (world.position - parent.position) / parent.scale,
          glm::normalize(inverse * world.rotation), world.scale / parent.scale};
}
inline HierarchyPose ComposePose(const HierarchyPose& parent, const HierarchyPose& local) {
  return {parent.position + parent.rotation * (local.position * parent.scale),
          glm::normalize(parent.rotation * local.rotation), parent.scale * local.scale};
}

} // namespace hierarchy_pose
