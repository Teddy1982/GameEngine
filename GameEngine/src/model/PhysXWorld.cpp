#include "PhysXWorld.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

#include <glm/gtc/quaternion.hpp>

#include "AssimpInstance.h"
#include "PhysXBoundaryModel.h"
#include "../tools/Logger.h"

#ifdef GAMEENGINE_PHYSX
#include <PxPhysicsAPI.h>
#include <cooking/PxCooking.h>
#include <extensions/PxShapeExt.h>

namespace {
using namespace physx;

PxVec3 toPx(const glm::vec3& value) {
  return PxVec3(value.x, value.y, value.z);
}

PxQuat toPxRotation(const glm::vec3& degrees) {
  const glm::quat rotation(glm::radians(degrees));
  return PxQuat(rotation.x, rotation.y, rotation.z, rotation.w);
}

PxTransform getPose(AssimpInstance& instance) {
  return PxTransform(toPx(instance.getWorldPosition()), toPxRotation(instance.getRotation()));
}

struct InstanceTransform {
  glm::vec3 position;
  glm::vec3 rotation;
};

float positive(float value) {
  return std::isfinite(value) ? std::max(value, 0.001f) : 1.0f;
}

void updateCharacter(AssimpInstance& instance, PxRigidDynamic& actor, const PhysXSettings& settings, float step) {
  instance.updateInstanceSpeed(step);
  const glm::vec3 movement = instance.getRequestedMovementDelta(step) / step;
  const PxVec3 currentVelocity = actor.getLinearVelocity();
  const PxVec3 velocity(movement.x, currentVelocity.y, movement.z);
  if (!instance.scriptOwnsVelocity && velocity.isFinite() && velocity != currentVelocity) {
    actor.setLinearVelocity(velocity);
  }

  // Keep the legacy authored-heading controller unless a script explicitly gives a box angular motion.
  if (instance.scriptPhysicsRotation) return;
  auto heading = instance.getRotation();
  if (settings.collider == PhysicsCollider::capsule) heading.x = heading.z = 0;
  const auto rotation = toPxRotation(heading);
  const auto currentPose = actor.getGlobalPose();
  if (rotation.isUnit() && std::abs(rotation.dot(currentPose.q)) < 0.999999f) {
    actor.setGlobalPose(PxTransform(currentPose.p, rotation));
  }
}

glm::vec3 fromPx(const PxVec3& value) {
  return glm::vec3(value.x, value.y, value.z);
}

constexpr PxU32 levelQuery = 1;
constexpr PxU32 hitZoneQuery = 2;
constexpr PxU32 primaryShapeQuery = 4;
constexpr PxU32 audioShapeQuery = 8;
constexpr PxU32 gameplayShapeQuery = 16;
constexpr PxU32 gameplayTriggerQuery = 32;
constexpr PxU32 levelShape = 1;
constexpr PxU32 ignoreLevel = 2;

// Only solid geometry blocks a kinematic navigation move. Triggers, hit zones,
// query-only shapes and temporarily disabled simulation shapes do not.
class NavigationSweepFilter final : public PxQueryFilterCallback {
public:
  explicit NavigationSweepFilter(const PxRigidActor* self) : mSelf(self) {}
  PxQueryHitType::Enum preFilter(const PxFilterData&, const PxShape* shape, const PxRigidActor* actor,
                                PxHitFlags&) override {
    return actor != mSelf && shape->getFlags().isSet(PxShapeFlag::eSIMULATION_SHAPE)
        ? PxQueryHitType::eBLOCK : PxQueryHitType::eNONE;
  }
  PxQueryHitType::Enum postFilter(const PxFilterData&, const PxQueryHit&, const PxShape*, const PxRigidActor*) override {
    return PxQueryHitType::eNONE;
  }
private:
  const PxRigidActor* mSelf;
};

bool navigationSweepClear(PxScene& scene, const PxRigidActor& actor, const PxGeometry& geometry,
                          const PxTransform& shapePose, const PxVec3& displacement, float distance, bool checkStationary) {
  if (!shapePose.isValid()) return false;
  PxQueryFilterData data(PxQueryFlag::eSTATIC | PxQueryFlag::eDYNAMIC | PxQueryFlag::ePREFILTER);
  NavigationSweepFilter filter(&actor);
  if (distance <= 1e-6f) {
    if (!checkStationary) return true;
    data.flags |= PxQueryFlag::eANY_HIT;
    PxOverlapBuffer hit;
    return !scene.overlap(geometry, shapePose, hit, data, &filter);
  }
  PxSweepBuffer hit;
  return !scene.sweep(geometry, shapePose, displacement / distance,
      distance + 1e-4f, hit, PxHitFlag::eDEFAULT | PxHitFlag::ePRECISE_SWEEP, data, &filter);
}

// Enclose a single upright primary shape at the midpoint yaw of the step.
// Bound each axis over the entire angular interval, not just its endpoints.
// Vertical bounds do not change under yaw. The full-yaw bound is used when a
// checked route does not yet know the heading at each segment.
bool navigationTurnClear(PxScene& scene, const PxRigidActor& actor, const PxShape& shape,
                         const PxTransform& start, const PxVec3& displacement, float distance, float angle,
                         bool allHeadings) {
  const auto localPose = shape.getLocalPose();
  const auto& geometry = shape.getGeometry();
  PxVec3 extents;
  float radius;
  switch (geometry.getType()) {
    case PxGeometryType::eBOX:
      extents = static_cast<const PxBoxGeometry&>(geometry).halfExtents;
      radius = std::hypot(extents.x, extents.z);
      break;
    case PxGeometryType::eSPHERE:
      radius = static_cast<const PxSphereGeometry&>(geometry).radius;
      extents = PxVec3(radius);
      break;
    case PxGeometryType::eCAPSULE: {
      const auto& capsule = static_cast<const PxCapsuleGeometry&>(geometry);
      radius = capsule.radius;
      extents = PxVec3(radius, radius + capsule.halfHeight, radius);
      break;
    }
    default: return false;
  }
  radius += std::hypot(localPose.p.x, localPose.p.z);
  PxTransform pose = start * PxTransform(localPose.p);
  if (allHeadings) {
    extents.x = extents.z = radius;
    pose.p = start.p + PxVec3(0, localPose.p.y, 0);
  } else {
    const PxQuat midpoint = start.q * PxQuat(angle * 0.5f, PxVec3(0, 1, 0));
    const double halfAngle = std::abs(double(angle)) * 0.5;
    if (geometry.getType() == PxGeometryType::eBOX) {
      // On [0, pi/2], a*cos(t) + b*sin(t) peaks at atan2(b,a),
      // which may be inside the interval rather than at its endpoint.
      const auto axisBound = [halfAngle](double along, double across) {
        const double t = std::min(halfAngle, std::atan2(across, along));
        return along * std::cos(t) + across * std::sin(t);
      };
      const float x = extents.x, z = extents.z;
      extents.x = static_cast<float>(axisBound(x, z));
      extents.z = static_cast<float>(axisBound(z, x));
    }
    // Bound the offset center's arc relative to its midpoint independently.
    const double sine = std::sin(halfAngle);
    const double oneMinusCos = 2 * std::pow(std::sin(halfAngle * 0.5), 2);
    const double x = std::abs(double(localPose.p.x)), z = std::abs(double(localPose.p.z));
    extents.x += static_cast<float>(x * oneMinusCos + z * sine);
    extents.z += static_cast<float>(z * oneMinusCos + x * sine);
    pose = PxTransform(start.p + midpoint.rotate(localPose.p), midpoint);
  }
  extents.x += 1e-4f;
  extents.z += 1e-4f;
  const PxBoxGeometry envelope(extents);
  return envelope.isValid() && navigationSweepClear(scene, actor, envelope, pose, displacement, distance, true);
}

bool yawInvariant(const PxShape& shape) {
  const auto type = shape.getGeometry().getType();
  const auto center = shape.getLocalPose().p;
  return type != PxGeometryType::eBOX && center.x == 0 && center.z == 0;
}

class RayFilter : public PxQueryFilterCallback {
public:
  explicit RayFilter(PxU32 mask, const AssimpInstance* ignore = nullptr, const AssimpInstance* ignore2 = nullptr,
                     scripting::LayerMask layers = ~scripting::LayerMask(0))
      : mask(mask), ignore(ignore), ignore2(ignore2), layers(layers) {}
  PxQueryHitType::Enum preFilter(const PxFilterData&, const PxShape* shape, const PxRigidActor* actor,
                                PxHitFlags&) override {
    const auto data = shape->getQueryFilterData();
    return (data.word0 & mask) && (!(mask & gameplayShapeQuery) || (data.word2 & layers)) &&
        (!ignore || actor->userData != ignore) &&
        (!ignore2 || actor->userData != ignore2)
        ? PxQueryHitType::eBLOCK : PxQueryHitType::eNONE;
  }
  PxQueryHitType::Enum postFilter(const PxFilterData&, const PxQueryHit&, const PxShape*, const PxRigidActor*) override {
    return PxQueryHitType::eNONE;
  }
private:
  PxU32 mask;
  const AssimpInstance* ignore;
  const AssimpInstance* ignore2;
  scripting::LayerMask layers;
};

PxFilterFlags contactFilter(PxFilterObjectAttributes attributes0, PxFilterData data0,
                            PxFilterObjectAttributes attributes1, PxFilterData data1,
                            PxPairFlags& flags, const void* block, PxU32 size) {
  if (((data0.word0 & levelShape) && (data1.word0 & ignoreLevel)) ||
      ((data1.word0 & levelShape) && (data0.word0 & ignoreLevel))) return PxFilterFlag::eSUPPRESS;
  // word1 is the engine layer bit and word2 is its disabled-pair row.
  // The level actor has neither; its existing collideWithLevel policy wins.
  if ((data0.word1 & data1.word2) || (data1.word1 & data0.word2)) return PxFilterFlag::eSUPPRESS;
  const bool trigger0 = PxFilterObjectIsTrigger(attributes0);
  const bool trigger1 = PxFilterObjectIsTrigger(attributes1);
  if (trigger0 && trigger1) return PxFilterFlag::eSUPPRESS;
  if (trigger0 || trigger1) {
    flags = PxPairFlag::eTRIGGER_DEFAULT;
    return PxFilterFlag::eDEFAULT;
  }
  // Keep the original kinematic filtering for physical contacts. Only trigger
  // pairs need the extra static/kinematic and kinematic/kinematic broadphase pairs.
  const bool kinematic0 = PxFilterObjectIsKinematic(attributes0);
  const bool kinematic1 = PxFilterObjectIsKinematic(attributes1);
  if ((kinematic0 && (kinematic1 || PxGetFilterObjectType(attributes1) == PxFilterObjectType::eRIGID_STATIC)) ||
      (kinematic1 && PxGetFilterObjectType(attributes0) == PxFilterObjectType::eRIGID_STATIC)) return PxFilterFlag::eSUPPRESS;
  // The PhysX default shader uses the other words for groups/masks. Preserve
  // the previous inputs rather than letting it interpret our project policy.
  const auto result = PxDefaultSimulationFilterShader(attributes0, PxFilterData(data0.word0, 0, 0, 0),
      attributes1, PxFilterData(data1.word0, 0, 0, 0), flags, block, size);
  flags |= PxPairFlag::eDETECT_CCD_CONTACT | PxPairFlag::eNOTIFY_TOUCH_FOUND |
           PxPairFlag::eNOTIFY_TOUCH_PERSISTS | PxPairFlag::eNOTIFY_TOUCH_LOST |
           PxPairFlag::eNOTIFY_CONTACT_POINTS | PxPairFlag::eNOTIFY_TOUCH_CCD | PxPairFlag::ePRE_SOLVER_VELOCITY;
  return result;
}

using scripting::ScriptColliderKind;
using scripting::ScriptContactPhase;

ScriptColliderKind colliderKind(const PxShape& shape) {
  switch (shape.getGeometry().getType()) {
    case PxGeometryType::eBOX: return ScriptColliderKind::Box;
    case PxGeometryType::eSPHERE: return ScriptColliderKind::Sphere;
    case PxGeometryType::eCAPSULE: return ScriptColliderKind::Capsule;
    case PxGeometryType::eTRIANGLEMESH: return ScriptColliderKind::TriangleMesh;
    default: return ScriptColliderKind::Unknown;
  }
}

class ContactListener : public PxSimulationEventCallback {
  struct Identity { std::weak_ptr<AssimpInstance> instance; bool level; };
  // Actor pairs are sufficient here: each body/level has one simulation or
  // trigger shape; all additional hit zones are query-only.
  struct PairKey {
    const PxActor* first;
    const PxActor* second;
    bool trigger;
    bool operator<(const PairKey& b) const {
      const std::less<const PxActor*> less;
      if (first != b.first) return less(first, b.first);
      if (second != b.second) return less(second, b.second);
      return trigger < b.trigger;
    }
  };
  struct Touch {
    PhysXScriptContact record;
    bool entered = true;
    bool ccdOnly = false;
  };
  std::map<const PxActor*, Identity> identities;
  std::map<PairKey, Touch> touching;
  std::vector<PhysXScriptContact> scriptEvents;
  bool stepped = false;

