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
  if (velocity.isFinite() && velocity != currentVelocity) {
    actor.setLinearVelocity(velocity);
  }

  // Rotation is controlled by the instance, not by contact torques.
  const auto rotation = toPxRotation(settings.colliderRotation(instance.getRotation()));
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
constexpr PxU32 levelShape = 1;
constexpr PxU32 ignoreLevel = 2;

class RayFilter : public PxQueryFilterCallback {
public:
  explicit RayFilter(PxU32 mask, const AssimpInstance* ignore = nullptr, const AssimpInstance* ignore2 = nullptr)
      : mask(mask), ignore(ignore), ignore2(ignore2) {}
  PxQueryHitType::Enum preFilter(const PxFilterData&, const PxShape* shape, const PxRigidActor* actor,
                                PxHitFlags&) override {
    return (shape->getQueryFilterData().word0 & mask) && (!ignore || actor->userData != ignore) &&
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
};

PxFilterFlags contactFilter(PxFilterObjectAttributes attributes0, PxFilterData data0,
                            PxFilterObjectAttributes attributes1, PxFilterData data1,
                            PxPairFlags& flags, const void* block, PxU32 size) {
  if (((data0.word0 & levelShape) && (data1.word0 & ignoreLevel)) ||
      ((data1.word0 & levelShape) && (data0.word0 & ignoreLevel))) return PxFilterFlag::eSUPPRESS;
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
  const auto result = PxDefaultSimulationFilterShader(attributes0, data0, attributes1, data1, flags, block, size);
  flags |= PxPairFlag::eDETECT_CCD_CONTACT | PxPairFlag::eNOTIFY_TOUCH_FOUND |
           PxPairFlag::eNOTIFY_TOUCH_PERSISTS | PxPairFlag::eNOTIFY_TOUCH_LOST |
           PxPairFlag::eNOTIFY_CONTACT_POINTS | PxPairFlag::eNOTIFY_TOUCH_CCD;
  return result;
}

class ContactListener : public PxSimulationEventCallback {
public:
  std::set<std::pair<const PxActor*, const PxActor*>> instances;
  std::set<std::pair<const PxActor*, const PxActor*>> triggers;
  std::unordered_map<const PxActor*, float> levelNormals;
  // Sleeping pairs don't send PERSISTS. Keep their most recent discrete report.
  std::unordered_map<const PxActor*, std::set<PxU32>> levelFaces;
  std::unordered_map<const PxActor*, std::set<PxU32>> levelCcdFaces;

  void forget(const PxActor* actor) {
    levelFaces.erase(actor);
    levelCcdFaces.erase(actor);
    levelNormals.erase(actor);
    for (auto* pairs : {&instances, &triggers}) {
      std::erase_if(*pairs, [actor](const auto& pair) { return pair.first == actor || pair.second == actor; });
    }
  }

  void onConstraintBreak(PxConstraintInfo*, PxU32) override {}
  void onWake(PxActor**, PxU32) override {}
  void onSleep(PxActor**, PxU32) override {}
  void onTrigger(PxTriggerPair* pairs, PxU32 count) override {
    for (PxU32 i = 0; i < count; ++i) {
      const auto& report = pairs[i];
      if (report.flags & (PxTriggerPairFlag::eREMOVED_SHAPE_TRIGGER | PxTriggerPairFlag::eREMOVED_SHAPE_OTHER)) continue;
      const std::pair<const PxActor*, const PxActor*> pair(report.triggerActor, report.otherActor);
      if (report.status == PxPairFlag::eNOTIFY_TOUCH_FOUND) triggers.insert(pair);
      if (report.status == PxPairFlag::eNOTIFY_TOUCH_LOST) triggers.erase(pair);
    }
  }
  void onAdvance(const PxRigidBody* const*, const PxTransform*, const PxU32) override {}
  void onContact(const PxContactPairHeader& header, const PxContactPair* pairs, PxU32 count) override {
    if (header.flags & (PxContactPairHeaderFlag::eREMOVED_ACTOR_0 | PxContactPairHeaderFlag::eREMOVED_ACTOR_1)) {
      return;
    }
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
  Bodies bodies;
  float accumulator = 0.0f;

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
    if (levelActor) levelActor->release();
    if (levelMesh) levelMesh->release();
    if (material) material->release();
    if (scene) scene->release();
    if (dispatcher) dispatcher->release();
    if (physics) physics->release();
    if (foundation) foundation->release();
  }