  static PhysXScriptContact withoutSample(PhysXScriptContact event, ScriptContactPhase phase) {
    event.phase = phase;
    event.collision.position.reset();
    event.collision.normal.reset();
    event.collision.relativeVelocity.reset();
    event.collision.impulse.reset();
    return event;
  }
  void lose(std::map<PairKey, Touch>::iterator it, bool notify = true) {
    if (notify) scriptEvents.push_back(withoutSample(it->second.record, ScriptContactPhase::Exit));
    touching.erase(it);
  }
  void lose(const PairKey& key) {
    if (const auto it = touching.find(key); it != touching.end()) lose(it);
  }
  void report(const PairKey& key, const scripting::ScriptCollision& sample, bool confirmed) {
    if (const auto it = touching.find(key); it != touching.end()) {
      it->second.record.collision = sample;
      if (confirmed) it->second.ccdOnly = false;
      return;
    }
    const auto a = identities.find(key.first), b = identities.find(key.second);
    if (a == identities.end() || b == identities.end() || (a->second.level && b->second.level)) return;
    PhysXScriptContact event{a->second.instance, b->second.instance, ScriptContactPhase::Enter,
        key.trigger, a->second.level, b->second.level, sample};
    touching.emplace(key, Touch{event, true, !confirmed});
    scriptEvents.push_back(std::move(event));
  }

  void reportCollisions(const PxContactPairHeader& header, const PxContactPair* pairs, PxU32 count) {
    const auto* first = header.actors[0];
    const auto* second = header.actors[1];
    const bool swapped = std::less<const PxActor*>{}(second, first);
    const PairKey key{swapped ? second : first, swapped ? first : second, false};
    std::optional<PxContactPairExtraDataIterator> extra;
    if (header.extraDataStream && header.extraDataStreamSize) extra.emplace(header.extraDataStream, header.extraDataStreamSize);
    auto next = extra;
    bool hasNext = next && next->nextItemSet();
    bool hasVelocity = false;
    for (PxU32 i = 0; i < count; ++i) {
      while (hasNext && next->contactPairIndex <= i) {
        extra = next;
        hasVelocity = extra->preSolverVelocity != nullptr;
        hasNext = next->nextItemSet();
      }
      const auto& pair = pairs[i];
      if (pair.events & PxPairFlag::eNOTIFY_TOUCH_LOST) lose(key);
      if (pair.flags & (PxContactPairFlag::eREMOVED_SHAPE_0 | PxContactPairFlag::eREMOVED_SHAPE_1)) continue;
      const bool confirmed = pair.events.isSet(PxPairFlag::eNOTIFY_TOUCH_FOUND) || pair.events.isSet(PxPairFlag::eNOTIFY_TOUCH_PERSISTS);
      if (!confirmed && !(pair.events & PxPairFlag::eNOTIFY_TOUCH_CCD)) continue;
      scripting::ScriptCollision sample;
      sample.selfCollider = colliderKind(*pair.shapes[swapped ? 1 : 0]);
      sample.otherCollider = colliderKind(*pair.shapes[swapped ? 0 : 1]);
      const float sign = swapped ? -1.0f : 1.0f;
      if (hasVelocity) {
        const auto* velocity = extra->preSolverVelocity;
        const auto relative = sign * fromPx(velocity->linearVelocity[0] - velocity->linearVelocity[1]);
        if (scripting::IsFinite(relative)) sample.relativeVelocity = relative;
      }
      PxContactPairPoint point;
      if (pair.extractContacts(&point, 1)) {
        if (point.position.isFinite()) sample.position = fromPx(point.position);
        if (point.normal.isFinite()) sample.normal = sign * fromPx(point.normal);
        if (pair.contactImpulses && (pair.flags & PxContactPairFlag::eINTERNAL_HAS_IMPULSES) && point.impulse.isFinite())
          sample.impulse = sign * fromPx(point.impulse);
      }
      report(key, sample, confirmed);
    }
  }

public:
  void registerActor(const PxActor* actor, std::weak_ptr<AssimpInstance> instance, bool level = false) {
    identities.emplace(actor, Identity{std::move(instance), level});
  }
  void finishStep() {
    stepped = true;
    // TOUCH_CCD with no discrete Found/Persists is an impact, not evidence
    // of persistent contact. Report an Enter/Exit in the same substep.
    for (auto it = touching.begin(); it != touching.end();) {
      if (it->second.ccdOnly) lose(it++);
      else ++it;
    }
  }
  std::vector<PhysXScriptContact> take() {
    for (auto& [key, state] : touching) {
      if (stepped && !state.entered) {
        auto stay = state.record;
        stay.phase = ScriptContactPhase::Stay;
        scriptEvents.push_back(std::move(stay));
      }
      state.entered = false;
      // Do not deliver old measurements for sleeping pairs or when PhysX
      // does not supply them in the next stepped frame.
      state.record = withoutSample(std::move(state.record), ScriptContactPhase::Stay);
    }
    stepped = false;
    return std::exchange(scriptEvents, {});
  }
  void beginDelivery() {
    scriptEvents.clear();
    stepped = false;
    for (auto& [key, state] : touching) {
      state.entered = true;
      scriptEvents.push_back(withoutSample(state.record, ScriptContactPhase::Enter));
    }
  }
  void clearScriptContacts() { identities.clear(); touching.clear(); scriptEvents.clear(); stepped = false; }
  void discardOutgoingNotifications() {
    scriptEvents.clear();
    stepped = false;
    for (auto& [key, touch] : touching) {
      touch.entered = false;
      touch.record = withoutSample(std::move(touch.record), ScriptContactPhase::Stay);
    }
  }

  std::set<std::pair<const PxActor*, const PxActor*>> instances;
  std::set<std::pair<const PxActor*, const PxActor*>> triggers;
  std::unordered_map<const PxActor*, float> levelNormals;
  // Sleeping pairs don't send PERSISTS. Keep their most recent discrete report.
  std::unordered_map<const PxActor*, std::set<PxU32>> levelFaces;
  std::unordered_map<const PxActor*, std::set<PxU32>> levelCcdFaces;

  void endActorPairs(const PxActor* actor, bool notify = true) {
    for (auto it = touching.begin(); it != touching.end();) {
      if (it->first.first == actor || it->first.second == actor) lose(it++, notify);
      else ++it;
    }
    levelFaces.erase(actor);
    levelCcdFaces.erase(actor);
    levelNormals.erase(actor);
    for (auto* pairs : {&instances, &triggers}) {
      std::erase_if(*pairs, [actor](const auto& pair) { return pair.first == actor || pair.second == actor; });
    }
  }

  void forget(const PxActor* actor, bool notify = true) { endActorPairs(actor, notify); identities.erase(actor); }

  void onConstraintBreak(PxConstraintInfo*, PxU32) override {}
  void onWake(PxActor**, PxU32) override {}
  void onSleep(PxActor**, PxU32) override {}
  void onTrigger(PxTriggerPair* pairs, PxU32 count) override {
    for (PxU32 i = 0; i < count; ++i) {
      const auto& report = pairs[i];
      if (report.flags & (PxTriggerPairFlag::eREMOVED_SHAPE_TRIGGER | PxTriggerPairFlag::eREMOVED_SHAPE_OTHER)) continue;
      const std::pair<const PxActor*, const PxActor*> pair(report.triggerActor, report.otherActor);
      const PairKey key{pair.first, pair.second, true};
      if (report.status == PxPairFlag::eNOTIFY_TOUCH_FOUND) {
        triggers.insert(pair);
        scripting::ScriptCollision shapes;
        shapes.selfCollider = colliderKind(*report.triggerShape);
        shapes.otherCollider = colliderKind(*report.otherShape);
        this->report(key, shapes, true);
      }
      if (report.status == PxPairFlag::eNOTIFY_TOUCH_LOST) { triggers.erase(pair); lose(key); }
    }
  }
  void onAdvance(const PxRigidBody* const*, const PxTransform*, const PxU32) override {}
  void onContact(const PxContactPairHeader& header, const PxContactPair* pairs, PxU32 count) override {
    if (header.flags & (PxContactPairHeaderFlag::eREMOVED_ACTOR_0 | PxContactPairHeaderFlag::eREMOVED_ACTOR_1)) {
      return;
    }
    reportCollisions(header, pairs, count);
    const auto* first = header.actors[0];
    const auto* second = header.actors[1];
    if (first->userData && second->userData) {
      auto pair = std::make_pair(first, second);
      if (std::less<const PxActor*>{}(second, first)) std::swap(pair.first, pair.second);
      for (PxU32 i = 0; i < count; ++i) {
        if (pairs[i].events & PxPairFlag::eNOTIFY_TOUCH_LOST) instances.erase(pair);
        if (pairs[i].events & (PxPairFlag::eNOTIFY_TOUCH_FOUND | PxPairFlag::eNOTIFY_TOUCH_CCD)) instances.insert(pair);
      }
    } else {
      const PxU32 instanceSide = first->userData ? 0 : 1;
      const auto* actor = header.actors[instanceSide];
      for (PxU32 i = 0; i < count; ++i) {
        const auto& pair = pairs[i];
        if (pair.events & PxPairFlag::eNOTIFY_TOUCH_LOST) {
          levelNormals.erase(actor);
          levelFaces.erase(actor);
          continue;
        }
        if (pair.flags & (PxContactPairFlag::eREMOVED_SHAPE_0 | PxContactPairFlag::eREMOVED_SHAPE_1)) continue;
        const auto* level = pair.shapes[1 - instanceSide];
        if (!actor->userData || level->getGeometry().getType() != PxGeometryType::eTRIANGLEMESH) continue;

        // contactCount is an 8-bit value. Extract every reported face.
        PxContactPairPoint points[256];
        const PxU32 written = pair.extractContacts(points, pair.contactCount);
        std::set<PxU32> faces;
        float steepest = 1.0f;
        for (PxU32 j = 0; j < written; ++j) {
          steepest = std::min(steepest, std::abs(points[j].normal.y));
          const auto face = instanceSide == 0 ? points[j].internalFaceIndex1 : points[j].internalFaceIndex0;
          if (face != PXC_CONTACT_NO_FACE_INDEX) faces.insert(face);
        }
        if (written) levelNormals[actor] = steepest;

        if (pair.events & PxPairFlag::eNOTIFY_TOUCH_CCD) {
          if (!faces.empty()) levelCcdFaces[actor].merge(faces);
        } else if (faces.empty()) {
          levelFaces.erase(actor);
        } else {
          levelFaces[actor] = std::move(faces);
        }
      }
    }
  }
};

// These values affect the actor or its shapes, unlike unrelated model settings.
struct BodyConfig {
  PhysXSettings settings;
  glm::vec3 boxMin, boxMax, capsuleOffset;
  glm::vec2 capsuleDimensions;
  glm::vec4 sphere;
  float mass;
  std::vector<glm::vec4> hitZones;

  static BodyConfig from(const ModelSettings& model) {
    return {model.isPhysX, model.mManualAabbMinPhysX, model.mManualAabbMaxPhysX, model.mCapsuleOffsetPhysX,
            model.mCapsuleDimensionsPhysX, model.BoundingSphereAdjustmentPhysX, model.massPhysX, model.msPhysXHitZones};
  }
  bool matches(const ModelSettings& model) const {
    return settings == model.isPhysX && boxMin == model.mManualAabbMinPhysX && boxMax == model.mManualAabbMaxPhysX &&
        capsuleOffset == model.mCapsuleOffsetPhysX && capsuleDimensions == model.mCapsuleDimensionsPhysX &&
        sphere == model.BoundingSphereAdjustmentPhysX && mass == model.massPhysX && hitZones == model.msPhysXHitZones;
  }
};

struct Body {
  std::weak_ptr<AssimpInstance> instance;
  PxRigidActor* actor;
  PhysicsBodyType type;
  float scale;
  InstanceTransform initialTransform;
  PxShape* primaryShape;
  BodyConfig config;
  PhysXBoundary hitZoneBounds;
  PhysXBoundary hitZoneSphere;
  std::optional<bool> gravityOverride;

  std::optional<PxShapeFlag::Enum> collisionFlag() const {
    if (!primaryShape) return {};
    if (config.settings.role == PhysicsShapeRole::trigger) return PxShapeFlag::eTRIGGER_SHAPE;
    if (config.settings.hasSimulationShape()) return PxShapeFlag::eSIMULATION_SHAPE;
    return {};
  }
  glm::vec3 collisionRotation(glm::vec3 rotation) const {
    return type == PhysicsBodyType::dynamicBody && config.settings.collider == PhysicsCollider::capsule
        ? glm::vec3(0, rotation.y, 0) : rotation;
  }
  PxRigidDynamic* simulationBody() const {
    if (!config.settings.hasSimulationShape() || (type != PhysicsBodyType::dynamicBody && type != PhysicsBodyType::kinematicBody)) return nullptr;
    return actor->is<PxRigidDynamic>();
  }
  PxRigidDynamic* dynamicBody() const { return type == PhysicsBodyType::dynamicBody ? simulationBody() : nullptr; }
};

using Bodies = std::unordered_map<const AssimpInstance*, Body>;

class HitZoneRayFilter : public RayFilter {
public:
  HitZoneRayFilter(const Bodies& bodies, const PxVec3& origin, const PxVec3& direction,
                   float distance, const AssimpInstance* ignore)
      : RayFilter(levelQuery | hitZoneQuery, ignore), bodies(bodies), origin(origin),
        direction(direction), distance(distance) {}

  PxQueryHitType::Enum preFilter(const PxFilterData& data, const PxShape* shape, const PxRigidActor* actor,
                                PxHitFlags& flags) override {
    const auto result = RayFilter::preFilter(data, shape, actor, flags);
    if (result == PxQueryHitType::eNONE || !(shape->getQueryFilterData().word0 & hitZoneQuery)) return result;

    const auto [candidate, inserted] = candidates.try_emplace(actor, false);
    if (inserted) {
      const auto body = bodies.find(static_cast<const AssimpInstance*>(actor->userData));
      if (body != bodies.end()) candidate->second = passesBounds(body->second);
    }
    return candidate->second ? result : PxQueryHitType::eNONE;
  }

private:
  bool passesBounds(const Body& body) const {
    const auto pose = body.actor->getGlobalPose();
    const auto& box = body.hitZoneBounds;
    const auto localBounds = PxBounds3::centerExtents(toPx(box.center * body.scale),
                                                     toPx(box.halfExtents * body.scale));
    constexpr float padding = 0.001f;
    PxGeomRaycastHit hit;
    // Invalid derived bounds must not hide an otherwise valid hit zone.
    if (localBounds.isValid()) {
      const auto bounds = PxBounds3::transformFast(pose, localBounds);
      if (bounds.isValid()) {
        const PxBoxGeometry boxGeometry(bounds.getExtents() + PxVec3(padding));
        const PxTransform boxPose(bounds.getCenter());
        if (boxGeometry.isValid() && boxPose.isValid() && !PxGeometryQuery::raycast(origin, direction,
            boxGeometry, boxPose, distance, PxHitFlag::eDEFAULT, 1, &hit)) return false;
      }
    }

    const auto& sphere = body.hitZoneSphere;
    const PxSphereGeometry sphereGeometry(sphere.radius * body.scale + padding);
    const PxTransform spherePose(pose.transform(toPx(sphere.center * body.scale)));
    return !sphereGeometry.isValid() || !spherePose.isValid() || PxGeometryQuery::raycast(origin, direction,
        sphereGeometry, spherePose, distance, PxHitFlag::eDEFAULT, 1, &hit) != 0;
  }

  const Bodies& bodies;
  PxVec3 origin;
  PxVec3 direction;
  float distance;
  std::unordered_map<const PxRigidActor*, bool> candidates;
};
}

struct PhysXWorld::State {
  ContactListener contacts;
  PxDefaultAllocator allocator;
  PxDefaultErrorCallback errorCallback;
  PxFoundation* foundation = nullptr;
  PxPhysics* physics = nullptr;
  PxDefaultCpuDispatcher* dispatcher = nullptr;
  PxScene* scene = nullptr;
  PxMaterial* material = nullptr;
  PxRigidStatic* levelActor = nullptr;
  PxTriangleMesh* levelMesh = nullptr;
  bool borrowedLevel = false;
  Bodies bodies;
  float accumulator = 0.0f;
  bool gravityEnabled = true;

  Body* findBody(const AssimpInstance& instance) {
    if (instance.scriptInactive) return nullptr;
    const auto body = bodies.find(&instance);
    // Check lifetime as well as the map key; a removed address can be reused before update().
    return body != bodies.end() && body->second.instance.lock().get() == &instance ? &body->second : nullptr;
  }

  bool initialize() {
    foundation = PxCreateFoundation(PX_PHYSICS_VERSION, allocator, errorCallback);
    if (!foundation) {
      return false;
    }
    physics = PxCreatePhysics(PX_PHYSICS_VERSION, *foundation, PxTolerancesScale());
    dispatcher = PxDefaultCpuDispatcherCreate(1);
    if (!physics || !dispatcher) {
      return false;
    }

    PxSceneDesc description(physics->getTolerancesScale());
    description.gravity = PxVec3(0.0f, -9.81f, 0.0f);
    description.cpuDispatcher = dispatcher;
    description.filterShader = contactFilter;
    description.flags |= PxSceneFlag::eENABLE_CCD;
    description.staticKineFilteringMode = PxPairFilteringMode::eKEEP;
    description.kineKineFilteringMode = PxPairFilteringMode::eKEEP;
    description.simulationEventCallback = &contacts;
    scene = physics->createScene(description);
    material = physics->createMaterial(0.6f, 0.5f, 0.15f);
    return scene && material;
  }

  ~State() {
    for (auto& entry : bodies) entry.second.actor->release();
    if (!borrowedLevel) {
      if (levelActor) levelActor->release();
      if (levelMesh) levelMesh->release();
    }
    if (material) material->release();
    if (scene) scene->release();
    if (dispatcher) dispatcher->release();
    if (physics) physics->release();
    if (foundation) foundation->release();
  }

  void detachLevel() {
    if (levelActor) {
      contacts.forget(levelActor);
      if (borrowedLevel) scene->removeActor(*levelActor);
      else levelActor->release();
      levelActor = nullptr;
    }
    contacts.levelNormals.clear();
    contacts.levelFaces.clear();
    contacts.levelCcdFaces.clear();
    if (levelMesh && !borrowedLevel) levelMesh->release();
    levelMesh = nullptr;
    borrowedLevel = false;
  }

  PxTriangleMesh* cookLevel(const std::vector<glm::vec3>& vertices, const std::vector<std::uint32_t>& indices) {
    std::vector<PxVec3> points;
    points.reserve(vertices.size());
    for (const auto& vertex : vertices) {
      points.push_back(toPx(vertex));
    }

    PxTriangleMeshDesc description;
    description.points.count = static_cast<PxU32>(points.size());
    description.points.stride = sizeof(PxVec3);
    description.points.data = points.data();
    description.triangles.count = static_cast<PxU32>(indices.size() / 3);
    description.triangles.stride = 3 * sizeof(std::uint32_t);
    description.triangles.data = indices.data();
    const PxCookingParams params(physics->getTolerancesScale());
    return PxCreateTriangleMesh(params, description, physics->getPhysicsInsertionCallback());
  }