  void replaceLevel(const std::vector<glm::vec3>& vertices, const std::vector<std::uint32_t>& indices) {
    if (levelActor) {
      contacts.forget(levelActor);
      levelActor->release();
      levelActor = nullptr;
    }
    contacts.levelNormals.clear();
    contacts.levelFaces.clear();
    contacts.levelCcdFaces.clear();
    if (levelMesh) {
      levelMesh->release();
      levelMesh = nullptr;
    }
    if (indices.empty()) {
      return;
    }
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
    auto* mesh = PxCreateTriangleMesh(params, description, physics->getPhysicsInsertionCallback());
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
    } else {
      Logger::log(1, "PhysX could not create the level collision actor\n");
    }
  }

  PxRigidActor* createActor(const ModelSettings& model, const PhysXBoundary& boundary, float scale,
                            const PxTransform& pose, bool gravityEnabled, PxShape*& primaryShape) {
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
      const auto flags = trigger ? PxShapeFlag::eTRIGGER_SHAPE : settings.role == PhysicsShapeRole::sceneQuery ?
          PxShapeFlag::eSCENE_QUERY_SHAPE : PxShapeFlags(PxShapeFlag::eSIMULATION_SHAPE | PxShapeFlag::eSCENE_QUERY_SHAPE);
      const bool box = settings.collider == PhysicsCollider::box;
      auto* shape = box ? physics->createShape(PxBoxGeometry(toPx(boundary.halfExtents * scale)), *material, true, flags) :
          physics->createShape(PxCapsuleGeometry(boundary.radius * scale, boundary.cylinderHeight * 0.5f * scale),
                               *material, true, flags);
      const PxTransform localPose(toPx(boundary.center * scale),
          box ? PxQuat(PxIdentity) : PxQuat(PxHalfPi, PxVec3(0, 0, 1)));
      if (!shape || !localPose.isValid()) {
        if (shape) shape->release();
        actor->release();
        return nullptr;
      }
      shape->setLocalPose(localPose);
      shape->setSimulationFilterData(PxFilterData(settings.collideWithLevel ? 0 : ignoreLevel, 0, 0, 0));
      if (settings.role == PhysicsShapeRole::sceneQuery) {
        shape->setQueryFilterData(PxFilterData(primaryShapeQuery, 0, 0, 0));
      } else if (!trigger) {
        shape->setQueryFilterData(PxFilterData(audioShapeQuery, 0, 0, 0));
      }
      const bool attached = actor->attachShape(*shape);
      if (attached) primaryShape = shape;
      shape->release();
      if (!attached || (type == PhysicsBodyType::dynamicBody &&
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
PhysXWorld::~PhysXWorld() = default;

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
    if (restoreTransforms && body.type == PhysicsBodyType::dynamicBody) {
      if (auto instance = body.instance.lock()) {
        // Preserve the original heading as well as the visible orientation.
        instance->setWorldPosition(body.initialTransform.position);
        instance->setRotation(body.initialTransform.rotation);
      }
    }
    body.actor->release();
  }
  mState->bodies.clear();
  mState->contacts.instances.clear();
  mState->contacts.triggers.clear();
  mState->contacts.levelNormals.clear();
  mState->contacts.levelFaces.clear();
  mState->contacts.levelCcdFaces.clear();
  mState->accumulator = 0.0f;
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
                        float deltaTime, bool playing, bool gravityEnabled) {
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
    mState = std::make_unique<State>();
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
    mLevelGeometryChanged = false;
  }
  if (!playing) return;
  std::unordered_map<const AssimpInstance*, InstanceTransform> originalTransforms;
  for (auto it = state.bodies.begin(); it != state.bodies.end();) {
    const auto instance = it->second.instance.lock();
    if (!instance || !active.count(instance.get()) ||
        !it->second.config.matches(instance->getModel()->getModelSettings()) ||
        PhysXBoundaryModel::getScale(instance->getScale()) != it->second.scale) {
      if (instance && active.count(instance.get()) && it->second.type == PhysicsBodyType::dynamicBody) {
        originalTransforms.emplace(instance.get(), it->second.initialTransform);
      }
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
      if (auto* actor = state.createActor(model, boundary, scale, pose, gravityEnabled, primaryShape)) {
        actor->userData = instance.get();
        const auto original = originalTransforms.find(instance.get());
        const auto initialTransform = original != originalTransforms.end() ? original->second :
            InstanceTransform{instance->getWorldPosition(), instance->getRotation()};
        state.bodies.emplace(instance.get(), Body{instance, actor, type, scale, initialTransform, primaryShape,
            BodyConfig::from(model), PhysXBoundaryModel::getHitZoneBounds(model, PhysicsCollider::box),
            PhysXBoundaryModel::getHitZoneBounds(model, PhysicsCollider::sphere)});
      }
    } else if (!trigger && (type == PhysicsBodyType::staticBody || type == PhysicsBodyType::none) && pose.isValid()) {
      auto* actor = existing->second.actor;
      const auto current = actor->getGlobalPose();
      if (current.p != pose.p || current.q != pose.q) {
        actor->setGlobalPose(pose);
      }
    }
  }

  constexpr float fixedStep = 1.0f / 60.0f;
  state.accumulator += std::clamp(deltaTime, 0.0f, 4.0f * fixedStep);
  // CCD reports may be transient; keep them only until the next simulated frame.
  if (state.accumulator >= fixedStep) state.contacts.levelCcdFaces.clear();
  while (state.accumulator >= fixedStep) {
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
        actor.setActorFlag(PxActorFlag::eDISABLE_GRAVITY, !gravityEnabled);
        updateCharacter(*instance, actor, body.config.settings, fixedStep);
      }
    }
    state.scene->simulate(fixedStep);
    state.scene->fetchResults(true);
    state.accumulator -= fixedStep;
  }

  for (const auto& entry : state.bodies) {
    const auto& body = entry.second;
    if (body.type == PhysicsBodyType::dynamicBody) {
      if (auto instance = body.instance.lock()) {
        const auto pose = body.actor->getGlobalPose();
        instance->setWorldPosition(glm::vec3(pose.p.x, pose.p.y, pose.p.z));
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
  const auto body = mState->bodies.find(instance);
  if (body == mState->bodies.end() || !body->second.config.settings.hasSimulationShape() ||
      !body->second.config.settings.collideWithLevel) return {};
  const auto* shape = body->second.primaryShape;
  if (!shape) return {};
  const auto bounds = PxShapeExt::getWorldBounds(*shape, *body->second.actor, 1.0f);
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

std::optional<PhysXSceneQueryHit> PhysXWorld::raycastSceneShapes(const glm::vec3& origin, const glm::vec3& direction,
                                                                float distance, const AssimpInstance* ignore) const {
  const auto ray = toPx(direction);
  if (!mState || !mState->scene || !toPx(origin).isFinite() || !ray.isFinite() ||
      !std::isfinite(ray.magnitudeSquared()) || ray.magnitudeSquared() < 1e-10f ||
      !std::isfinite(distance) || distance <= 0) return {};
  RayFilter filter(primaryShapeQuery, ignore);
  PxQueryFilterData query(PxQueryFlag::eSTATIC | PxQueryFlag::eDYNAMIC | PxQueryFlag::ePREFILTER);
  PxRaycastBuffer hit;
  if (!mState->scene->raycast(toPx(origin), ray.getNormalized(), distance, hit, PxHitFlag::eDEFAULT, query, &filter) ||
      !hit.hasBlock) return {};
  const auto body = mState->bodies.find(static_cast<const AssimpInstance*>(hit.block.actor->userData));
  if (body == mState->bodies.end()) return {};
  auto instance = body->second.instance.lock();
  if (!instance) return {};
  return PhysXSceneQueryHit{std::move(instance), fromPx(hit.block.position), fromPx(hit.block.normal), hit.block.distance};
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
void PhysXWorld::update(const std::vector<std::shared_ptr<AssimpInstance>>&, float, bool, bool) {}
void PhysXWorld::setLevelGeometry(std::vector<glm::vec3>, std::vector<std::uint32_t>) {}
void PhysXWorld::clear(bool) {}
bool PhysXWorld::drivesTransform(const AssimpInstance*) const { return false; }
std::set<std::pair<int, int>> PhysXWorld::getInstanceContacts() const { return {}; }
std::set<std::pair<int, int>> PhysXWorld::getTriggerOverlaps() const { return {}; }
bool PhysXWorld::hasLevelContact(const AssimpInstance*) const { return false; }
bool PhysXWorld::hasWallContact(const AssimpInstance*, float) const { return false; }
std::vector<std::array<glm::vec3, 3>> PhysXWorld::getContactTriangles() const { return {}; }
std::optional<PhysXLevelHit> PhysXWorld::groundBelow(const AssimpInstance*) const { return {}; }
std::optional<PhysXLevelHit> PhysXWorld::raycastLevel(const glm::vec3&, float) const { return {}; }
std::optional<PhysXSceneQueryHit> PhysXWorld::raycastSceneShapes(const glm::vec3&, const glm::vec3&, float,
                                                                const AssimpInstance*) const { return {}; }
std::optional<PhysXHitZoneHit> PhysXWorld::raycastHitZones(const glm::vec3&, const glm::vec3&, float,
                                                         const AssimpInstance*) const { return {}; }
#endif


bool PhysXWorld::isAudioPathBlocked(const glm::vec3& listener, const glm::vec3& source,
                                   const AssimpInstance* emitter, const AssimpInstance* listenerBody) const {
  return traceAudioPath(listener, source, emitter, listenerBody).has_value();
}