  void replaceLevel(const std::vector<glm::vec3>& vertices, const std::vector<std::uint32_t>& indices) {
    detachLevel();
    if (indices.empty()) return;
    auto* mesh = cookLevel(vertices, indices);
    if (!mesh) {
      Logger::log(1, "PhysX could not cook the level collision mesh\n");
      return;
    }

    levelActor = PxCreateStatic(*physics, PxTransform(PxIdentity), PxTriangleMeshGeometry(mesh), *material);
    levelMesh = mesh;
    if (levelActor) {
      PxShape* shape = nullptr;
      if (levelActor->getShapes(&shape, 1)) {
        shape->setQueryFilterData(PxFilterData(levelQuery, 0, 0, 0));
        shape->setSimulationFilterData(PxFilterData(levelShape, 0, 0, 0));
      }
      scene->addActor(*levelActor);
      contacts.registerActor(levelActor, {}, true);
    } else {
      Logger::log(1, "PhysX could not create the level collision actor\n");
    }
  }

  PxRigidActor* createActor(const ModelSettings& model, const PhysXBoundary& boundary, float scale,
                            const PxTransform& pose, bool gravityEnabled, PxShape*& primaryShape, scripting::LayerMask layer, PxU32 disabledLayers) {
    const auto& settings = model.isPhysX;
    const auto type = settings.simulationBodyType();
    const bool trigger = settings.role == PhysicsShapeRole::trigger;
    if (!pose.isValid()) {
      return nullptr;
    }
    PxRigidActor* actor = nullptr;
    if (!trigger && (type == PhysicsBodyType::staticBody || type == PhysicsBodyType::none)) {
      actor = physics->createRigidStatic(pose);
    } else {
      auto* dynamic = physics->createRigidDynamic(pose);
      if (dynamic) {
        dynamic->setRigidBodyFlag(PxRigidBodyFlag::eKINEMATIC,
                                 trigger || type == PhysicsBodyType::kinematicBody);
        dynamic->setActorFlag(PxActorFlag::eDISABLE_GRAVITY, !gravityEnabled);
        if (type == PhysicsBodyType::dynamicBody) {
          dynamic->setRigidBodyFlag(PxRigidBodyFlag::eENABLE_CCD, true);
          dynamic->setRigidDynamicLockFlags(PxRigidDynamicLockFlag::eLOCK_ANGULAR_X |
              PxRigidDynamicLockFlag::eLOCK_ANGULAR_Y | PxRigidDynamicLockFlag::eLOCK_ANGULAR_Z);
        }
      }
      actor = dynamic;
    }
    if (!actor) {
      return nullptr;
    }

    if (settings.usesPrimaryShape()) {
      const auto flags = trigger ? PxShapeFlags(PxShapeFlag::eTRIGGER_SHAPE | PxShapeFlag::eSCENE_QUERY_SHAPE) : settings.role == PhysicsShapeRole::sceneQuery ?
          PxShapeFlag::eSCENE_QUERY_SHAPE : PxShapeFlags(PxShapeFlag::eSIMULATION_SHAPE | PxShapeFlag::eSCENE_QUERY_SHAPE);
      PxGeometryHolder geometry;
      PxQuat localRotation(PxIdentity);
      switch (settings.collider) {
        case PhysicsCollider::box:
          geometry.storeAny(PxBoxGeometry(toPx(boundary.halfExtents * scale)));
          break;
        case PhysicsCollider::sphere:
          geometry.storeAny(PxSphereGeometry(boundary.radius * scale));
          break;
        case PhysicsCollider::capsule:
        default:
          geometry.storeAny(PxCapsuleGeometry(boundary.radius * scale, boundary.cylinderHeight * 0.5f * scale));
          localRotation = PxQuat(PxHalfPi, PxVec3(0, 0, 1));
          break;
      }
      auto* shape = physics->createShape(geometry.any(), *material, true, flags);
      const PxTransform localPose(toPx(boundary.center * scale), localRotation);
      if (!shape || !localPose.isValid()) {
        if (shape) shape->release();
        actor->release();
        return nullptr;
      }
      shape->setLocalPose(localPose);
      shape->setSimulationFilterData(PxFilterData(settings.collideWithLevel ? 0 : ignoreLevel, layer, disabledLayers, 0));
      if (settings.role == PhysicsShapeRole::sceneQuery) {
        shape->setQueryFilterData(PxFilterData(primaryShapeQuery | gameplayShapeQuery, 0, layer, 0));
      } else if (trigger) {
        shape->setQueryFilterData(PxFilterData(gameplayTriggerQuery, 0, layer, 0));
      } else {
        shape->setQueryFilterData(PxFilterData(audioShapeQuery | gameplayShapeQuery, 0, layer, 0));
      }
      const bool attached = actor->attachShape(*shape);
      if (attached) primaryShape = shape;
      shape->release();
      if (!attached || ((type == PhysicsBodyType::dynamicBody || type == PhysicsBodyType::kinematicBody) &&
          !PxRigidBodyExt::setMassAndUpdateInertia(*actor->is<PxRigidDynamic>(), positive(model.massPhysX)))) {
        actor->release();
        return nullptr;
      }
    }
    for (std::size_t i = 0; i < model.msPhysXHitZones.size(); ++i) {
      const auto& zone = model.msPhysXHitZones[i];
      const auto center = toPx(glm::vec3(zone) * scale);
      if (!center.isFinite() || !std::isfinite(zone.w) || zone.w <= 0.0f) continue;
      auto* zoneShape = physics->createShape(PxSphereGeometry(zone.w * scale), *material, true,
                                             PxShapeFlag::eSCENE_QUERY_SHAPE);
      if (!zoneShape) continue;
      zoneShape->setLocalPose(PxTransform(center));
      zoneShape->setQueryFilterData(PxFilterData(hitZoneQuery, static_cast<PxU32>(i), 0, 0));
      actor->attachShape(*zoneShape);
      zoneShape->release();
    }

    scene->addActor(*actor);
    return actor;
  }
};

PhysXWorld::PhysXWorld() = default;
struct PhysXWorld::PreparedLevel {
  std::shared_ptr<State> state;
  PxTriangleMesh* mesh = nullptr;
  PxRigidStatic* actor = nullptr;
  ~PreparedLevel() {
    if (actor) actor->release();
    if (mesh) mesh->release();
  }
};

PhysXWorld::~PhysXWorld() {
  if (mState && mActivePreparedLevel) mState->detachLevel();
}

std::shared_ptr<const PhysXWorld::PreparedLevel> PhysXWorld::prepareLevel(
    const std::vector<glm::vec3>& vertices, const std::vector<std::uint32_t>& indices) {
  if (indices.size() % 3 || (!indices.empty() && (vertices.empty() ||
      std::ranges::any_of(indices, [&](auto i) { return i >= vertices.size(); }) ||
      std::ranges::any_of(vertices, [](const auto& p) { return !toPx(p).isFinite(); })))) return {};
  auto result = std::make_shared<PreparedLevel>();
  if (indices.empty()) return result;
  if (!mState) {
    auto state = std::make_shared<State>();
    if (!state->initialize()) return {};
    mState = std::move(state);
  }
  if (!mState->scene || !mState->material) return {};
  result->state = mState;
  result->mesh = mState->cookLevel(vertices, indices);
  if (!result->mesh) return {};
  result->actor = PxCreateStatic(*mState->physics, PxTransform(PxIdentity), PxTriangleMeshGeometry(result->mesh), *mState->material);
  PxShape* shape = nullptr;
  if (!result->actor || !result->actor->getShapes(&shape, 1)) return {};
  shape->setQueryFilterData(PxFilterData(levelQuery, 0, 0, 0));
  shape->setSimulationFilterData(PxFilterData(levelShape, 0, 0, 0));
  return result;
}

void PhysXWorld::activateLevel(std::shared_ptr<const PreparedLevel> level) {
  if (!level || (level->state && level->state != mState)) return;
  if (mState && (mActivePreparedLevel != level || mLevelGeometryChanged)) {
    mState->detachLevel();
    if (level->actor) {
      mState->levelActor = level->actor;
      mState->levelMesh = level->mesh;
      mState->borrowedLevel = true;
      mState->scene->addActor(*level->actor);
      mState->contacts.registerActor(level->actor, {}, true);
    }
  }
  mActivePreparedLevel = std::move(level);
  mLevelGeometryChanged = false;
}

void PhysXWorld::setLevelGeometry(std::vector<glm::vec3> vertices, std::vector<std::uint32_t> indices) {
  mLevelVertices = std::move(vertices);
  mLevelIndices = std::move(indices);
  mLevelGeometryChanged = true;
}

void PhysXWorld::clear(bool restoreTransforms) {
  if (!mState) {
    return;
  }
  for (auto& entry : mState->bodies) {
    auto& body = entry.second;
    if (auto instance = body.instance.lock()) {
      if (restoreTransforms && body.type == PhysicsBodyType::dynamicBody) {
        instance->setWorldPosition(body.initialTransform.position);
        instance->setRotation(body.initialTransform.rotation);
      }
      instance->scriptPhysicsRotation = instance->scriptKinematicPose = false;
    }
    body.actor->release();
  }
  mState->bodies.clear();
  mState->contacts.instances.clear();
  mState->contacts.triggers.clear();
  mState->contacts.clearScriptContacts();
  // clear() leaves the cooked level actor alive for editor queries.
  if (mState->levelActor) mState->contacts.registerActor(mState->levelActor, {}, true);
  mState->contacts.levelNormals.clear();
  mState->contacts.levelFaces.clear();
  mState->contacts.levelCcdFaces.clear();
  mState->accumulator = 0.0f;
}

void PhysXWorld::replacePlayScene(std::span<const AssimpInstance* const> retained,
                                  std::shared_ptr<const PreparedLevel> level) {
  if (retained.empty()) clear();
  else if (mState) {
    auto& state = *mState;
    for (auto it = state.bodies.begin(); it != state.bodies.end();) {
      auto& body = it->second;
      const auto instance = body.instance.lock();
      if (instance && !instance->scriptInactive && std::ranges::find(retained, instance.get()) != retained.end()) {
        ++it;
        continue;
      }
      if (instance) instance->scriptPhysicsRotation = instance->scriptKinematicPose = false;
      state.contacts.forget(body.actor, false);
      body.actor->release();
      it = state.bodies.erase(it);
    }
    state.accumulator = 0;
    state.contacts.levelCcdFaces.clear();
  }
  if (level) {
    // Forget the old level's pairs without queuing synthetic Exit events across the scene boundary.
    if (mState && (!level->state || level->state == mState) &&
        (mActivePreparedLevel != level || mLevelGeometryChanged) && mState->levelActor)
      mState->contacts.endActorPairs(mState->levelActor, false);
    activateLevel(std::move(level));
  }
  if (mState) mState->contacts.discardOutgoingNotifications();
}

std::optional<glm::vec3> PhysXWorld::getScriptVelocity(const AssimpInstance& instance) const {
  const auto* body = mState ? mState->findBody(instance) : nullptr;
  const auto* actor = body ? body->dynamicBody() : nullptr;
  return actor ? std::optional(fromPx(actor->getLinearVelocity())) : std::nullopt;
}

bool PhysXWorld::setScriptVelocity(AssimpInstance& instance, glm::vec3 value) {
  auto* body = mState ? mState->findBody(instance) : nullptr;
  auto* actor = body ? body->dynamicBody() : nullptr;
  if (!actor || !scripting::IsFinite(value)) return false;
  actor->setLinearVelocity(toPx(value));
  instance.scriptOwnsVelocity = true;
  return true;
}

bool PhysXWorld::addScriptForce(AssimpInstance& instance, glm::vec3 value) {
  auto* body = mState ? mState->findBody(instance) : nullptr;
  auto* actor = body ? body->dynamicBody() : nullptr;
  if (!actor || !scripting::IsFinite(value)) return false;
  actor->addForce(toPx(value));
  instance.scriptOwnsVelocity = true;
  return true;
}

std::optional<scripting::ScriptBodyState> PhysXWorld::getScriptBodyState(const AssimpInstance& instance) const {
  const auto* body = mState ? mState->findBody(instance) : nullptr;
  const auto* actor = body ? body->simulationBody() : nullptr;
  if (!actor) return {};
  const bool kinematic = body->type == PhysicsBodyType::kinematicBody;
  return scripting::ScriptBodyState{kinematic, !kinematic && !actor->getActorFlags().isSet(PxActorFlag::eDISABLE_GRAVITY),
      actor->isSleeping(), actor->getMass(), actor->getLinearDamping(), actor->getAngularDamping(), fromPx(actor->getAngularVelocity())};
}

bool PhysXWorld::applyScriptBodyCommand(AssimpInstance& instance, const scripting::detail::BodyCommand& command) {
  using scripting::detail::BodyOp;
  auto* body = mState ? mState->findBody(instance) : nullptr;
  if (!body) return false;
  if (command.op == BodyOp::CollisionEnabled) {
    const auto flag = body->collisionFlag();
    if (!flag) return false;
    if (body->primaryShape->getFlags().isSet(*flag) == command.flag) return true;
    body->primaryShape->setFlag(*flag, command.flag);
    if (!command.flag) mState->contacts.endActorPairs(body->actor);
    if (auto* dynamic = body->dynamicBody()) dynamic->wakeUp();
    return true;
  }
  auto* actor = body->simulationBody();
  if (!actor) return false;
  const bool kinematic = body->type == PhysicsBodyType::kinematicBody;
  if (command.op == BodyOp::Kinematic) {
    if (command.flag == kinematic) return true;
    if (instance.scriptParented) return false;
    auto pose = actor->getGlobalPose(); // Cancel an unstepped target, without jumping to it.
    const auto rotation = scripting::detail::EulerDegrees(glm::mat3_cast(glm::quat(pose.q.w, pose.q.x, pose.q.y, pose.q.z)));
    if (command.flag) actor->setRigidBodyFlag(PxRigidBodyFlag::eENABLE_CCD, false);
    actor->setRigidBodyFlag(PxRigidBodyFlag::eKINEMATIC, command.flag);
    body->type = command.flag ? PhysicsBodyType::kinematicBody : PhysicsBodyType::dynamicBody;
    pose.q = toPxRotation(body->collisionRotation(rotation));
    actor->setGlobalPose(pose);
    instance.scriptPhysicsRotation = false;
    instance.scriptKinematicPose = command.flag;
    instance.scriptOwnsVelocity = true;
    instance.setHierarchyWorldPose({fromPx(pose.p), rotation, instance.getScale()});
    if (command.flag) actor->setKinematicTarget(pose);
    else {
      actor->setRigidBodyFlag(PxRigidBodyFlag::eENABLE_CCD, true);
      actor->setRigidDynamicLockFlags(PxRigidDynamicLockFlag::eLOCK_ANGULAR_X |
          PxRigidDynamicLockFlag::eLOCK_ANGULAR_Y | PxRigidDynamicLockFlag::eLOCK_ANGULAR_Z);
      actor->setActorFlag(PxActorFlag::eDISABLE_GRAVITY, !body->gravityOverride.value_or(mState->gravityEnabled));
      actor->setLinearVelocity(PxVec3(0));
      actor->setAngularVelocity(PxVec3(0));
      actor->wakeUp();
    }
    return true;
  }
  if (command.op == BodyOp::Teleport || command.op == BodyOp::MoveKinematic) {
    if (instance.scriptParented || (command.op == BodyOp::MoveKinematic && !kinematic)) return false;
    const auto rotation = command.rotation.value_or(instance.getRotation());
    if (!scripting::IsFinite(command.vector) || !scripting::IsFinite(rotation)) return false;
    const auto collisionRotation = body->collisionRotation(rotation);
    const PxTransform pose(toPx(command.vector), toPxRotation(collisionRotation));
    if (!pose.isValid()) return false;
    if (kinematic) instance.scriptKinematicPose = true;
    if (command.op == BodyOp::Teleport) {
      actor->setGlobalPose(pose);
      if (kinematic) actor->setKinematicTarget(pose); // Replace an outstanding target.
      else if (!command.flag) {
        actor->setLinearVelocity(PxVec3(0));
        actor->setAngularVelocity(PxVec3(0));
        for (auto mode : {PxForceMode::eFORCE, PxForceMode::eIMPULSE}) {
          actor->clearForce(mode);
          actor->clearTorque(mode);
        }
      }
    }
    // MoveKinematic is consumed by the existing fixed-step target loop. Both
    // commands update the world pose used by scripts/rendering without changing scale.
    instance.setHierarchyWorldPose({command.vector, rotation, instance.getScale()});
    return true;
  }
  if (kinematic) return false;
  switch (command.op) {
    case BodyOp::Impulse:
      if (!scripting::IsFinite(command.vector)) return false;
      actor->addForce(toPx(command.vector), PxForceMode::eIMPULSE);
      instance.scriptOwnsVelocity = true;
      return true;
    case BodyOp::Torque:
    case BodyOp::AngularVelocity:
      if (body->config.settings.collider != PhysicsCollider::box || !scripting::IsFinite(command.vector)) return false;
      if (!instance.scriptPhysicsRotation) {
        actor->setRigidDynamicLockFlags(PxRigidDynamicLockFlags{});
        // Start from the current visible heading, even when legacy input changed it this frame.
        const auto rotation = toPxRotation(instance.getRotation());
        const auto pose = actor->getGlobalPose();
        if (rotation.isUnit()) actor->setGlobalPose(PxTransform(pose.p, rotation));
        instance.scriptPhysicsRotation = true;
      }
      if (command.op == BodyOp::Torque) actor->addTorque(toPx(command.vector));
      else actor->setAngularVelocity(toPx(command.vector));
      return true;
    case BodyOp::Mass:
      return body->primaryShape && body->primaryShape->getFlags().isSet(PxShapeFlag::eSIMULATION_SHAPE) &&
          std::isfinite(command.scalar) && command.scalar >= 0.001f && command.scalar <= 1e6f &&
          PxRigidBodyExt::setMassAndUpdateInertia(*actor, command.scalar);
    case BodyOp::LinearDamping:
    case BodyOp::AngularDamping:
      if (!std::isfinite(command.scalar) || command.scalar < 0 || command.scalar > 1000) return false;
      if (command.op == BodyOp::LinearDamping) actor->setLinearDamping(command.scalar);
      else actor->setAngularDamping(command.scalar);
      return true;
    case BodyOp::Gravity:
      body->gravityOverride = command.flag;
      if (actor->getActorFlags().isSet(PxActorFlag::eDISABLE_GRAVITY) == command.flag) {
        actor->setActorFlag(PxActorFlag::eDISABLE_GRAVITY, !command.flag);
        actor->wakeUp();
      }
      return true;
    case BodyOp::Wake: actor->wakeUp(); return true;
    case BodyOp::Sleep:
      instance.scriptOwnsVelocity = true; // Don't wake it on the next step from legacy movement.
      actor->putToSleep();
      return true;
    default: return false;
  }
}

bool PhysXWorld::isScriptCollisionEnabled(const AssimpInstance& instance) const {
  const auto* body = mState ? mState->findBody(instance) : nullptr;
  if (!body) return false;
  const auto flag = body->collisionFlag();
  return flag && body->primaryShape->getFlags().isSet(*flag);
}

bool PhysXWorld::isScriptGrounded(const AssimpInstance& instance, float maxSlopeDegrees) const {
  if (instance.scriptInactive || !std::isfinite(maxSlopeDegrees) || maxSlopeDegrees < 0 || maxSlopeDegrees >= 90) return false;
  const auto ground = groundBelow(&instance);
  return ground && ground->normal.y + 0.001f >= std::cos(glm::radians(maxSlopeDegrees));
}

bool PhysXWorld::supportsScriptNavigation(const AssimpInstance& instance) const {
  if (!mState || !mState->scene || !mState->levelActor || instance.scriptInactive || instance.scriptParented ||
      instance.scriptKinematicPose) return false;
  const auto* body = mState->findBody(instance);
  return body && body->type == PhysicsBodyType::kinematicBody &&
      body->config.settings.simulationBodyType() == PhysicsBodyType::kinematicBody && body->config.settings.collideWithLevel &&
      body->primaryShape && body->primaryShape->getFlags().isSet(PxShapeFlag::eSIMULATION_SHAPE);
}

void PhysXWorld::setScriptNavigationOwnership(AssimpInstance& instance, bool owned) noexcept {
  instance.scriptNavigationOwned = owned;
  if (!mState) return;
  if (const auto* body = mState->findBody(instance)) {
    if (auto* rigid = body->simulationBody(); rigid && body->type == PhysicsBodyType::kinematicBody)
      rigid->setRigidBodyFlag(PxRigidBodyFlag::eUSE_KINEMATIC_TARGET_FOR_SCENE_QUERIES, owned);
  }
}

bool PhysXWorld::supportsScriptNavigationTurning(AssimpInstance& instance) const {
  if (!supportsScriptNavigation(instance)) return false;
  const auto* body = mState->findBody(instance);
  const auto* actor = body->simulationBody();
  const auto* shape = body->primaryShape;
  const auto geometry = shape->getGeometry().getType();
  const auto rotation = instance.getRotation();
  // Primary boxes and capsules are created upright in actor-local space.
  return actor->getNbShapes() == 1 &&
      (geometry == PxGeometryType::eBOX || geometry == PxGeometryType::eSPHERE || geometry == PxGeometryType::eCAPSULE) &&
      scripting::IsFinite(rotation) && rotation.x == 0 && rotation.z == 0 &&
      (actor->getGlobalPose().q.rotate(PxVec3(0, 1, 0)) - PxVec3(0, 1, 0)).magnitudeSquared() < 1e-10f;
}

std::optional<float> PhysXWorld::scriptNavigationObstacleDistance(const AssimpInstance& instance, glm::vec3 to) const {
  if (!instance.scriptNavigationOwned || !supportsScriptNavigation(instance) || !scripting::IsFinite(to)) return {};
  const auto* body = mState->findBody(instance);
  const auto* actor = body->simulationBody();
  const auto start = actor->getGlobalPose();
  const auto pose = start * body->primaryShape->getLocalPose();
  const auto displacement = toPx(to) - start.p;
  const float distance = displacement.magnitude();
  if (!pose.isValid() || !std::isfinite(distance) || distance <= 1e-6f || distance > 4.01f) return {};
  const PxQueryFilterData data(PxQueryFlag::eSTATIC | PxQueryFlag::eDYNAMIC | PxQueryFlag::ePREFILTER);
  NavigationSweepFilter filter(actor);
  PxSweepBuffer hit;
  if (!mState->scene->sweep(body->primaryShape->getGeometry(), pose, displacement / distance,
      distance, hit, PxHitFlag::eDEFAULT | PxHitFlag::ePRECISE_SWEEP, data, &filter) || !hit.hasBlock) return {};
  return std::max(0.0f, hit.block.distance);
}

bool PhysXWorld::isScriptNavigationSegmentClear(AssimpInstance& instance, glm::vec3 from, glm::vec3 to, bool turning) const {
  if (!instance.scriptNavigationOwned || !supportsScriptNavigation(instance) ||
      !scripting::IsFinite(from) || !scripting::IsFinite(to)) return false;
  const auto* body = mState->findBody(instance);
  const auto* actor = body->simulationBody();
  const PxTransform start(toPx(from), actor->getGlobalPose().q);
  const PxVec3 displacement = toPx(to) - start.p;
  const float distance = displacement.magnitude();
  if (!start.isValid() || !std::isfinite(distance) || distance > 256) return false;
  const auto& shape = *body->primaryShape;
  if (turning && !yawInvariant(shape)) {
    return supportsScriptNavigationTurning(instance) &&
        navigationTurnClear(*mState->scene, *actor, shape, start, displacement, distance, 0, true);
  }
  return navigationSweepClear(*mState->scene, *actor, shape.getGeometry(), start * shape.getLocalPose(), displacement, distance, true);
}

bool PhysXWorld::tryMoveScriptNavigation(AssimpInstance& instance, glm::vec3 position, std::optional<float> yaw) {
  if (!instance.scriptNavigationOwned || !supportsScriptNavigation(instance) || !scripting::IsFinite(position)) return false;
  const auto* body = mState->findBody(instance);
  auto* actor = body->simulationBody();
  const auto prior = actor->getGlobalPose();
  if (!prior.isValid()) return false;
  auto rotation = instance.getRotation();
  if (yaw) {
    if (!std::isfinite(*yaw) || !supportsScriptNavigationTurning(instance)) return false;
    rotation.y = *yaw;
  }
  const PxVec3 displacement = toPx(position) - prior.p;
  const float distance = displacement.magnitude();
  // The target follows the previous substep. Refuse an unexpected long jump.
  if (!std::isfinite(distance) || distance > 0.5f) return false;
  const auto target = yaw ? toPxRotation(rotation) : prior.q;
  const auto& shape = *body->primaryShape;
  const auto relative = prior.q.getConjugate() * target;
  const float angle = yaw ? 2 * std::atan2(relative.y * (relative.w < 0 ? -1 : 1), std::abs(relative.w)) : 0;
  if (yaw && std::abs(angle) > 1e-6f && !yawInvariant(shape)) {
    if (!navigationTurnClear(*mState->scene, *actor, shape, prior, displacement, distance, angle, false)) return false;
  } else if (!navigationSweepClear(*mState->scene, *actor, shape.getGeometry(), prior * shape.getLocalPose(),
                                  displacement, distance, false)) return false;
  actor->setRigidBodyFlag(PxRigidBodyFlag::eUSE_KINEMATIC_TARGET_FOR_SCENE_QUERIES, true);
  actor->setKinematicTarget(PxTransform(toPx(position), target));
  instance.setHierarchyWorldPose({position, rotation, instance.getScale()});
  return true;
}

bool PhysXWorld::drivesTransform(const AssimpInstance* instance) const {
  if (!mState) {
    return false;
  }
  const auto body = mState->bodies.find(instance);
  return body != mState->bodies.end() && body->second.type != PhysicsBodyType::kinematicBody &&
      body->second.type != PhysicsBodyType::none;
}

void PhysXWorld::update(const std::vector<std::shared_ptr<AssimpInstance>>& instances,
                        float deltaTime, bool playing, bool gravityEnabled, const std::function<void(float)>& beforeSubstep) {
  // Keep the static level query mesh current in Edit mode too, for audio previews.
  if (!playing) clear(true);

  std::unordered_set<const AssimpInstance*> active;
  if (playing) {
    for (const auto& instance : instances) {
      if (instance && instance->getModel() && instance->getInstanceIndexPosition() > 0 &&
          instance->getModel()->getPhysXSettings().enabled &&
          (instance->getModel()->getPhysXSettings().usesPrimaryShape() ||
           !instance->getModel()->getModelSettings().msPhysXHitZones.empty())) {
        active.insert(instance.get());
      }
    }
  }
  if (!mState && active.empty() && mLevelIndices.empty()) {
    return;
  }
  if (!mState) {
    mState = std::make_shared<State>();
    if (!mState->initialize()) {
      Logger::log(1, "PhysX initialization failed\n");
    }
  }
  if (!mState->scene || !mState->material) {
    return;
  }

  auto& state = *mState;
  if (mLevelGeometryChanged) {
    state.replaceLevel(mLevelVertices, mLevelIndices);
    mActivePreparedLevel.reset();
    mLevelGeometryChanged = false;
  }
  if (!playing) return;
  state.gravityEnabled = gravityEnabled;
  std::unordered_map<const AssimpInstance*, InstanceTransform> originalTransforms;
  for (auto it = state.bodies.begin(); it != state.bodies.end();) {
    const auto instance = it->second.instance.lock();
    if (!instance || !active.count(instance.get()) ||
        !it->second.config.matches(instance->getModel()->getModelSettings()) ||
        PhysXBoundaryModel::getScale(instance->getScale()) != it->second.scale) {
      if (instance && active.count(instance.get()) && it->second.type == PhysicsBodyType::dynamicBody) {
        originalTransforms.emplace(instance.get(), it->second.initialTransform);
      }
      if (instance) instance->scriptPhysicsRotation = instance->scriptKinematicPose = false;
      state.contacts.forget(it->second.actor);
      it->second.actor->release();
      it = state.bodies.erase(it);
    } else {
      ++it;
    }
  }

  for (const auto& instance : instances) {
    if (!active.count(instance.get())) {
      continue;
    }
    const auto existing = state.bodies.find(instance.get());
    auto pose = getPose(*instance);
    const auto& settings = instance->getModel()->getPhysXSettings();
    const auto type = settings.simulationBodyType();
    const bool trigger = settings.role == PhysicsShapeRole::trigger;
    if (type == PhysicsBodyType::dynamicBody) {
      pose.q = toPxRotation(settings.colliderRotation(instance->getRotation()));
    }
    if (existing == state.bodies.end()) {
      const float scale = PhysXBoundaryModel::getScale(instance->getScale());
      PxShape* primaryShape = nullptr;
      const auto& model = instance->getModel()->getModelSettings();
      const auto boundary = PhysXBoundaryModel::getBoundary(model, settings.collider);
      const auto layer = instance->getGameplayLayer();
      if (auto* actor = state.createActor(model, boundary, scale, pose, gravityEnabled, primaryShape,
          scripting::LayerBit(layer), mLayerCollisions.DisabledAgainst(layer))) {
        actor->userData = instance.get();
        const auto original = originalTransforms.find(instance.get());
        const auto initialTransform = original != originalTransforms.end() ? original->second :
            InstanceTransform{instance->getWorldPosition(), instance->getRotation()};
        state.bodies.emplace(instance.get(), Body{instance, actor, type, scale, initialTransform, primaryShape,
            BodyConfig::from(model), PhysXBoundaryModel::getHitZoneBounds(model, PhysicsCollider::box),
            PhysXBoundaryModel::getHitZoneBounds(model, PhysicsCollider::sphere)});
        state.contacts.registerActor(actor, instance);
      }
    } else {
      auto& body = existing->second;
      if (auto* dynamic = body.dynamicBody()) {
        dynamic->setActorFlag(PxActorFlag::eDISABLE_GRAVITY, !body.gravityOverride.value_or(gravityEnabled));
      }
      if (body.primaryShape) {
        auto query = body.primaryShape->getQueryFilterData();
        const auto layer = instance->getGameplayLayer();
        const auto layerBit = scripting::LayerBit(layer);
        if (query.word2 != layerBit) {
          query.word2 = layerBit;
          body.primaryShape->setQueryFilterData(query);
        }
        auto simulation = body.primaryShape->getSimulationFilterData();
        const auto disabled = mLayerCollisions.DisabledAgainst(layer);
        if (simulation.word1 != layerBit || simulation.word2 != disabled) {
          simulation.word1 = layerBit;
          simulation.word2 = disabled;
          body.primaryShape->setSimulationFilterData(simulation);
        }
      }
      if (!trigger && (body.type == PhysicsBodyType::staticBody || body.type == PhysicsBodyType::none) && pose.isValid()) {
        const auto current = body.actor->getGlobalPose();
        if (current.p != pose.p || current.q != pose.q) body.actor->setGlobalPose(pose);
      }
    }
  }

  constexpr float fixedStep = 1.0f / 60.0f;
  state.accumulator += std::clamp(deltaTime, 0.0f, 4.0f * fixedStep);
  // CCD reports may be transient; keep them only until the next simulated frame.
  if (state.accumulator >= fixedStep) state.contacts.levelCcdFaces.clear();
  while (state.accumulator >= fixedStep) {
    if (beforeSubstep) beforeSubstep(fixedStep);
    for (const auto& entry : state.bodies) {
      const auto& body = entry.second;
      const auto instance = body.instance.lock();
      if (!instance) {
        continue;
      }
      if (body.type == PhysicsBodyType::kinematicBody || body.config.settings.role == PhysicsShapeRole::trigger) {
        const auto pose = getPose(*instance);
        if (pose.isValid()) {
          body.actor->is<PxRigidDynamic>()->setKinematicTarget(pose);
        }
      } else if (body.type == PhysicsBodyType::dynamicBody) {
        auto& actor = *body.actor->is<PxRigidDynamic>();
        updateCharacter(*instance, actor, body.config.settings, fixedStep);
      }
    }
    state.scene->simulate(fixedStep);
    state.scene->fetchResults(true);
    state.contacts.finishStep();
    state.accumulator -= fixedStep;
  }

  for (const auto& entry : state.bodies) {
    const auto& body = entry.second;
    if (body.type == PhysicsBodyType::dynamicBody) {
      if (auto instance = body.instance.lock()) {
        const auto pose = body.actor->getGlobalPose();
        if (instance->scriptPhysicsRotation) {
          const auto q = glm::quat(pose.q.w, pose.q.x, pose.q.y, pose.q.z);
          instance->setHierarchyWorldPose({fromPx(pose.p), scripting::detail::EulerDegrees(glm::mat3_cast(q)), instance->getScale()});
        } else instance->setWorldPosition(fromPx(pose.p));
      }
    }
  }
}
std::set<std::pair<int, int>> PhysXWorld::getInstanceContacts() const {
  std::set<std::pair<int, int>> result;
  if (!mState) return result;
  for (const auto& pair : mState->contacts.instances) {
    const auto* first = static_cast<AssimpInstance*>(pair.first->userData);
    const auto* second = static_cast<AssimpInstance*>(pair.second->userData);
    const auto a = mState->bodies.at(first).instance.lock();
    const auto b = mState->bodies.at(second).instance.lock();
    if (a && b) result.emplace(std::minmax(a->getInstanceIndexPosition(), b->getInstanceIndexPosition()));
  }
  return result;
}

std::set<std::pair<int, int>> PhysXWorld::getTriggerOverlaps() const {
  std::set<std::pair<int, int>> result;
  if (!mState) return result;
  const auto indexOf = [this](const PxActor* actor) -> std::optional<int> {
    if (actor == mState->levelActor) return 0;
    const auto body = mState->bodies.find(static_cast<const AssimpInstance*>(actor->userData));
    if (body != mState->bodies.end()) {
      if (const auto instance = body->second.instance.lock()) return instance->getInstanceIndexPosition();
    }
    return {};
  };
  for (const auto& [trigger, other] : mState->contacts.triggers) {
    const auto a = indexOf(trigger);
    const auto b = indexOf(other);
    if (a && b) result.emplace(*a, *b);
  }
  return result;
}

void PhysXWorld::beginScriptContactDelivery() { if (mState) mState->contacts.beginDelivery(); }
std::vector<PhysXScriptContact> PhysXWorld::takeScriptContacts() { return mState ? mState->contacts.take() : std::vector<PhysXScriptContact>{}; }

bool PhysXWorld::hasLevelContact(const AssimpInstance* instance) const {
  if (!mState) return false;
  const auto body = mState->bodies.find(instance);
  return body != mState->bodies.end() && mState->contacts.levelNormals.contains(body->second.actor);
}

bool PhysXWorld::hasWallContact(const AssimpInstance* instance, float minGroundNormalY) const {
  if (!mState) return false;
  const auto body = mState->bodies.find(instance);
  if (body == mState->bodies.end()) return false;
  const auto normal = mState->contacts.levelNormals.find(body->second.actor);
  return normal != mState->contacts.levelNormals.end() && normal->second + 0.001f < minGroundNormalY;
}

std::vector<std::array<glm::vec3, 3>> PhysXWorld::getContactTriangles() const {
  // Pending input geometry no longer matches the cooked mesh used by the contact reports.
  if (!mState || mLevelGeometryChanged || !mState->levelMesh) return {};

  const auto* mesh = mState->levelMesh;
  const auto* remap = mesh->getTrianglesRemap();
  std::set<PxU32> faces;
  for (const auto* reports : {&mState->contacts.levelFaces, &mState->contacts.levelCcdFaces}) {
    for (const auto& entry : *reports) faces.insert(entry.second.begin(), entry.second.end());
  }

  std::vector<std::array<glm::vec3, 3>> triangles;
  triangles.reserve(faces.size());
  for (const auto face : faces) {
    if (face >= mesh->getNbTriangles()) continue;
    const auto index = static_cast<std::size_t>(remap ? remap[face] : face) * 3;
    if (index + 2 >= mLevelIndices.size()) continue;
    triangles.push_back({mLevelVertices[mLevelIndices[index]], mLevelVertices[mLevelIndices[index + 1]],
                         mLevelVertices[mLevelIndices[index + 2]]});
  }
  return triangles;
}

std::optional<PhysXLevelHit> PhysXWorld::groundBelow(const AssimpInstance* instance) const {
  if (!mState) return {};
  if (!instance) return {};
  const auto* body = mState->findBody(*instance);
  if (!body || !body->config.settings.hasSimulationShape() || !body->config.settings.collideWithLevel) return {};
  const auto* shape = body->primaryShape;
  if (!shape || !shape->getFlags().isSet(PxShapeFlag::eSIMULATION_SHAPE)) return {};
  const auto bounds = PxShapeExt::getWorldBounds(*shape, *body->actor, 1.0f);
  auto origin = bounds.getCenter();
  return raycastLevel(fromPx(origin), origin.y - bounds.minimum.y + 0.1f);
}

std::optional<PhysXLevelHit> PhysXWorld::raycastLevel(const glm::vec3& origin, float distance) const {
  if (!mState || !mState->scene || !mState->levelMesh || !toPx(origin).isFinite() || !std::isfinite(distance) || distance <= 0) return {};
  RayFilter filter(levelQuery);
  PxQueryFilterData query(PxQueryFlag::eSTATIC | PxQueryFlag::ePREFILTER);
  PxRaycastBuffer hit;
  if (!mState->scene->raycast(toPx(origin), PxVec3(0, -1, 0), distance, hit,
      PxHitFlag::eDEFAULT | PxHitFlag::eFACE_INDEX, query, &filter) || !hit.hasBlock) return {};
  const auto face = hit.block.faceIndex;
  const auto* remap = mState->levelMesh->getTrianglesRemap();
  const int index = face < mState->levelMesh->getNbTriangles() ? static_cast<int>(remap ? remap[face] : face) : -1;
  return PhysXLevelHit{fromPx(hit.block.position), fromPx(hit.block.normal), index};
}

namespace {
std::optional<PhysXSceneQueryHit> raycastObjects(const PxScene* scene, const Bodies& bodies, glm::vec3 origin,
                                                 glm::vec3 direction, float distance, RayFilter& filter) {
  const auto ray = toPx(direction);
  if (!scene || !toPx(origin).isFinite() || !ray.isFinite() ||
      !std::isfinite(ray.magnitudeSquared()) || ray.magnitudeSquared() < 1e-10f ||
      !std::isfinite(distance) || distance <= 0) return {};
  PxQueryFilterData query(PxQueryFlag::eSTATIC | PxQueryFlag::eDYNAMIC | PxQueryFlag::ePREFILTER);
  PxRaycastBuffer hit;
  if (!scene->raycast(toPx(origin), ray.getNormalized(), distance, hit, PxHitFlag::eDEFAULT, query, &filter) ||
      !hit.hasBlock) return {};
  const auto body = bodies.find(static_cast<const AssimpInstance*>(hit.block.actor->userData));
  if (body == bodies.end()) return {};
  auto instance = body->second.instance.lock();
  if (!instance) return {};
  return PhysXSceneQueryHit{std::move(instance), fromPx(hit.block.position), fromPx(hit.block.normal), hit.block.distance};
}
} // namespace

namespace {
using scripting::ScriptPhysicsHit;
using scripting::ScriptPhysicsFilter;
using ResolveQueryObject = std::function<scripting::GameObjectId(const void*)>;

class GameplayQueryFilter final : public PxQueryFilterCallback {
public:
  GameplayQueryFilter(const ScriptPhysicsFilter& options, const ResolveQueryObject& resolve, bool touching)
      : mOptions(options), mResolve(resolve), mTouching(touching) {}

  PxQueryHitType::Enum preFilter(const PxFilterData&, const PxShape* shape, const PxRigidActor* actor, PxHitFlags&) override {
    const auto data = shape->getQueryFilterData();
    const auto hit = mTouching ? PxQueryHitType::eTOUCH : PxQueryHitType::eBLOCK;
    if (data.word0 & levelQuery) return mOptions.includeLevel ? hit : PxQueryHitType::eNONE;
    const auto mask = gameplayShapeQuery | (mOptions.includeTriggers ? gameplayTriggerQuery : 0u);
    if ((data.word0 & mask) && (data.word2 & mOptions.layers) && actor->userData && mResolve(actor->userData)) return hit;
    return PxQueryHitType::eNONE;
  }
  PxQueryHitType::Enum postFilter(const PxFilterData&, const PxQueryHit&, const PxShape*, const PxRigidActor*) override {
    return PxQueryHitType::eNONE;
  }

  template<class Hit>
  std::optional<ScriptPhysicsHit> convert(const Hit& hit) const {
    const auto mask = hit.shape->getQueryFilterData().word0;
    ScriptPhysicsHit result;
    result.level = (mask & levelQuery) != 0;
    result.trigger = (mask & gameplayTriggerQuery) != 0;
    if (!result.level) {
      result.object = mResolve(hit.actor->userData);
      if (!result.object) return {};
    }
    if constexpr (!std::is_same_v<Hit, PxOverlapHit>) {
      if (!std::isfinite(hit.distance)) return {};
      result.distance = hit.distance;
      result.initialOverlap = hit.hadInitialOverlap();
      if (hit.flags.isSet(PxHitFlag::ePOSITION)) result.position = fromPx(hit.position);
      if (hit.flags.isSet(PxHitFlag::eNORMAL)) result.normal = fromPx(hit.normal);
    } else result.initialOverlap = true;
    return result;
  }
private:
  const ScriptPhysicsFilter& mOptions;
  const ResolveQueryObject& mResolve;
  bool mTouching;
};

// PhysX traversal order is unspecified. Stream all candidates through a fixed
// touch buffer, retaining the best N under a deterministic comparator.
struct QueryResultLess {
  bool operator()(const ScriptPhysicsHit& a, const ScriptPhysicsHit& b) const {
    if (a.distance != b.distance) return a.distance < b.distance;
    if (a.level != b.level) return !a.level;
    return a.object < b.object;
  }
};

template<class Hit>
class QueryCollector final : public PxHitCallback<Hit> {
public:
  QueryCollector(unsigned maxHits, const GameplayQueryFilter& filter)
      : PxHitCallback<Hit>(nullptr, 32), mMaxHits(maxHits), mFilter(filter) {
    this->touches = mBuffer;
    mResults.reserve(maxHits);
  }
  PxAgain processTouches(const Hit* hits, PxU32 count) override {
    for (PxU32 i = 0; i < count; ++i) {
      auto value = mFilter.convert(hits[i]);
      if (!value) continue;
      if (mResults.size() == mMaxHits) {
        if (!mLess(*value, mResults.front())) continue;
        std::pop_heap(mResults.begin(), mResults.end(), mLess);
        mResults.back() = std::move(*value);
      } else mResults.push_back(std::move(*value));
      std::push_heap(mResults.begin(), mResults.end(), mLess);
    }
    return true;
  }
  std::vector<ScriptPhysicsHit> finish() {
    std::sort_heap(mResults.begin(), mResults.end(), mLess);
    return std::move(mResults);
  }
private:
  Hit mBuffer[32];
  unsigned mMaxHits;
  const GameplayQueryFilter& mFilter;
  QueryResultLess mLess;
  std::vector<ScriptPhysicsHit> mResults;
};
} // namespace

std::vector<scripting::ScriptPhysicsHit> PhysXWorld::queryGameplay(const scripting::detail::PhysicsQuery& query,
    const ScriptPhysicsFilter& options, const ResolveQueryObject& resolve) const {
  using scripting::detail::QueryShape;
  if (!mState || !mState->scene || !resolve || !scripting::IsFinite(query.center) ||
      !query.maxHits || query.maxHits > scripting::detail::MaxPhysicsQueryHits ||
      (!options.includeStatic && !options.includeDynamic)) return {};
  PxVec3 direction = toPx(query.direction);
  if (!query.overlap) {
    const auto magnitudeSquared = direction.magnitudeSquared();
    if (!std::isfinite(magnitudeSquared) || magnitudeSquared < 1e-10f ||
        !std::isfinite(query.distance) || query.distance <= 0) return {};
    direction.normalize();
  }
  const bool touching = query.multiple || query.overlap;
  GameplayQueryFilter filter(options, resolve, touching);
  PxQueryFlags flags = PxQueryFlag::ePREFILTER;
  if (options.includeStatic) flags |= PxQueryFlag::eSTATIC;
  if (options.includeDynamic) flags |= PxQueryFlag::eDYNAMIC;
  if (touching) flags |= PxQueryFlag::eNO_BLOCK;
  const PxQueryFilterData data(flags);
  constexpr auto hitFlags = PxHitFlag::eDEFAULT;
  const auto* scene = mState->scene;
  if (query.shape == QueryShape::Ray) {
    if (query.overlap) return {};
    if (touching) {
      QueryCollector<PxRaycastHit> hits(query.maxHits, filter);
      scene->raycast(toPx(query.center), direction, query.distance, hits, hitFlags, data, &filter);
      return hits.finish();
    }
    PxRaycastBuffer hit;
    scene->raycast(toPx(query.center), direction, query.distance, hit, hitFlags, data, &filter);
    if (hit.hasBlock) if (auto result = filter.convert(hit.block)) return {*result};
    return {};
  }
  if (!scripting::IsFinite(query.rotation)) return {};
  PxTransform pose(toPx(query.center), toPxRotation(query.rotation));
  PxGeometryHolder geometry;
  switch (query.shape) {
    case QueryShape::Sphere: {
      const PxSphereGeometry sphere(query.radius);
      if (!sphere.isValid()) return {};
      geometry.storeAny(sphere);
      break;
    }
    case QueryShape::Capsule: {
      const PxCapsuleGeometry capsule(query.radius, query.halfHeight);
      if (!capsule.isValid()) return {};
      geometry.storeAny(capsule);
      pose.q = pose.q * PxQuat(PxHalfPi, PxVec3(0, 0, 1)); // PhysX capsule's native axis is X.
      break;
    }
    case QueryShape::Box: {
      const PxBoxGeometry box(toPx(query.halfExtents));
      if (!box.isValid()) return {};
      geometry.storeAny(box);
      break;
    }
    default: return {};
  }
  if (!pose.isValid()) return {};
  if (query.overlap) {
    QueryCollector<PxOverlapHit> hits(query.maxHits, filter);
    scene->overlap(geometry.any(), pose, hits, data, &filter);
    return hits.finish();
  }
  if (touching) return {}; // Public sweep wrappers request a single blocking hit.
  PxSweepBuffer hit;
  scene->sweep(geometry.any(), pose, direction, query.distance, hit, hitFlags, data, &filter);
  if (hit.hasBlock) if (auto result = filter.convert(hit.block)) return {*result};
  return {};
}

std::optional<PhysXSceneQueryHit> PhysXWorld::raycastSceneShapes(const glm::vec3& origin, const glm::vec3& direction,
                                                                float distance, const AssimpInstance* ignore) const {
  if (!mState) return {};
  RayFilter filter(primaryShapeQuery, ignore);
  return raycastObjects(mState->scene, mState->bodies, origin, direction, distance, filter);
}

std::optional<PhysXSceneQueryHit> PhysXWorld::raycastGameplayLayers(const glm::vec3& origin, const glm::vec3& direction,
                                                                float distance, scripting::LayerMask layers, const AssimpInstance* ignore) const {
  if (!mState || !layers) return {};
  RayFilter filter(gameplayShapeQuery, ignore, nullptr, layers);
  return raycastObjects(mState->scene, mState->bodies, origin, direction, distance, filter);
}

std::optional<int> PhysXWorld::traceAudioPath(const glm::vec3& listener, const glm::vec3& source,
                                             const AssimpInstance* emitter, const AssimpInstance* listenerBody) const {
  const auto start = toPx(listener);
  const auto ray = toPx(source) - start;
  const float distance = ray.magnitude();
  if (!mState || !mState->scene || !start.isFinite() || !std::isfinite(distance) || distance <= 0.02f) return {};
  const auto direction = ray / distance;
  RayFilter filter(levelQuery | audioShapeQuery, emitter, listenerBody);
  PxQueryFilterData query(PxQueryFlag::eSTATIC | PxQueryFlag::eDYNAMIC | PxQueryFlag::ePREFILTER);
  PxRaycastBuffer hit;
  if (!mState->scene->raycast(start + 0.01f * direction, direction, distance - 0.02f, hit,
                            PxHitFlag::eMESH_BOTH_SIDES | PxHitFlag::eFACE_INDEX, query, &filter) || !hit.hasBlock) return {};
  if (hit.block.actor != mState->levelActor || !mState->levelMesh || hit.block.faceIndex >= mState->levelMesh->getNbTriangles()) return -1;
  const auto* remap = mState->levelMesh->getTrianglesRemap();
  return static_cast<int>(remap ? remap[hit.block.faceIndex] : hit.block.faceIndex);
}

std::optional<PhysXHitZoneHit> PhysXWorld::raycastHitZones(const glm::vec3& origin, const glm::vec3& direction,
                                                        float distance, const AssimpInstance* ignore) const {
  const auto ray = toPx(direction);
  if (!mState || !mState->scene || !toPx(origin).isFinite() || !ray.isFinite() ||
      ray.magnitudeSquared() < 1e-10f || !std::isfinite(distance) || distance <= 0) return {};
  const auto unitRay = ray.getNormalized();
  HitZoneRayFilter filter(mState->bodies, toPx(origin), unitRay, distance, ignore);
  PxQueryFilterData query(PxQueryFlag::eSTATIC | PxQueryFlag::eDYNAMIC | PxQueryFlag::ePREFILTER);
  PxRaycastBuffer hit;
  if (!mState->scene->raycast(toPx(origin), unitRay, distance, hit, PxHitFlag::eDEFAULT, query, &filter) ||
      !hit.hasBlock || !hit.block.actor->userData) return {};
  const auto actor = static_cast<AssimpInstance*>(hit.block.actor->userData);
  auto instance = mState->bodies.at(actor).instance.lock();
  if (!instance) return {};
  return PhysXHitZoneHit{instance, hit.block.shape->getQueryFilterData().word1,
                         fromPx(hit.block.position), hit.block.distance};
}
#else
struct PhysXWorld::State {};
std::optional<int> PhysXWorld::traceAudioPath(const glm::vec3&, const glm::vec3&, const AssimpInstance*,
                                            const AssimpInstance*) const { return {}; }
PhysXWorld::PhysXWorld() = default;
PhysXWorld::~PhysXWorld() = default;
void PhysXWorld::update(const std::vector<std::shared_ptr<AssimpInstance>>&, float, bool, bool, const std::function<void(float)>&) {}
struct PhysXWorld::PreparedLevel {};
std::shared_ptr<const PhysXWorld::PreparedLevel> PhysXWorld::prepareLevel(const std::vector<glm::vec3>&,
    const std::vector<std::uint32_t>&) { return std::make_shared<PreparedLevel>(); }
void PhysXWorld::activateLevel(std::shared_ptr<const PreparedLevel>) {}
void PhysXWorld::setLevelGeometry(std::vector<glm::vec3>, std::vector<std::uint32_t>) {}
void PhysXWorld::clear(bool) {}
void PhysXWorld::replacePlayScene(std::span<const AssimpInstance* const>, std::shared_ptr<const PreparedLevel>) {}
std::optional<glm::vec3> PhysXWorld::getScriptVelocity(const AssimpInstance&) const { return {}; }
bool PhysXWorld::setScriptVelocity(AssimpInstance&, glm::vec3) { return false; }
bool PhysXWorld::addScriptForce(AssimpInstance&, glm::vec3) { return false; }
std::optional<scripting::ScriptBodyState> PhysXWorld::getScriptBodyState(const AssimpInstance&) const { return {}; }
bool PhysXWorld::applyScriptBodyCommand(AssimpInstance&, const scripting::detail::BodyCommand&) { return false; }
bool PhysXWorld::isScriptGrounded(const AssimpInstance&, float) const { return false; }
bool PhysXWorld::supportsScriptNavigation(const AssimpInstance&) const { return false; }
void PhysXWorld::setScriptNavigationOwnership(AssimpInstance&, bool) noexcept {}
bool PhysXWorld::supportsScriptNavigationTurning(AssimpInstance&) const { return false; }
std::optional<float> PhysXWorld::scriptNavigationObstacleDistance(const AssimpInstance&, glm::vec3) const { return {}; }
bool PhysXWorld::isScriptNavigationSegmentClear(AssimpInstance&, glm::vec3, glm::vec3, bool) const { return false; }
bool PhysXWorld::tryMoveScriptNavigation(AssimpInstance&, glm::vec3, std::optional<float>) { return false; }
bool PhysXWorld::isScriptCollisionEnabled(const AssimpInstance&) const { return false; }
std::vector<scripting::ScriptPhysicsHit> PhysXWorld::queryGameplay(const scripting::detail::PhysicsQuery&,
    const scripting::ScriptPhysicsFilter&, const std::function<scripting::GameObjectId(const void*)>&) const { return {}; }
bool PhysXWorld::drivesTransform(const AssimpInstance*) const { return false; }
std::set<std::pair<int, int>> PhysXWorld::getInstanceContacts() const { return {}; }
std::set<std::pair<int, int>> PhysXWorld::getTriggerOverlaps() const { return {}; }
void PhysXWorld::beginScriptContactDelivery() {}
std::vector<PhysXScriptContact> PhysXWorld::takeScriptContacts() { return {}; }
bool PhysXWorld::hasLevelContact(const AssimpInstance*) const { return false; }
bool PhysXWorld::hasWallContact(const AssimpInstance*, float) const { return false; }
std::vector<std::array<glm::vec3, 3>> PhysXWorld::getContactTriangles() const { return {}; }
std::optional<PhysXLevelHit> PhysXWorld::groundBelow(const AssimpInstance*) const { return {}; }
std::optional<PhysXLevelHit> PhysXWorld::raycastLevel(const glm::vec3&, float) const { return {}; }
std::optional<PhysXSceneQueryHit> PhysXWorld::raycastSceneShapes(const glm::vec3&, const glm::vec3&, float,
                                                                const AssimpInstance*) const { return {}; }
std::optional<PhysXSceneQueryHit> PhysXWorld::raycastGameplayLayers(const glm::vec3&, const glm::vec3&, float,
                                                          scripting::LayerMask, const AssimpInstance*) const { return {}; }
std::optional<PhysXHitZoneHit> PhysXWorld::raycastHitZones(const glm::vec3&, const glm::vec3&, float,
                                                         const AssimpInstance*) const { return {}; }
#endif


bool PhysXWorld::isAudioPathBlocked(const glm::vec3& listener, const glm::vec3& source,
                                   const AssimpInstance* emitter, const AssimpInstance* listenerBody) const {
  return traceAudioPath(listener, source, emitter, listenerBody).has_value();
}
