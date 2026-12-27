#include "ScriptRuntime.h"
#include "../tools/SceneObjectIds.h"
#include "../model/HierarchyPose.h"

#include <algorithm>
#include <exception>
#include <limits>
#include <stdexcept>

#include "../tools/Logger.h"

namespace scripting {
namespace {

struct NamedTimer {
  double duration = 0, elapsed = 0;
  std::uint64_t changedFrame = 0, revision = 0;
  bool repeat = false, paused = false, expired = false;
};

struct ActiveComponent {
  std::string classId;
  ScriptVariables properties;
  ScriptPropertyMetadataMap metadata;
  std::unique_ptr<ScriptComponent> script;
  bool initialized = false, started = false, enabled = true, liveEnabled = false, healthy = true;
  std::set<std::string, std::less<>> subscriptions;
  std::map<UIId, unsigned> uiSubscriptions;
  std::map<std::string, NamedTimer, std::less<>> timers;
  std::uint64_t timerRevision = 0;
  bool CanDispatch() const { return started && liveEnabled && enabled && healthy; }
};

constexpr std::size_t MaxPreparedPrefabNodes = 128; // Internal host limit, including the root.
constexpr std::size_t MaxPersistentObjects = 32;
constexpr unsigned MaxNavigationOwners = 32;
constexpr unsigned MaxNavigationClearanceTests = 128;
constexpr unsigned MaxAlternateRouteTests = 96;
constexpr unsigned MaxNavigationLookaheadTests = 128;
constexpr double ObstacleBuffer = 0.025;

// Leave room to brake after a full substep at this speed.
double BrakingSpeed(double distance, double braking, double dt) {
  const double step = braking * dt;
  const double twice = 2 * braking * distance;
  return twice / (std::sqrt(step * step + twice) + step);
}
constexpr double NavigationEpsilon = 1e-5;

struct NavigationAgent {
  ActiveComponent* owner; // Component slots never move after AddActor finishes.
  ScriptNavigationState state = ScriptNavigationState::Idle;
  navigation::FollowerSettings settings;
  double groundOffset = 0;
  double rampSpeed = 0;
  float projectionTolerance = 1, replanInterval = 0, obstacleLookahead = 0;
  double replanDue = 0;
  bool localDetours = false;
  bool proactiveDetours = false, proactivePending = false, proactiveAttempted = false;
  bool replanOnBlock = false, replanPending = false, replanAttempted = false;

  void SetState(ScriptNavigationState nextState) {
    state = nextState;
    if (state != ScriptNavigationState::Moving) {
      rampSpeed = 0;
      proactivePending = false;
    }
  }
  glm::vec3 destination{0};
  std::vector<glm::vec3> path;
  std::vector<double> suffixDistance;
  std::size_t next = 0;

  glm::dvec3 Target(std::size_t index) const {
    auto point = glm::dvec3(path[index]);
    point.y += groundOffset;
    return point;
  }
  double Remaining(glm::vec3 current) const {
    return next < path.size() ? glm::distance(glm::dvec3(current), Target(next)) + suffixDistance[next] : 0.0;
  }
};

// One faulty native callback must not stop other scripts or the editor.
template<class Call>
bool Invoke(const std::string& classId, const char* phase, Call&& call) {
  try {
    call();
    return true;
  } catch (const std::exception& error) {
    Logger::log(1, "Script %s: %s failed: %s\n", classId.c_str(), phase, error.what());
  } catch (...) {
    Logger::log(1, "Script %s: %s failed with an unknown exception\n", classId.c_str(), phase);
  }
  return false;
}

using scene_object_ids::MaxParentDepth;

using namespace hierarchy_pose;

bool ValidEventName(std::string_view name) { return !name.empty() && name.size() <= 96 && IsValidName(name); }
} // namespace

struct ScriptActorState {
  const void* ownerKey;
  ScriptRuntime* runtime;
  GameObjectId id;
  std::string name, tag;
  unsigned layer = 0;
  std::unique_ptr<ScriptActor> actor;
  ScriptVariables variables;
  std::vector<ActiveComponent> components;
  glm::vec3 initialLocation, initialRotation;
  float initialScale = 1;
  bool changedLocation = false, changedRotation = false, changedScale = false;
  bool active = true, spawned = false, destroyPending = false, destroyed = false, persistent = false;
  std::string prefabReferenceKey;
  std::optional<NavigationAgent> navigation;

  void ReleaseNavigation() noexcept {
    if (!navigation) return;
    actor->SetNavigationOwnership(false);
    navigation.reset();
    --runtime->mNavigationOwners;
  }
  bool CommandNavigation(ActiveComponent* owner, detail::NavigationOp op, glm::vec3 point, float value, bool automatic = false) {
    using Op = detail::NavigationOp;
    using Status = ScriptNavigationState;
    if (!CanUseUI() || !owner || !owner->liveEnabled || !owner->healthy) return false;
    if (op == Op::Enable) {
      if (navigation) return navigation->owner == owner;
      if (persistent || parent || !children.empty() || !runtime->mWorld.findNavigationPath ||
          runtime->mNavigationOwners >= MaxNavigationOwners || !actor->SupportsNavigation()) return false;
      auto defaults = actor->NavigationDefaults();
      if (!defaults.IsValid()) defaults = {};
      if (defaults.turnSpeed > 0 && !actor->SupportsNavigationTurning()) return false;
      navigation.emplace(NavigationAgent{.owner = owner, .settings = defaults});
      actor->SetNavigationOwnership(true);
      ++runtime->mNavigationOwners;
      return true;
    }
    if (!navigation || navigation->owner != owner) return false;
    auto& agent = *navigation;
    switch (op) {
      case Op::Disable: ReleaseNavigation(); return true;
      case Op::Speed:
        if (!navigation::FollowerSettings::ValidSpeed(value)) return false;
        agent.settings.speed = value; return true;
      case Op::Acceleration:
        if (!navigation::FollowerSettings::ValidAcceleration(value)) return false;
        agent.settings.acceleration = value; return true;
      case Op::Deceleration:
        if (!navigation::FollowerSettings::ValidDeceleration(value)) return false;
        agent.settings.deceleration = value; return true;
      case Op::TurnSpeed:
        if (!navigation::FollowerSettings::ValidTurnSpeed(value) ||
            (value > 0 && !actor->SupportsNavigationTurning())) return false;
        agent.settings.turnSpeed = value; return true;
      case Op::ReplanOnBlock:
        if (value != 0 && (value != 1 || !runtime->mWorld.navigationGraph)) return false;
        agent.replanOnBlock = value != 0;
        if (!agent.replanOnBlock && agent.replanInterval == 0) agent.replanPending = false;
        return true;
      case Op::ReplanInterval:
        if (value != 0 && (!(value >= 0.25f && value <= 10) || !runtime->mWorld.navigationGraph)) return false;
        if (value != agent.replanInterval) {
          agent.replanPending = false;
          agent.replanDue = 0;
          agent.replanInterval = value;
          // Enabling periodic retries on an already blocked route is intentional.
          if (value > 0 && agent.state == Status::Blocked) {
            agent.replanPending = true;
            agent.replanDue = runtime->mTime.gameTime + value;
          }
        }
        return true;
      case Op::LocalDetours:
        if (value != 0 && (value != 1 || !runtime->mWorld.navigationGraph)) return false;
        agent.localDetours = value != 0; return true;
      case Op::ObstacleLookahead:
        if (value != 0 && !(value >= 0.25f && value <= 4)) return false;
        agent.obstacleLookahead = value;
        if (value == 0) agent.proactivePending = false;
        return true;
      case Op::ProactiveDetours:
        if (value != 0 && (value != 1 || !runtime->mWorld.navigationGraph)) return false;
        agent.proactiveDetours = value != 0;
        if (!agent.proactiveDetours) agent.proactivePending = false;
        return true;
      case Op::StoppingDistance:
        if (!navigation::FollowerSettings::ValidStoppingDistance(value)) return false;
        agent.settings.stoppingDistance = value;
        if (agent.state == Status::Reached && agent.Remaining(actor->GetLocation()) > value + NavigationEpsilon)
          agent.state = Status::Moving;
        return true;
      case Op::Destination:
      case Op::ClearDestination:
      case Op::AlternateDestination: {
        if (!actor->SupportsNavigation()) return false;
        const auto start = actor->GetLocation();
        std::vector<glm::vec3> path;
        if (op == Op::AlternateDestination) {
          const auto& graph = runtime->mWorld.navigationGraph;
          if (!graph || !std::isfinite(value) || value < 0 || value > 100 ||
              runtime->mNewNavigationQueries >= 4 || runtime->mNavigationClearanceTests >= MaxNavigationClearanceTests ||
              (agent.settings.turnSpeed > 0 && !actor->SupportsNavigationTurning())) return false;
          ++runtime->mNewNavigationQueries;
          unsigned checks = 0;
          const auto check = [&](glm::vec3 from, glm::vec3 to, double offset) -> std::optional<bool> {
            if (checks == MaxAlternateRouteTests || runtime->mNavigationClearanceTests == MaxNavigationClearanceTests) return {};
            const double fromY = double(from.y) + offset, toY = double(to.y) + offset;
            if (std::abs(fromY) > (std::numeric_limits<float>::max)() || std::abs(toY) > (std::numeric_limits<float>::max)()) return false;
            from.y = static_cast<float>(fromY);
            to.y = static_cast<float>(toY);
            ++checks;
            ++runtime->mNavigationClearanceTests;
            return actor->NavigationSegmentClear(from, to, agent.settings.turnSpeed > 0);
          };
          path = graph->FindClearPath(start, point, value, check);
          if (path.empty() && agent.localDetours && checks < MaxAlternateRouteTests &&
              runtime->mNavigationClearanceTests < MaxNavigationClearanceTests)
            path = graph->FindLocalDetour(start, point, value, check);
        } else path = runtime->FindNavigationPath(start, point, value);
        if (path.empty()) return false;
        const double offset = double(start.y) - path.front().y;
        std::vector<double> suffix(path.size(), 0.0);
        for (auto p : path) if (!IsFinite(p) || std::abs(double(p.y) + offset) > (std::numeric_limits<float>::max)()) return false;
        for (auto i = path.size() - 1; i > 0; --i)
          suffix[i - 1] = suffix[i] + glm::distance(glm::dvec3(path[i - 1]), glm::dvec3(path[i]));
        if (op == Op::ClearDestination) {
          if (path.size() > MaxNavigationClearanceTests - runtime->mNavigationClearanceTests) return false;
          if (agent.settings.turnSpeed > 0 && !actor->SupportsNavigationTurning()) return false;
          auto previous = start;
          for (auto waypoint : path) {
            waypoint.y = static_cast<float>(double(waypoint.y) + offset);
            ++runtime->mNavigationClearanceTests;
            if (!actor->NavigationSegmentClear(previous, waypoint, agent.settings.turnSpeed > 0)) return false;
            previous = waypoint;
          }
        }
        agent.replanPending = agent.proactivePending = false;
        if (!automatic) {
          agent.proactiveAttempted = false;
          agent.replanAttempted = false;
          agent.replanDue = 0;
        }
        agent.projectionTolerance = value;
        agent.destination = point;
        agent.groundOffset = offset;
        agent.path = std::move(path);
        agent.suffixDistance = std::move(suffix);
        agent.next = 0;
        agent.rampSpeed = 0;
        agent.SetState(agent.Remaining(start) <= agent.settings.stoppingDistance + NavigationEpsilon ? Status::Reached : Status::Moving);
        return true;
      }
      case Op::Stop:
        if (agent.state != Status::Moving && agent.state != Status::Blocked) return false;
        agent.replanPending = false;
        agent.SetState(Status::Stopped); return true;
      case Op::Resume:
        if (agent.state != Status::Stopped && agent.state != Status::Blocked) return false;
        if (!actor->SupportsNavigation()) return false;
        agent.replanPending = false;
        agent.state = Status::Moving; return true;
      default: return false;
    }
  }
  void ProcessNavigationReplan() {
    if (!navigation) return;
    auto& agent = *navigation;
    if (agent.proactivePending) {
      if (!CanUseUI() || !agent.owner->CanDispatch() || agent.state != ScriptNavigationState::Moving) {
        agent.proactivePending = false;
      } else if (runtime->mNewNavigationQueries < 4 && runtime->mNavigationClearanceTests < MaxNavigationClearanceTests) {
        agent.proactivePending = false;
        agent.proactiveAttempted = true;
        const double speed = agent.rampSpeed;
        if (CommandNavigation(agent.owner, detail::NavigationOp::AlternateDestination,
                              agent.destination, agent.projectionTolerance, true) && agent.state == ScriptNavigationState::Moving)
          agent.rampSpeed = speed;
      }
    }
    if (!agent.replanPending) return;
    if (!CanUseUI() || !agent.owner->CanDispatch() || agent.state != ScriptNavigationState::Blocked) {
      agent.replanPending = false;
      return;
    }
    const double now = runtime->mTime.gameTime;
    if (agent.replanInterval > 0 && (runtime->mTime.delta <= 0 || now < agent.replanDue)) return;
    // Do not spend the attempt if an explicit request already used the frame budget.
    if (runtime->mNewNavigationQueries >= 4 || runtime->mNavigationClearanceTests >= MaxNavigationClearanceTests) return;
    agent.replanPending = false;
    agent.replanAttempted = true;
    const bool accepted = CommandNavigation(agent.owner, detail::NavigationOp::AlternateDestination,
                                            agent.destination, agent.projectionTolerance, true);
    if (agent.replanInterval > 0) {
      agent.replanDue = now + agent.replanInterval;
      agent.replanPending = !accepted;
    }
  }
  void BlockNavigation(NavigationAgent& agent) {
    agent.SetState(ScriptNavigationState::Blocked);
    if (agent.replanInterval > 0) {
      agent.replanPending = true;
      agent.replanDue = runtime->mTime.gameTime + agent.replanInterval;
    } else agent.replanPending = agent.replanOnBlock && !agent.replanAttempted;
  }
  void StepNavigation(float dt) {
    using Status = ScriptNavigationState;
    if (!navigation) return;
    if (!active || destroyed || destroyPending || !navigation->owner->CanDispatch()) { ReleaseNavigation(); return; }
    auto& agent = *navigation;
    if (agent.state != Status::Moving) return;
    const auto at = actor->GetLocation();
    if (!IsFinite(at) || !actor->SupportsNavigation()) { agent.SetState(Status::Blocked); return; }
    while (agent.next < agent.path.size() && glm::distance(glm::dvec3(at), agent.Target(agent.next)) <= NavigationEpsilon)
      ++agent.next;
    const double remaining = agent.Remaining(at);
    if (remaining <= agent.settings.stoppingDistance + NavigationEpsilon) { agent.SetState(Status::Reached); return; }
    const auto delta = agent.Target(agent.next) - glm::dvec3(at);
    const double length = glm::length(delta);
    // Never cut across a corner or overwrite an earlier, unsimulated target.
    const double targetSpeed = agent.settings.speed;
    agent.rampSpeed = agent.settings.acceleration == 0 ? targetSpeed :
        std::min(targetSpeed, agent.rampSpeed + double(agent.settings.acceleration) * dt);
    const double available = remaining - agent.settings.stoppingDistance;
    bool brakingLimited = false;
    if (const double braking = agent.settings.deceleration; braking > 0) {
      const double cap = BrakingSpeed(available, braking, dt);
      brakingLimited = cap <= agent.rampSpeed;
      agent.rampSpeed = std::min(agent.rampSpeed, cap);
    }
    double travelLimit = available;
    if (agent.obstacleLookahead > 0 && runtime->mNavigationLookaheadTests < MaxNavigationLookaheadTests) {
      // A newer clear observation cancels a stale request waiting for budget.
      agent.proactivePending = false;
      const double probe = std::min({length, available, double(agent.obstacleLookahead)});
      ++runtime->mNavigationLookaheadTests;
      if (const auto hit = actor->NavigationObstacleDistance(glm::vec3(glm::dvec3(at) + delta * (probe / length)));
          hit && std::isfinite(*hit) && *hit >= 0) {
        travelLimit = std::min(travelLimit, double(*hit) - ObstacleBuffer);
        if (travelLimit <= NavigationEpsilon) { BlockNavigation(agent); return; }
        agent.proactivePending = agent.proactiveDetours && !agent.proactiveAttempted;
        const double braking = agent.settings.deceleration > 0 ? agent.settings.deceleration : 8.0;
        const double cap = BrakingSpeed(travelLimit, braking, dt);
        brakingLimited |= cap <= agent.rampSpeed;
        agent.rampSpeed = std::min(agent.rampSpeed, cap);
      }
    }
    const double travel = std::min({length, agent.rampSpeed * dt, travelLimit});
    const auto position = glm::vec3(glm::dvec3(at) + delta * (travel / length));
    // At large coordinates an early ramp increment may be below float precision.
    if (position == at && !brakingLimited && agent.rampSpeed < targetSpeed) return;
    std::optional<float> yaw;
    if (agent.settings.turnSpeed > 0 && (delta.x != 0 || delta.z != 0)) {
      const auto current = actor->GetRotation().y;
      if (!std::isfinite(current)) { agent.SetState(Status::Blocked); return; }
      const double heading = glm::degrees(std::atan2(delta.x, delta.z)); // +Z is script forward.
      const double normalized = std::remainder(double(current), 360.0);
      const double difference = std::remainder(heading - normalized, 360.0);
      const double limit = double(agent.settings.turnSpeed) * dt;
      yaw = static_cast<float>(std::remainder(normalized + std::clamp(difference, -limit, limit), 360.0));
    }
    if (position == at) { agent.SetState(Status::Blocked); return; }
    if (!actor->TryMoveNavigation(position, yaw)) {
      BlockNavigation(agent);
      return;
    }
    changedLocation = true;
    changedRotation |= yaw.has_value();
    if (agent.Remaining(position) <= agent.settings.stoppingDistance + NavigationEpsilon) agent.SetState(Status::Reached);
  }
  bool CanUseUI() const { return active && !destroyed && !destroyPending && !runtime->mStopping; }
  ScriptActorState* FindRenderingTarget(GameObjectId target) const {
    return active && !destroyed && !destroyPending && !runtime->mStopping ? runtime->FindActor(target) : nullptr;
  }
  ScriptObjectTransform Pose() const { return {actor->GetLocation(), actor->GetRotation(), actor->GetScale()}; }
  // ActorStates are heap-owned. Edges are removed before a state is erased.
  ScriptActorState* parent = nullptr;
  std::vector<ScriptActorState*> children;
  HierarchyPose local{};

  ScriptObjectTransform LocalTransform() const { return parent ? AsTransform(local) : Pose(); }
  void ApplyHierarchyPose(const ScriptObjectTransform& world) {
    const auto previous = Pose();
    if (previous.position == world.position && previous.rotation == world.rotation && previous.scale == world.scale) return;
    actor->SetHierarchyPose(world);
    changedLocation = changedRotation = changedScale = true;
  }
  // Validate the entire affected subtree before committing script writes. The
  // second pass uses the same quaternion chain, avoiding repeated Euler roundtrips.
  bool Propagate(const HierarchyPose& world, bool commit) {
    for (auto* child : children) {
      const auto childWorld = ComposePose(world, child->local);
      if (!commit && !ValidPose(AsTransform(childWorld))) return false;
      if (commit) child->ApplyHierarchyPose(AsTransform(childWorld));
      if (!child->Propagate(childWorld, commit)) return false;
    }
    return true;
  }
  bool SetLinkedLocal(const HierarchyPose& next) {
    if (!ValidPose(AsTransform(next))) return false;
    const auto world = ComposePose(AsPose(parent->Pose()), next);
    const auto transform = AsTransform(world);
    if (!ValidPose(transform) || !Propagate(world, false)) return false;
    local = next;
    ApplyHierarchyPose(transform);
    Propagate(world, true);
    return true;
  }
  bool SetLocalPosition(glm::vec3 v) {
    if (!parent) return SetLocation(v);
    auto next = local; next.position = v;
    return SetLinkedLocal(next);
  }
  bool SetLocalRotation(glm::vec3 v) {
    if (!parent) return SetRotation(v);
    auto next = local; next.rotation = glm::quat(glm::radians(v));
    return SetLinkedLocal(next);
  }
  bool SetLocalScale(float v) {
    if (!parent) return SetScale(v);
    auto next = local; next.scale = v;
    return SetLinkedLocal(next);
  }
  bool SetLocation(glm::vec3 v) {
    if (navigation) return false;
    if (parent) {
      const auto p = AsPose(parent->Pose());
      return SetLocalPosition(glm::conjugate(p.rotation) * (v - p.position) / p.scale);
    }
    auto next = Pose(); next.position = v;
    if (!Propagate(AsPose(next), false) || !actor->SetLocation(v)) return false;
    Propagate(AsPose(Pose()), true);
    return changedLocation = true;
  }
  bool SetRotation(glm::vec3 v) {
    if (navigation) return false;
    if (parent) {
      auto next = local;
      next.rotation = glm::normalize(glm::conjugate(AsPose(parent->Pose()).rotation) * glm::quat(glm::radians(v)));
      return SetLinkedLocal(next);
    }
    auto next = Pose(); next.rotation = v;
    if (!Propagate(AsPose(next), false) || !actor->SetRotation(v)) return false;
    Propagate(AsPose(Pose()), true);
    return changedRotation = true;
  }
  bool SetScale(float v) {
    if (navigation) return false;
    if (parent) return SetLocalScale(v / parent->actor->GetScale());
    auto next = Pose(); next.scale = v;
    if (!Propagate(AsPose(next), false) || !actor->SetScale(v)) return false;
    Propagate(AsPose(Pose()), true);
    return changedScale = true;
  }
  bool ApplyBodyCommand(const detail::BodyCommand& command) {
    if (!active || destroyed || destroyPending || runtime->mStopping || navigation) return false;
    if (command.op == detail::BodyOp::Kinematic) {
      const auto body = actor->BodyState();
      if (!body) return false;
      if (body->kinematic == command.flag) return true;
      if (parent || (!command.flag && !children.empty())) return false;
      if (!actor->ApplyBodyCommand(command)) return false;
      changedLocation = changedRotation = true;
      return true;
    }
    if (command.op != detail::BodyOp::Teleport && command.op != detail::BodyOp::MoveKinematic)
      return actor->ApplyBodyCommand(command);
    if (parent) return false;
    const ScriptObjectTransform pose{command.vector, command.rotation.value_or(actor->GetRotation()), actor->GetScale()};
    if (!ValidPose(pose) || !Propagate(AsPose(pose), false) || !actor->ApplyBodyCommand(command)) return false;
    changedLocation = changedRotation = true;
    Propagate(AsPose(Pose()), true);
    return true;
  }
  unsigned SubtreeHeight() const {
    unsigned height = 0;
    for (const auto* child : children) height = std::max(height, 1 + child->SubtreeHeight());
    return height;
  }
  void Unlink() {
    if (!parent) return;
    std::erase(parent->children, this);
    parent = nullptr;
    actor->SetHierarchyChild(false);
  }
  void UnlinkChildren() {
    for (auto* child : children) {
      child->parent = nullptr;
      child->actor->SetHierarchyChild(false);
    }
    children.clear();
  }
  bool Reparent(ScriptActorState* next) {
    if (parent == next) return true;
    if (!next) { Unlink(); return true; }
    if (persistent || next->persistent || navigation || next->navigation || !actor->SupportsHierarchy() || !next->actor->SupportsHierarchy()) return false;
    unsigned depth = SubtreeHeight();
    for (auto* ancestor = next; ancestor; ancestor = ancestor->parent)
      if (ancestor == this || ++depth > MaxParentDepth) return false;
    const auto basis = next->Pose(), world = Pose();
    if (!ValidPose(basis) || !ValidPose(world)) return false;
    auto relative = RelativePose(AsPose(basis), AsPose(world));
    if (!ValidPose(AsTransform(relative))) return false;
    next->children.push_back(this); // Allocate first; failed allocation leaves old edge untouched.
    if (parent) std::erase(parent->children, this);
    parent = next;
    local = relative;
    actor->SetHierarchyChild(true);
    return true;
  }
  static const detail::ScriptHost Host;
};

namespace {
ScriptActorState& State(void* owner) { return *static_cast<ScriptActorState*>(owner); }
}
const detail::ScriptHost ScriptActorState::Host{
    [](void* owner) { return State(owner).actor->GetLocation(); },
    [](void* owner) { return State(owner).actor->GetRotation(); },
    [](void* owner, glm::vec3 value) { return State(owner).SetLocation(value); },
    [](void* owner, glm::vec3 value) { return State(owner).SetRotation(value); },
    [](void* owner, std::string_view event) { return State(owner).actor->EmitAudioEvent(event); },
    [](const char* classId, detail::DebugSeverity level, std::string_view message) {
      using Severity = detail::DebugSeverity;
      const char* prefix = level == Severity::Warning ? "[Warning] " : level == Severity::Error ? "[Error] " :
          level == Severity::Info ? "[Info] " : "";
      const auto text = message.substr(0, 4096);
      Logger::log(level == Severity::Error ? 0u : 1u, "Script %s: %s%.*s\n", classId, prefix,
                  static_cast<int>(text.size()), text.empty() ? "" : text.data());
    },
    [](void* owner) { return State(owner).actor->GetScale(); },
    [](void* owner, float value) { return State(owner).SetScale(value); },
    [](void* owner) { return State(owner).id; },
    [](void* owner, std::string_view name, bool firstOnly) {
      std::vector<GameObjectId> ids;
      for (const auto& actor : State(owner).runtime->mActors) {
        if (actor->destroyed || actor->destroyPending || actor->name != name) continue;
        ids.push_back(actor->id);
        if (firstOnly) break;
      }
      return ids;
    },
    [](void* owner, GameObjectId id) -> std::optional<std::string> {
      if (auto* object = State(owner).runtime->FindActor(id)) return object->name;
      return {};
    },
    [](void* owner, GameObjectId id, std::string_view name) {
      return State(owner).runtime->QueueChange({ScriptRuntime::Operation::Rename, id, std::string(name)});
    },
    [](void* owner, GameObjectId id) -> std::optional<ScriptObjectTransform> {
      if (auto* object = State(owner).runtime->FindActor(id)) return object->Pose();
      return {};
    },
    [](void* owner, GameObjectId id, glm::vec3 v) {
      auto* object = State(owner).runtime->FindActor(id); return object && object->SetLocation(v);
    },
    [](void* owner, GameObjectId id, glm::vec3 v) {
      auto* object = State(owner).runtime->FindActor(id); return object && object->SetRotation(v);
    },
    [](void* owner, GameObjectId id, float v) {
      auto* object = State(owner).runtime->FindActor(id); return object && object->SetScale(v);
    },
    [](void* owner, std::string_view tag) {
      std::vector<GameObjectId> ids;
      for (const auto& actor : State(owner).runtime->mActors)
        if (!actor->destroyed && !actor->destroyPending && actor->tag == tag) ids.push_back(actor->id);
      return ids;
    },
    [](void* owner, GameObjectId id) -> std::optional<std::string> {
      if (auto* object = State(owner).runtime->FindActor(id)) return object->tag;
      return {};
    },
    [](void* owner, GameObjectId id, std::string_view tag) {
      return State(owner).runtime->QueueChange({ScriptRuntime::Operation::Tag, id, std::string(tag)});
    },
    [](void* owner, GameObjectId id) -> std::optional<unsigned> {
      if (auto* object = State(owner).runtime->FindActor(id)) return object->layer;
      return {};
    },
    [](void* owner, GameObjectId id, unsigned layer) {
      return State(owner).runtime->QueueChange({.op = ScriptRuntime::Operation::Layer, .id = id, .layer = layer});
    },
    [](void* owner, GameObjectId id) {
      const auto* object = State(owner).runtime->FindActor(id); return object && object->active;
    },
    [](void* owner, GameObjectId id, bool enabled) {
      auto* runtime = State(owner).runtime;
      if (!runtime->mWorld.hide) return false;
      return runtime->QueueChange({.op = ScriptRuntime::Operation::Active, .id = id, .enabled = enabled});
    },
    [](void* owner, GameObjectId id, std::string_view type) -> std::optional<bool> {
      if (auto* object = State(owner).runtime->FindActor(id)) {
        std::optional<bool> enabled;
        for (const auto& component : object->components) {
          if (component.classId != type) continue;
          if (component.enabled && component.healthy) return true;
          enabled = false;
        }
        return enabled;
      }
      return {};
    },
    [](void* owner, GameObjectId id, std::string_view type, bool enabled) {
      auto* runtime = State(owner).runtime;
      auto* object = runtime->FindActor(id);
      if (!object || !std::ranges::any_of(object->components, [&](const auto& c) { return c.classId == type; })) return false;
      return runtime->QueueChange({.op = ScriptRuntime::Operation::ComponentEnabled, .id = id,
                                  .text = std::string(type), .enabled = enabled});
    },
    [](void* owner, GameObjectId id) { return State(owner).runtime->QueueClone(id); },
    [](void* owner, GameObjectId id) { return State(owner).runtime->FindActor(id) != nullptr; },
    [](void* owner, GameObjectId id) -> ScriptVariables* {
      auto* target = State(owner).runtime->FindActor(id);
      return target ? &target->variables : nullptr;
    },
    [](void* owner) -> const ScriptInputState& {
      const auto& runtime = *State(owner).runtime;
      return runtime.mFixedDispatch ? runtime.mFixedInput : runtime.mInput;
    },
    [](void* owner, std::string_view model, glm::vec3 value) { return State(owner).runtime->QueueSpawn(model, value); },
    [](void* owner, GameObjectId id, float delay) { return State(owner).runtime->QueueDestroy(id, delay); },
    [](void* owner, glm::vec3 from, glm::vec3 direction, float distance) -> std::optional<ScriptRayHit> {
      auto& actor = State(owner);
      auto& raycast = actor.runtime->mWorld.raycast;
      return raycast ? raycast(from, direction, distance, actor.ownerKey) : std::nullopt;
    },
    [](void* owner, glm::vec3 from, glm::vec3 direction, float distance, LayerMask mask) -> std::optional<ScriptRayHit> {
      auto& actor = State(owner);
      const auto& cast = actor.runtime->mWorld.layerRaycast;
      return cast ? cast(from, direction, distance, mask, actor.ownerKey) : std::nullopt;
    },
    [](void* owner) { return State(owner).actor->GetVelocity(); },
    [](void* owner, glm::vec3 v) { return State(owner).actor->SetVelocity(v); },
    [](void* owner, glm::vec3 v) { return State(owner).actor->AddForce(v); },
    [](void* owner, std::string_view name) { return State(owner).actor->PlaySound(name); },
    [](void* owner, std::string_view name) { return State(owner).actor->StopSound(name); },
    [](void* owner, std::string_view name, float gain) { return State(owner).actor->SetSoundVolume(name, gain); },
    [](void* owner) { return State(owner).actor->GetAnimationState(); },
    [](void* owner, float speed) { return State(owner).actor->SetAnimationSpeed(speed); },
    [](void* owner, bool pause) { return State(owner).actor->SetAnimationPaused(pause); },
    [](void* owner, unsigned clip, bool loop) { return State(owner).actor->PlayAnimation(clip, loop); },
    [](void* owner, GameObjectId target, std::string_view tag, std::string_view name, std::optional<ScriptValue> value) {
      auto& actor = State(owner);
      auto& rt = *actor.runtime;
      if (rt.mStopping || actor.destroyPending || actor.destroyed || !actor.active || rt.mEvents.size() >= 256 ||
          rt.mEventHops >= 16 || !ValidEventName(name) || (target && !rt.FindActor(target))) return false;
      if (value) {
        if (!IsValidValue(*value)) return false;
        if (const auto* text = std::get_if<std::string>(&*value); text && text->size() > 4096) return false;
      }
      rt.mEvents.push_back({target, std::string(tag), {std::string(name), actor.id, std::move(value)}, rt.mEventHops + 1});
      return true;
    },
    [](void* owner, void* slot, std::string_view name, bool enabled) {
      auto& actor = State(owner);
      if (!slot || actor.runtime->mStopping || actor.destroyPending || !ValidEventName(name)) return false;
      auto& subscriptions = static_cast<ActiveComponent*>(slot)->subscriptions;
      if (!enabled) {
        const auto it = subscriptions.find(name);
        if (it == subscriptions.end()) return false;
        subscriptions.erase(it);
        return true;
      }
      if (subscriptions.contains(name)) return true;
      if (subscriptions.size() >= 64) return false;
      subscriptions.emplace(name);
      return true;
    },
    [](void* owner, GameObjectId id) -> GameObjectId {
      auto& rt = *State(owner).runtime;
      const auto* object = rt.FindActor(id);
      if (object && object->parent && rt.FindActor(object->parent->id)) return object->parent->id;
      return {};
    },
    [](void* owner, GameObjectId id) {
      std::vector<GameObjectId> ids;
      if (const auto* object = State(owner).runtime->FindActor(id)) {
        ids.reserve(object->children.size());
        for (const auto* child : object->children)
          if (!child->destroyPending && !child->destroyed) ids.push_back(child->id);
      }
      return ids;
    },
    [](void* owner, GameObjectId id, GameObjectId parent) { return State(owner).runtime->QueueParent(id, parent); },
    [](void* owner) { return State(owner).LocalTransform(); },
    [](void* owner, glm::vec3 v) { return State(owner).SetLocalPosition(v); },
    [](void* owner, glm::vec3 v) { return State(owner).SetLocalRotation(v); },
    [](void* owner, float v) { return State(owner).SetLocalScale(v); },
    [](void* owner, std::string_view asset, std::optional<glm::vec3> position, std::optional<glm::vec3> rotation, GameObjectId parent) {
      return State(owner).runtime->QueuePrefab(asset, position, rotation, parent);
    },
    [](void* owner) { return State(owner).actor->BodyState(); },
    [](void* owner, const detail::BodyCommand& command) { return State(owner).ApplyBodyCommand(command); },
    [](void* owner, float slope) { return State(owner).actor->IsGrounded(slope); },
    [](void* owner) { return State(owner).actor->IsCollisionEnabled(); },
    [](void* owner, const detail::PhysicsQuery& query, const ScriptPhysicsFilter& filter) -> std::vector<ScriptPhysicsHit> {
      auto& self = State(owner);
      auto& runtime = *self.runtime;
      if (!runtime.mWorld.physicsQuery || runtime.mStopping) return {};
      // Resolve before PhysX ranks the candidates. A pending destroy or tag mismatch must
      // not become the blocking hit and hide a valid hit further along the cast.
      return runtime.mWorld.physicsQuery(query, filter, [&](const void* key) -> GameObjectId {
        if (!key || (!filter.includeSelf && key == self.ownerKey)) return {};
        for (const auto& candidate : runtime.mActors) {
          if (candidate->ownerKey == key && candidate->active && !candidate->destroyPending && !candidate->destroyed &&
              (filter.tag.empty() || candidate->tag == filter.tag)) return candidate->id;
        }
        return {};
      });
    },
    [](void* owner, void* opaque, detail::TimerOp op, std::string_view name, float duration, bool repeat) {
      auto& actor = State(owner);
      auto& rt = *actor.runtime;
      if (rt.mStopping || actor.destroyPending || !opaque || !ValidEventName(name)) return false;
      auto& component = *static_cast<ActiveComponent*>(opaque);
      auto& timers = component.timers;
      auto it = timers.find(name);
      if (op == detail::TimerOp::Set) {
        if (!std::isfinite(duration) || duration < 0.001f || duration > 86400 ||
            (it == timers.end() && timers.size() >= 64)) return false;
        timers.insert_or_assign(std::string(name), NamedTimer{.duration=duration, .changedFrame=rt.mFrameSerial,
            .revision=++component.timerRevision, .repeat=repeat});
        return true;
      }
      if (it == timers.end()) return false;
      auto& timer = it->second;
      switch (op) {
        case detail::TimerOp::Cancel: timers.erase(it); return true;
        case detail::TimerOp::Pause:
          if (timer.paused || timer.expired) return false;
          timer.paused = true;
          break;
        case detail::TimerOp::Resume:
          if (!timer.paused || timer.expired) return false;
          timer.paused = false;
          break;
        case detail::TimerOp::Reset: timer.elapsed = 0; timer.expired = false; break;
        default: return false;
      }
      timer.changedFrame = rt.mFrameSerial;
      timer.revision = ++component.timerRevision;
      return true;
    },
    [](void* opaque, detail::TimerQuery op, std::string_view name) -> std::optional<float> {
      if (!opaque) return {};
      const auto& timers = static_cast<ActiveComponent*>(opaque)->timers;
      const auto it = timers.find(name);
      if (it == timers.end()) return {};
      const auto& timer = it->second;
      switch (op) {
        case detail::TimerQuery::Remaining: return static_cast<float>(timer.duration - timer.elapsed);
        case detail::TimerQuery::Elapsed: return static_cast<float>(timer.elapsed);
        case detail::TimerQuery::Running: return !timer.paused && !timer.expired ? 1.0f : 0.0f;
      }
      return {};
    },
    [](void* owner) {
      const auto& rt = *State(owner).runtime;
      auto state = rt.mTime;
      if (rt.mFixedDispatch) state.delta = ScriptFixedStep;
      return state;
    },
    [](void* owner, detail::ClockOp op, float scale) {
      const auto& actor = State(owner);
      auto& rt = *actor.runtime;
      if (rt.mStopping || actor.destroyPending) return false;
      switch (op) {
        case detail::ClockOp::Scale:
          if (!std::isfinite(scale) || scale < 0.01f || scale > 4) return false;
          rt.mNextScale = scale;
          return true;
        case detail::ClockOp::Pause: rt.mNextPaused = true; return true;
        case detail::ClockOp::Resume: rt.mNextPaused = false; return true;
      }
      return false;
    },
    [](void* owner) -> CameraId {
      const auto& world = State(owner).runtime->mWorld;
      return world.activeCamera ? world.activeCamera() : CameraId{};
    },
    [](void* owner, std::string_view name) -> CameraId {
      const auto& world = State(owner).runtime->mWorld;
      return world.findCamera ? world.findCamera(name) : CameraId{};
    },
    [](void* owner) -> std::optional<ScriptCameraState> {
      const auto& world = State(owner).runtime->mWorld;
      return world.cameraState ? world.cameraState() : std::nullopt;
    },
    [](void* owner, const detail::CameraCommand& command) {
      const auto& self = State(owner);
      auto& runtime = *self.runtime;
      if (runtime.mStopping || self.destroyPending || !runtime.mWorld.cameraCommand) return false;
      const auto* target = runtime.FindActor(command.target);
      if (command.target && (!target || !target->active)) return false;
      return runtime.mWorld.cameraCommand(command, target ? target->ownerKey : nullptr);
    },
    [](void* owner, glm::vec3 position) -> std::optional<glm::vec2> {
      const auto& world = State(owner).runtime->mWorld;
      return world.worldToScreen ? world.worldToScreen(position) : std::nullopt;
    },
    [](void* owner, glm::vec2 pixel) -> std::optional<ScriptScreenRay> {
      const auto& world = State(owner).runtime->mWorld;
      return world.screenToWorldRay ? world.screenToWorldRay(pixel) : std::nullopt;
    },
    [](void* owner, std::string_view key, ScriptSaveValue value) {
      return State(owner).runtime->mSaveStore.Set(key, std::move(value));
    },
    [](void* owner, std::string_view key) { return State(owner).runtime->mSaveStore.Get(key); },
    [](void* owner, detail::SaveOp op, std::string_view name) {
      auto& store = State(owner).runtime->mSaveStore;
      switch (op) {
        case detail::SaveOp::Remove: return store.Remove(name);
        case detail::SaveOp::Clear: return store.Clear();
        case detail::SaveOp::Save: return store.Save(name);
        case detail::SaveOp::Load: return store.Load(name);
        case detail::SaveOp::Delete: return store.Delete(name);
      }
      return false;
    },
    [](void* owner) { return State(owner).runtime->mSaveStore.Slots(); },
    [](void* owner, const detail::AudioCommand& c) {
      auto& state = State(owner);
      return state.active && !state.destroyPending && !state.runtime->mStopping && state.actor->ApplyAudioCommand(c);
    },
    [](void* owner, std::string_view name) { return State(owner).actor->SoundState(name); },
    [](void* owner, std::string_view name) { return State(owner).actor->SoundVolume(name); },
    [](void* owner, ScriptAudioBus bus) { return State(owner).actor->AudioBusVolume(bus); },
    [](void* owner, std::string_view asset, std::optional<glm::vec3> position, ScriptAudioBus bus) {
      auto& state = State(owner);
      return state.active && !state.destroyPending && !state.runtime->mStopping && state.actor->PlayAudioOneShot(asset, position, bus);
    },
    [](void* owner) { return State(owner).actor->AnimationInfo(); },
    [](void* owner, std::string_view name) { return State(owner).actor->AnimationDuration(name); },
    [](void* owner, std::string_view name, bool loop, float transition) {
      auto& state = State(owner);
      return state.active && !state.destroyPending && !state.runtime->mStopping && state.actor->PlayNamedAnimation(name, loop, transition);
    },
    [](void* owner, float time) {
      auto& state = State(owner);
      return state.active && !state.destroyPending && !state.runtime->mStopping && state.actor->SeekAnimation(time);
    },
    [](void* owner, std::string_view name) -> std::optional<ScriptBonePose> {
      const auto& state = State(owner);
      if (!state.active || state.destroyPending || state.runtime->mStopping) return {};
      return state.actor->BonePose(name);
    },
    [](void* owner, std::string_view name) {
      const auto& state = State(owner);
      return state.active && !state.destroyPending && state.runtime->QueueScene(name);
    },
    [](void* owner) { return State(owner).runtime->mCurrentScene; },
    [](void* owner) { return State(owner).runtime->mSceneLoadState; },
    [](void* owner, const detail::DebugPrimitive& primitive, const ScriptDebugStyle& style) {
      auto& self = State(owner);
      return !self.runtime->mStopping && self.active && !self.destroyPending && self.runtime->mDebugDraw.Queue(primitive, style);
    },
    [](void* owner, glm::vec3 position, std::string_view text, const ScriptDebugStyle& style) {
      auto& self = State(owner);
      return !self.runtime->mStopping && self.active && !self.destroyPending && self.runtime->mDebugDraw.QueueText(position, text, style);
    },
    [](void* owner, std::string_view key) -> GameObjectId {
      const auto& runtime = *State(owner).runtime;
      const auto it = runtime.mSceneObjectHandles.find(key);
      if (it != runtime.mSceneObjectHandles.end()) return runtime.FindActor(it->second) ? it->second : GameObjectId{};
      const auto prefab = runtime.mPrefabObjectHandles.find(key);
      return prefab != runtime.mPrefabObjectHandles.end() && runtime.FindActor(prefab->second) ? prefab->second : GameObjectId{};
    },
    [](void* owner, const ModelAssetReference& model, glm::vec3 at) -> GameObjectId {
      if (model.path.empty() || !detail::ValidReference(model) || !IsFinite(at)) return {};
      return State(owner).runtime->QueueSpawn(model.path, at, true);
    },
    [](void* owner) -> std::optional<ScriptEnvironmentOverrides> {
      const auto& self = State(owner);
      if (!self.active || self.destroyed || self.destroyPending || self.runtime->mStopping) return {};
      return self.runtime->mEnvironmentOverrides;
    },
    [](void* owner, const ScriptEnvironmentOverrides& overrides) {
      auto& self = State(owner);
      if (!self.active || self.destroyed || self.destroyPending || self.runtime->mStopping ||
          !detail::ValidEnvironmentOverrides(overrides)) return false;
      self.runtime->mEnvironmentOverrides = overrides;
      return true;
    },
    [](void* owner, GameObjectId id) {
      const auto* target = State(owner).FindRenderingTarget(id);
      return target && target->actor->IsModelVisible();
    },
    [](void* owner, GameObjectId id, bool visible) {
      auto* target = State(owner).FindRenderingTarget(id);
      return target && target->actor->SetModelVisible(visible);
    },
    [](void* owner, GameObjectId id) -> std::optional<glm::vec3> {
      if (const auto* target = State(owner).FindRenderingTarget(id)) return target->actor->MaterialColor();
      return {};
    },
    [](void* owner, GameObjectId id, glm::vec3 tint) {
      if (!IsFinite(tint) || glm::any(glm::lessThan(tint, glm::vec3(0))) ||
          glm::any(glm::greaterThan(tint, glm::vec3(1)))) return false;
      auto* target = State(owner).FindRenderingTarget(id);
      return target && target->actor->SetMaterialColor(tint);
    },
    [](void* owner, std::string_view key, bool byId) {
      const auto& self = State(owner);
      return self.CanUseUI() ? self.runtime->FindUI(key, byId) : UIId{};
    },
    [](void* owner, UIId id) -> std::optional<std::string> {
      const auto& self = State(owner);
      const auto* node = self.CanUseUI() ? self.runtime->GetUI(id) : nullptr;
      if (node && game_ui::HasText(node->kind)) return node->text;
      return {};
    },
    [](void* owner, UIId id, const detail::UICommand& command) {
      const auto& self = State(owner);
      return self.CanUseUI() && self.runtime->ApplyUI(id, command);
    },
    [](void* owner, void* slot, UIId id, detail::UIInterest interest, bool enabled) {
      const auto& self = State(owner);
      const auto* node = self.CanUseUI() ? self.runtime->GetUI(id) : nullptr;
      if (!node || !slot) return false;
      using detail::UIInterest;
      switch (interest) {
        case UIInterest::Button: if (node->kind != game_ui::Kind::Button) return false; break;
        case UIInterest::Value: if (!game_ui::HasValueChanged(node->kind)) return false; break;
        case UIInterest::Pointer: if (!game_ui::IsPointerControl(node->kind)) return false; break;
        case UIInterest::Submit: if (node->kind != game_ui::Kind::TextInput) return false; break;
        default: return false;
      }
      auto& subscriptions = static_cast<ActiveComponent*>(slot)->uiSubscriptions;
      const auto bit = static_cast<unsigned>(interest);
      const auto it = subscriptions.find(id);
      if (it == subscriptions.end()) return enabled && subscriptions.size() < 64 && subscriptions.emplace(id, bit).second;
      if (enabled) { it->second |= bit; return true; }
      if (!(it->second & bit)) return false;
      it->second &= ~bit;
      if (!it->second) subscriptions.erase(it);
      return true;
    },
    [](void* owner, glm::vec3 start, glm::vec3 end, float tolerance) -> std::vector<glm::vec3> {
      const auto& self = State(owner);
      if (!self.active || self.destroyed || self.destroyPending) return {};
      return self.runtime->FindNavigationPath(start, end, tolerance);
    },
    [](void* owner, void* component, detail::NavigationOp op, glm::vec3 point, float value) {
      return State(owner).CommandNavigation(static_cast<ActiveComponent*>(component), op, point, value);
    },
    [](void* owner) {
      const auto& self = State(owner);
      return self.CanUseUI() && self.navigation ? self.navigation->state : ScriptNavigationState::Disabled;
    },
    [](void* owner) -> std::optional<glm::vec3> {
      const auto& self = State(owner);
      if (self.CanUseUI() && self.navigation && !self.navigation->path.empty()) return self.navigation->destination;
      return {};
    },
    [](void* owner) -> std::vector<glm::vec3> {
      const auto& self = State(owner);
      return self.CanUseUI() && self.navigation ? self.navigation->path : std::vector<glm::vec3>{};
    },
    [](void* owner) -> std::optional<float> {
      const auto& self = State(owner);
      if (!self.CanUseUI() || !self.navigation || self.navigation->path.empty()) return {};
      const auto at = self.actor->GetLocation();
      if (!IsFinite(at)) return {};
      return static_cast<float>(std::min(self.navigation->Remaining(at), double((std::numeric_limits<float>::max)())));
    },
    [](void* owner, std::string_view name) {
      const auto& state = State(owner);
      return state.active && !state.destroyPending && state.runtime->QueueScene(name, true);
    },
    [](void* owner) { return State(owner).runtime->mSceneProgress; },
    [](void* owner, GameObjectId id, bool persistent) {
      const auto& self = State(owner);
      return self.CanUseUI() && self.runtime->SetPersistent(id, persistent);
    },
    [](void* owner, UIId id) -> std::optional<bool> {
      const auto& self = State(owner);
      const auto* node = self.CanUseUI() ? self.runtime->GetUI(id) : nullptr;
      if (node && node->kind == game_ui::Kind::Checkbox) return node->checked;
      return {};
    },
    [](void* owner, UIId id) -> std::optional<float> {
      const auto& self = State(owner);
      const auto* node = self.CanUseUI() ? self.runtime->GetUI(id) : nullptr;
      if (node && node->kind == game_ui::Kind::Slider) return node->value;
      return {};
    },
    [](void* owner, UIId id) -> std::optional<int> {
      const auto& self = State(owner);
      const auto* node = self.CanUseUI() ? self.runtime->GetUI(id) : nullptr;
      if (node && node->kind == game_ui::Kind::Dropdown) return node->selectedOption;
      return {};
    },
    [](void* owner, UIId id, bool limit) -> std::optional<float> {
      const auto& self = State(owner);
      if (!self.CanUseUI()) return {};
      const auto& rt = *self.runtime;
      const auto* node = rt.GetUI(id);
      if (!node || node->kind != game_ui::Kind::ScrollView || !rt.mWorld.uiScrollViewport) return {};
      const auto viewport = rt.mWorld.uiScrollViewport(false);
      if (!viewport) return {};
      const auto metrics = game_ui::MeasureScrollView(*rt.mWorld.ui, *viewport, *node);
      if (!metrics) return {};
      return limit ? metrics->limit : metrics->offset;
    }};

ScriptRuntime::ScriptRuntime() = default;
ScriptRuntime::~ScriptRuntime() { Stop(); }

void ScriptRuntime::Start(const ScriptRegistry& registry, std::vector<ScriptBinding> bindings, std::string_view project,
                          std::shared_ptr<void> module, ScriptWorld world, ScriptInputState initialInput, bool visibilityPrepared) {
  Stop();
  mModule = std::move(module);
  mRegistry = registry;
  mProject = project;
  mWorld = std::move(world);
  mSaveStore.Start(mWorld.projectDirectory);
  SetInput(std::move(initialInput));
  if (mWorld.hasScene && (mWorld.prepareScene || mWorld.beginScenePreparation) && mWorld.hasScene(ScriptEntryScene))
    mCurrentScene = ScriptEntryScene;
  BeginScene(std::move(bindings), visibilityPrepared);
}

void ScriptRuntime::BeginScene(std::vector<ScriptBinding> bindings, bool visibilityPrepared) {
  ++mGeneration;
  mNextSerial = 0;
  std::vector<ScriptActorState*> bySlot(bindings.size(), nullptr);
  std::vector<std::pair<std::size_t, std::size_t>> links;
  for (std::size_t i = 0; i < bindings.size(); ++i) {
    if (!bindings[i].actor) continue;
    if (const auto parent = bindings[i].initialParent) links.emplace_back(i, *parent);
    const GameObjectId handle{mGeneration, ++mNextSerial};
    if (detail::ObjectGuidForm(bindings[i].sceneObjectId) == 1) {
      auto [it, unique] = mSceneObjectHandles.try_emplace(std::move(bindings[i].sceneObjectId), handle);
      if (!unique) it->second = {}; // Ambiguity stays invalid even after deletion.
    }
    AddActor(std::move(bindings[i]), handle, false, visibilityPrepared);
    bySlot[i] = mActors.back().get();
  }
  if (mWorld.prepareInitialActors) mWorld.prepareInitialActors();
  for (const auto& [child, parent] : links) {
    if (parent >= bySlot.size() || !bySlot[parent] || !bySlot[child]->Reparent(bySlot[parent]))
      Logger::log(1, "Scene: ignored unsupported authored parent for '%s'\n", bySlot[child]->name.c_str());
  }
  for (auto& actor : mActors) BeginActor(*actor);
}

bool ScriptRuntime::SetPersistent(GameObjectId id, bool persistent) {
  if (mStopping || !mWorld.supportsPersistentObjects) return false;
  auto* target = FindActor(id);
  if (!target) return false;
  if (!target->spawned || target->parent) return false;
  if (target->persistent == persistent) return true;
  // Validate the entire subtree before changing any marker. Existing parenting
  // rules bound its depth; this budget bounds the number of retained instances.
  std::vector<ScriptActorState*> group{target};
  for (std::size_t i = 0; i < group.size(); ++i) {
    const auto* node = group[i];
    if (node->children.size() > MaxPersistentObjects - group.size()) return false;
    if (persistent && (!node->spawned || node->destroyPending || node->destroyed || node->navigation ||
        !node->actor->SupportsScenePersistence())) return false;
    group.insert(group.end(), node->children.begin(), node->children.end());
  }
  if (persistent) {
    const auto marked = std::ranges::count_if(mActors, [](const auto& a) {
      return a->persistent && !a->destroyPending && !a->destroyed;
    });
    if (static_cast<std::size_t>(marked) + group.size() > MaxPersistentObjects) return false;
    const auto inGroup = [&](GameObjectId id) {
      return id && std::ranges::any_of(group, [id](const auto* node) { return node->id == id; });
    };
    if (std::ranges::any_of(mCommands, [&](const Command& cmd) {
          return (cmd.op == Operation::Parent && (inGroup(cmd.id) || inGroup(cmd.source))) ||
                 (cmd.op == Operation::Prefab && inGroup(cmd.source));
        })) return false;
  }
  for (auto* node : group) node->persistent = persistent;
  return true;
}

bool ScriptRuntime::QueueScene(std::string_view name, bool incremental) {
  if (name.empty()) name = mCurrentScene;
  if (mStopping || !mQueuedScene.empty() || !detail::IsSceneName(name) || !mWorld.hasScene ||
      (incremental ? !mWorld.beginScenePreparation : !mWorld.prepareScene) || !mWorld.hasScene(name)) return false;
  mQueuedScene = name;
  mIncrementalScene = incremental;
  mSceneProgress = 0;
  mSceneLoadState = ScriptSceneLoadState::Queued;
  return true;
}

bool ScriptRuntime::FlushSceneChange() {
  if (mQueuedScene.empty()) return false;
  std::optional<PreparedScriptScene> prepared;
  try {
    if (!mIncrementalScene) prepared = mWorld.prepareScene(mQueuedScene);
    else if (!mScenePreparation) {
      mScenePreparation = mWorld.beginScenePreparation(mQueuedScene);
      if (mScenePreparation) {
        mSceneLoadState = ScriptSceneLoadState::Preparing;
        return false;
      }
    } else if (auto step = mScenePreparation(16)) {
      if (step->ready) prepared = std::move(step->ready);
      else if (std::isfinite(step->progress) && step->progress >= mSceneProgress && step->progress < 1) {
        mSceneProgress = step->progress;
        return false;
      }
    }
    if (prepared && prepared->publish) {
      std::vector<PersistentScriptObject> retained;
      for (const auto& actor : mActors) if (actor->persistent && !actor->destroyPending && !actor->destroyed)
        retained.push_back({actor->ownerKey, actor->active});
      const bool keyConflict = std::ranges::any_of(prepared->bindings, [&](const auto& binding) {
        if (binding.sceneObjectId.empty()) return false;
        const auto key = mPrefabObjectHandles.find(binding.sceneObjectId);
        const auto* actor = key == mPrefabObjectHandles.end() ? nullptr : FindActor(key->second);
        return actor && actor->persistent;
      });
      if (keyConflict || (!retained.empty() && (!prepared->retain || !prepared->retain(retained)))) prepared.reset();
    }
  } catch (const std::exception& e) {
    prepared.reset();
    Logger::log(1, "Script: staging scene '%s': %s\n", mQueuedScene.c_str(), e.what());
  }
  auto name = std::exchange(mQueuedScene, {});
  mScenePreparation = {};
  mIncrementalScene = false;
  if (!prepared || !prepared->publish) {
    mSceneProgress = 0;
    mSceneLoadState = ScriptSceneLoadState::Failed;
    Logger::log(1, "Script: could not prepare scene '%s'; keeping active scene\n", name.c_str());
    return false;
  }
  // Teardown runs with the outgoing scene still visible to callbacks, but blocks new requests.
  // The host committed to replacing all outgoing membership, so do not republish hidden actors.
  EndScene(false, true);
  prepared->publish();
  if (prepared->navigationGraph) mWorld.navigationGraph = std::move(*prepared->navigationGraph);
  mCurrentScene = std::move(name);
  mSceneLoadState = ScriptSceneLoadState::Succeeded;
  mSceneProgress = 1;
  // Preserve the session clock and held input, but never replay edges from the outgoing scene.
  mInput.pressed.clear(); mInput.released.clear(); mInput.mouseDelta = glm::vec2(0);
  mInput.actionsPressed.clear(); mInput.actionsReleased.clear(); mInput.mouseScrollDelta = glm::vec2(0);
  mFixedInput = mInput;
  BeginScene(std::move(prepared->bindings), true);
  return true;
}

void ScriptRuntime::AddActor(ScriptBinding binding, GameObjectId id, bool spawned, bool deferVisibility) {
  if (!binding.actor) return;
  auto actor = std::make_unique<ScriptActorState>();
  actor->runtime = this;
  actor->ownerKey = binding.ownerKey;
  actor->id = id;
  actor->name = std::move(binding.name);
  actor->actor = std::move(binding.actor);
  actor->variables = std::move(binding.settings.variables);
  actor->spawned = spawned;
  actor->tag = IsValidTag(binding.gameplay.tag) ? std::move(binding.gameplay.tag) : std::string{};
  actor->layer = binding.gameplay.layer < MaxGameplayLayers ? binding.gameplay.layer : 0;
  actor->active = binding.gameplay.active;
  actor->actor->ApplyLayer(actor->layer);
  for (auto& slot : binding.settings.components) {
    if (!slot.project.empty() && slot.project != mProject) continue;
    const auto* type = mRegistry.Find(slot.classId);
    if (!type) {
      Logger::log(1, "Script: class '%s' is not registered, skipping component\n", slot.classId.c_str());
      continue;
    }
    ActiveComponent component{std::move(slot.classId), type->defaults, type->metadata, nullptr};
    for (auto& [name, value] : slot.overrides) {
      const auto property = component.properties.find(name);
      const auto meta = component.metadata.find(name);
      if (property != component.properties.end() && property->second.index() == value.index() &&
          PropertyValueAllowed(value, meta == component.metadata.end() ? nullptr : &meta->second)) property->second = std::move(value);
    }
    component.enabled = slot.enabled;
    actor->components.push_back(std::move(component));
  }
  actor->initialLocation = actor->actor->GetLocation();
  actor->initialRotation = actor->actor->GetRotation();
  actor->initialScale = actor->actor->GetScale();
  mActors.push_back(std::move(actor));
  if (!deferVisibility && !binding.gameplay.active && mWorld.hide) mWorld.hide(binding.ownerKey, true);
}

void ScriptRuntime::BeginActor(ScriptActorState& actor) {
  if (!actor.active || actor.destroyPending || actor.destroyed) return;
  for (auto& component : actor.components) {
    if (actor.destroyPending) break;
    if (!component.enabled || !component.healthy) continue;
    // Each callback has its own scope; retained views cannot cross lifecycle calls.
    const auto call = [&](const char* phase, auto method) {
      ScriptContext ctx(&actor, ScriptActorState::Host, actor.variables, component.properties, component.metadata, component.classId, &component);
      return Invoke(component.classId, phase, [&] { ((*component.script).*method)(ctx); });
    };
    if (!component.initialized) {
      const auto* type = mRegistry.Find(component.classId);
      component.healthy = Invoke(component.classId, "construction", [&] { component.script = type->create(); }) && component.script;
      if (!component.healthy) continue;
      component.initialized = component.healthy = call("Awake", &ScriptComponent::Awake);
      if (!component.initialized || actor.destroyPending) continue;
    }
    if (!component.liveEnabled) {
      component.liveEnabled = true;
      component.healthy = call("Enable", &ScriptComponent::Enable);
      if (!component.healthy || actor.destroyPending) continue;
    }
    if (!component.started) {
      component.started = true;
      component.healthy = call("BeginPlay", &ScriptComponent::BeginPlay);
    }
  }
}

ScriptActorState* ScriptRuntime::FindActor(GameObjectId id) const {
  if (!id) return nullptr;
  for (const auto& actor : mActors)
    if (actor->id == id && !actor->destroyed && !actor->destroyPending)
      return actor.get();
  return nullptr;
}

GameObjectId ScriptRuntime::FindOwner(const void* ownerKey) const {
  if (!ownerKey) return {};
  for (const auto& actor : mActors) if (actor->ownerKey == ownerKey && !actor->destroyed && !actor->destroyPending) return actor->id;
  return {};
}

GameObjectId ScriptRuntime::QueueSpawn(std::string_view model, glm::vec3 location, bool asset) {
  if (mStopping || !(asset ? mWorld.spawnModelAsset : mWorld.spawn) || mCommands.size() >= 1024) return {};
  const GameObjectId id{mGeneration, ++mNextSerial};
  mCommands.push_back({.op = Operation::Spawn, .id = id, .text = std::string(model), .location = location, .modelAsset = asset});
  return id;
}

GameObjectId ScriptRuntime::QueuePrefab(std::string_view asset, std::optional<glm::vec3> position,
                                             std::optional<glm::vec3> rotation, GameObjectId parent) {
  if (mStopping || !mWorld.preparePrefab || mCommands.size() >= 1024) return {};
  if (parent != GameObjectId{}) {
    const auto* actor = FindActor(parent);
    if (!actor || actor->persistent || !actor->actor->SupportsHierarchy()) return {};
  }
  const GameObjectId id{mGeneration, ++mNextSerial};
  mCommands.push_back({.op = Operation::Prefab, .id = id, .text = std::string(asset), .source = parent,
                       .prefabPosition = position, .prefabRotation = rotation});
  return id;
}

GameObjectId ScriptRuntime::QueueClone(GameObjectId source) {
  if (mStopping || !mWorld.clone || !FindActor(source) || mCommands.size() >= 1024) return {};
  const GameObjectId id{mGeneration, ++mNextSerial};
  mCommands.push_back({.op = Operation::Clone, .id = id, .source = source});
  return id;
}

bool ScriptRuntime::QueueParent(GameObjectId id, GameObjectId parent) {
  if (mStopping || mCommands.size() >= 1024) return false;
  const auto* child = FindActor(id);
  if (!child || child->persistent) return false;
  if (parent != GameObjectId{}) { // A malformed nonempty handle is not an unlink request.
    const auto* target = FindActor(parent);
    if (!target || target->persistent || !child->actor->SupportsHierarchy() || !target->actor->SupportsHierarchy() ||
        !ValidPose(child->Pose()) || !ValidPose(target->Pose())) return false;
    // Consider pending links as well as committed ones so A->B followed by B->A
    // is rejected even when both were issued in the same callback.
    unsigned depth = 0;
    for (auto current = parent; current;) {
      if (current == id || ++depth > MaxParentDepth) return false;
      const auto next = std::find_if(mCommands.rbegin(), mCommands.rend(), [&](const Command& cmd) {
        return cmd.op == Operation::Parent && cmd.id == current;
      });
      if (next != mCommands.rend()) current = next->source;
      else {
        const auto* state = FindActor(current);
        current = state && state->parent ? state->parent->id : GameObjectId{};
      }
    }
  }
  return QueueChange({.op = Operation::Parent, .id = id, .source = parent});
}

void ScriptRuntime::SyncHierarchy() {
  // Legacy world movement can update roots between script updates. Children never
  // run that movement code. Keep the last valid world poses on numerical overflow.
  for (const auto& actor : mActors) {
    if (actor->destroyed || actor->parent || actor->children.empty()) continue;
    const auto world = AsPose(actor->Pose());
    if (actor->Propagate(world, false)) actor->Propagate(world, true);
  }
}

bool ScriptRuntime::QueueChange(Command command) {
  if (mStopping || mCommands.size() >= 1024 || !FindActor(command.id)) return false;
  mCommands.push_back(std::move(command));
  return true;
}

bool ScriptRuntime::QueueDestroy(GameObjectId id, float delay) {
  if (mStopping || mCommands.size() >= 1024) return false;
  auto* actor = FindActor(id);
  if (delay > 0) {
    if (!actor || (mDelayedDestroy.size() >= 1024 && !mDelayedDestroy.contains(id))) return false;
    const auto [it, inserted] = mDelayedDestroy.try_emplace(id, delay);
    if (!inserted) it->second = std::min(it->second, double(delay));
    return true;
  }
  if (!actor && !std::ranges::any_of(mCommands, [id](const Command& command) {
    return (command.op == Operation::Spawn || command.op == Operation::Clone || command.op == Operation::Prefab) && command.id == id;
  })) return false;
  if (actor) actor->destroyPending = true;
  mCommands.push_back({Operation::Destroy, id});
  return true;
}

void ScriptRuntime::ExpireDestroys(float deltaSeconds) {
  for (auto it = mDelayedDestroy.begin(); it != mDelayedDestroy.end();) {
    if (!FindActor(it->first)) { it = mDelayedDestroy.erase(it); continue; }
    it->second -= deltaSeconds;
    if (it->second <= 0 && QueueDestroy(it->first)) it = mDelayedDestroy.erase(it);
    else ++it;
  }
}

bool ScriptRuntime::FlushCommands() {
  bool changed = false;
  auto commands = std::exchange(mCommands, {});
  std::set<GameObjectId> pendingDestruction;
  for (const auto& command : commands) if (command.op == Operation::Destroy) pendingDestruction.insert(command.id);
  std::size_t remainingPrefabDescendants = 1024;
  for (auto& command : commands) {
    if (command.op == Operation::Prefab) {
      if (pendingDestruction.contains(command.id)) continue;
      try {
        auto* parent = FindActor(command.source);
        if (command.source && (!parent || parent->persistent)) continue;
        auto staged = mWorld.preparePrefab(command.text, command.prefabPosition, command.prefabRotation);
        if (!staged || !staged->binding.actor || !staged->publish) {
          Logger::log(1, "Script: prefab '%s' or its model is unavailable\n", command.text.c_str());
          continue;
        }
        const auto count = staged->descendants.size();
        if (count >= MaxPreparedPrefabNodes || count > remainingPrefabDescendants)
          throw std::runtime_error("prefab descendant budget exceeded");
        remainingPrefabDescendants -= count;
        if (staged->binding.initialParent) throw std::runtime_error("invalid prefab root");
        for (std::size_t i = 0; i < count; ++i) {
          const auto& child = staged->descendants[i];
          if (!child.actor || !child.initialParent || *child.initialParent > i)
            throw std::runtime_error("invalid prefab child binding");
        }
        const auto first = mActors.size();
        try {
          const auto addPrefabActor = [&](ScriptBinding& binding, GameObjectId id) {
            auto key = std::move(binding.sceneObjectId);
            AddActor(std::move(binding), id, true, true);
            if (key.empty()) return;
            if (detail::ObjectGuidForm(key) != 1 || mSceneObjectHandles.contains(key) ||
                !mPrefabObjectHandles.try_emplace(key, id).second)
              throw std::runtime_error("invalid or duplicate prefab reference key");
            mActors.back()->prefabReferenceKey = std::move(key);
          };
          addPrefabActor(staged->binding, command.id);
          for (auto& child : staged->descendants) {
            const auto parentIndex = *child.initialParent;
            addPrefabActor(child, {mGeneration, ++mNextSerial});
            if (!mActors.back()->Reparent(mActors[first + parentIndex].get()))
              throw std::runtime_error("unsupported prefab child link");
          }
          // Attach last so Reparent checks the full subtree depth against the live parent chain.
          if (parent && !mActors[first]->Reparent(parent)) throw std::runtime_error("unsupported prefab parent link");
          staged->publish();
          changed = true;
        } catch (...) {
          while (mActors.size() > first) {
            auto& actor = *mActors.back();
            actor.Unlink();
            if (!actor.prefabReferenceKey.empty()) mPrefabObjectHandles.erase(actor.prefabReferenceKey);
            actor.actor->RestoreLayer();
            mActors.pop_back(); // No callbacks have run for these objects.
          }
          throw;
        }
      } catch (const std::exception& e) {
        Logger::log(1, "Script: prefab '%s': %s\n", command.text.c_str(), e.what());
      }
      continue;
    }
    if (command.op == Operation::Spawn || command.op == Operation::Clone) {
      try {
        std::optional<ScriptBinding> binding;
        if (command.op == Operation::Spawn)
          binding = (command.modelAsset ? mWorld.spawnModelAsset : mWorld.spawn)(command.text, command.location);
        else if (auto* source = FindActor(command.source)) {
          binding = mWorld.clone(source->ownerKey);
          if (binding) {
            binding->name = source->name;
            binding->gameplay = {source->tag, source->layer, true};
            binding->settings.variables = source->variables;
            // Clone only the host's configured script slots, not live DLL instances/properties.
          }
        }
        if (binding && binding->actor) {
          AddActor(std::move(*binding), command.id, true);
          changed = true;
        } else Logger::log(1, "Script: spawn/clone request could not be fulfilled\n");
      } catch (const std::exception& error) {
        Logger::log(1, "Script: spawn/clone failed: %s\n", error.what());
      }
      continue;
    }
    if (command.op != Operation::Destroy) {
      auto* object = FindActor(command.id);
      if (!object) continue;
      switch (command.op) {
        case Operation::Rename: object->name = std::move(command.text); break;
        case Operation::Tag: object->tag = std::move(command.text); break;
        case Operation::Layer:
          if (object->layer != command.layer) {
            object->layer = command.layer;
            object->actor->ApplyLayer(command.layer);
            changed = true;
          }
          break;
        case Operation::Active:
          if (object->active != command.enabled) {
            mWorld.hide(object->ownerKey, !command.enabled);
            object->active = command.enabled;
            changed = true;
          }
          break;
        case Operation::Parent: {
          auto* parent = FindActor(command.source);
          if ((!command.source || parent) && !object->Reparent(parent))
            Logger::log(1, "Script: reparent request could not be fulfilled\n");
          break;
        }
        case Operation::ComponentEnabled:
          for (auto& component : object->components) if (component.classId == command.text) component.enabled = command.enabled;
          break;
        default: break;
      }
      continue;
    }
    const auto it = std::ranges::find_if(mActors, [&](const auto& a) { return a->id == command.id; });
    if (it == mActors.end() || (*it)->destroyed) continue;
    changed = true;
    auto& actor = **it;
    actor.destroyPending = true;
    actor.UnlinkChildren();
    actor.Unlink();
    if (!actor.prefabReferenceKey.empty()) mPrefabObjectHandles.erase(actor.prefabReferenceKey);
    if (actor.spawned && mWorld.despawn) {
      const auto key = actor.ownerKey;
      EndActor(actor);
      mActors.erase(it);
      mWorld.despawn(key);
    } else {
      EndActor(actor);
      actor.destroyed = true;
      actor.destroyPending = false;
      if (actor.active && mWorld.hide) mWorld.hide(actor.ownerKey, true);
    }
  }
  // Reconcile once for the committed state, so disable+enable in the same
  // batch does not invent an intermediate lifecycle transition. Re-enabled
  // components run Enable later, after the host refreshes actor membership.
  for (auto& actor : mActors) {
    for (auto it = actor->components.rbegin(); it != actor->components.rend(); ++it) {
      if (!actor->active || actor->destroyPending || !it->enabled || !it->healthy) DispatchDisable(*actor, &*it);
    }
  }
  return changed;
}

void ScriptRuntime::SetInput(ScriptInputState input) {
  mFixedInput.down = input.down;
  mFixedInput.mousePosition = input.mousePosition;
  if (!input.focused) mFixedInput = input;
  else {
    mFixedInput.pressed.insert(input.pressed.begin(), input.pressed.end());
    mFixedInput.released.insert(input.released.begin(), input.released.end());
    mFixedInput.mouseDelta += input.mouseDelta;
  }
  mFixedInput.focused = input.focused;
  mFixedInput.actionsDown = input.actionsDown;
  mFixedInput.axes = input.axes;
  mFixedInput.axes2D = input.axes2D;
  mFixedInput.connectedGamepads = input.connectedGamepads;
  if (!input.focused || !input.actionsActive || input.resetActionEdges) {
    mFixedInput.actionsPressed.clear(); mFixedInput.actionsReleased.clear(); mFixedInput.mouseScrollDelta = glm::vec2(0);
  }
  if (input.focused && input.actionsActive && !mTime.paused) {
    mFixedInput.actionsPressed.insert(input.actionsPressed.begin(), input.actionsPressed.end());
    mFixedInput.actionsReleased.insert(input.actionsReleased.begin(), input.actionsReleased.end());
    mFixedInput.mouseScrollDelta += input.mouseScrollDelta;
  }
  mInput = std::move(input);
}

std::vector<glm::vec3> ScriptRuntime::FindNavigationPath(glm::vec3 start, glm::vec3 end, float tolerance) {
  if (mStopping || !mWorld.findNavigationPath || !IsFinite(start) || !IsFinite(end) ||
      !std::isfinite(tolerance) || tolerance < 0 || tolerance > 100.0f) return {};
  for (const auto& entry : mNavigationCache)
    if (entry.start == start && entry.end == end && entry.tolerance == tolerance) return entry.path;
  if (mNewNavigationQueries >= 4) return {};
  ++mNewNavigationQueries;
  auto path = mWorld.findNavigationPath(start, end, tolerance);
  if (mNavigationCache.size() == 32) mNavigationCache.erase(mNavigationCache.begin());
  mNavigationCache.push_back({start, end, tolerance, path});
  return path;
}

float ScriptRuntime::BeginFrame(float unscaledSeconds) {
  mNewNavigationQueries = mNavigationClearanceTests = mNavigationLookaheadTests = 0;
  ++mFrameSerial;
  mFrameTicked = mFrameTimersDispatched = mFrameLateDispatched = false;
  if (mNextPaused != mTime.paused) {
    mFixedInput.pressed.clear(); mFixedInput.released.clear(); mFixedInput.mouseDelta = glm::vec2(0);
    mFixedInput.actionsPressed.clear(); mFixedInput.actionsReleased.clear(); mFixedInput.mouseScrollDelta = glm::vec2(0);
  }
  mTime.paused = mNextPaused;
  mTime.scale = mNextScale;
  mTime.unscaledDelta = std::isfinite(unscaledSeconds) ? std::max(0.0f, unscaledSeconds) : 0.0f;
  mTime.delta = mTime.paused ? 0.0f : std::min(mTime.unscaledDelta, 1.0e6f) * mTime.scale;
  mTime.realTime += mTime.unscaledDelta;
  mTime.gameTime += mTime.delta;
  return mTime.delta;
}

void ScriptRuntime::Tick(float unscaledSeconds) {
  BeginFrame(unscaledSeconds);
  TickFrame();
}

void ScriptRuntime::TickFrame() {
  if (mFrameTicked || mTime.unscaledDelta == 0 || mActors.empty()) return;
  mFrameTicked = true;
  const float deltaSeconds = mTime.delta;
  constexpr float step = ScriptFixedStep;
  if (mTime.paused) {
    for (auto& actor : mActors) {
      if (!actor->active || actor->destroyed || actor->destroyPending) continue;
      for (auto& component : actor->components) {
        if (actor->destroyPending) break;
        if (!component.CanDispatch()) continue;
        ScriptContext ctx(actor.get(), ScriptActorState::Host, actor->variables, component.properties, component.metadata,
                          component.classId, &component);
        component.healthy = Invoke(component.classId, "PausedTick", [&] { component.script->PausedTick(ctx, mTime.unscaledDelta); });
      }
    }
    return;
  }
  SyncHierarchy();
  ExpireDestroys(deltaSeconds);
  for (auto& actor : mActors) BeginActor(*actor);
  mFixedAccumulator += std::min(deltaSeconds, 4.0f * step);
  mFixedDispatch = true;
  while (mFixedAccumulator >= step) {
    Update(step, true);
    mFixedInput.pressed.clear(); mFixedInput.released.clear(); mFixedInput.mouseDelta = glm::vec2(0);
    mFixedInput.actionsPressed.clear(); mFixedInput.actionsReleased.clear(); mFixedInput.mouseScrollDelta = glm::vec2(0);
    mFixedAccumulator -= step;
  }
  mFixedDispatch = false;
  Update(deltaSeconds, false);
  // Scripts can replace the route or stop it before this frame's automatic work.
  for (auto& actor : mActors) actor->ProcessNavigationReplan();
}

void ScriptRuntime::Update(float deltaSeconds, bool fixed) {
  for (auto& actor : mActors) {
    if (!actor->active || actor->destroyed || actor->destroyPending) continue;
    for (auto& component : actor->components) {
      if (actor->destroyPending) break;
      if (!component.CanDispatch()) continue;
      ScriptContext context(actor.get(), ScriptActorState::Host, actor->variables, component.properties, component.metadata, component.classId, &component);
      component.healthy = Invoke(component.classId, fixed ? "FixedTick" : "Tick", [&] {
        if (fixed) component.script->FixedTick(context, deltaSeconds);
        else component.script->Tick(context, deltaSeconds);
      });
    }
  }
}

void ScriptRuntime::StepNavigation(float fixedDelta) {
  if (mStopping || mTime.paused || !mNavigationOwners || !std::isfinite(fixedDelta) ||
      fixedDelta <= 0 || fixedDelta > ScriptFixedStep) return;
  for (auto& actor : mActors) actor->StepNavigation(fixedDelta);
}

void ScriptRuntime::DispatchContacts(const std::set<std::tuple<GameObjectId, GameObjectId, bool>>& contacts) {
  auto notify = [&](GameObjectId id, GameObjectId other, bool trigger, bool entered) {
    auto* actor = FindActor(id);
    if (!actor || !actor->active) return;
    const ScriptContact event{FindActor(other) ? other : GameObjectId{}, entered, trigger};
    for (auto& component : actor->components) {
      if (!component.CanDispatch() || actor->destroyPending) continue;
      ScriptContext context(actor, ScriptActorState::Host, actor->variables, component.properties, component.metadata, component.classId, &component);
      component.healthy = Invoke(component.classId, "Contact", [&] { component.script->Contact(context, event); });
    }
  };
  for (const auto& [a,b,trigger] : mContacts) if (!contacts.contains({a,b,trigger})) { notify(a,b,trigger,false); notify(b,a,trigger,false); }
  for (const auto& [a,b,trigger] : contacts) if (!mContacts.contains({a,b,trigger})) { notify(a,b,trigger,true); notify(b,a,trigger,true); }
  mContacts = contacts;
}

void ScriptRuntime::DispatchPhysicsContact(GameObjectId first, GameObjectId second, bool firstIsLevel, bool secondIsLevel,
    ScriptContactPhase phase, bool trigger, const ScriptCollision& towardFirst) {
  if (mStopping) return;
  const auto notify = [&](GameObjectId id, GameObjectId other, bool level, bool reverse) {
    auto* actor = FindActor(id);
    if (!actor || !actor->active) return;
    auto collision = towardFirst;
    collision.level = level;
    if (reverse) {
      std::swap(collision.selfCollider, collision.otherCollider);
      if (collision.normal) collision.normal = -*collision.normal;
      if (collision.relativeVelocity) collision.relativeVelocity = -*collision.relativeVelocity;
      if (collision.impulse) collision.impulse = -*collision.impulse;
    }
    for (auto& component : actor->components) {
      if (actor->destroyPending) break;
      if (!component.CanDispatch()) continue;
      const auto* counterpart = FindActor(other);
      collision.other = counterpart && counterpart->active ? other : GameObjectId{};
      if (!level && !collision.other && phase != ScriptContactPhase::Exit) break;
      ScriptContext context(actor, ScriptActorState::Host, actor->variables, component.properties, component.metadata,
                            component.classId, &component);
      component.healthy = Invoke(component.classId, trigger ? "Trigger" : "Collision", [&] {
        if (trigger) component.script->Trigger(context, phase,
            {collision.other, level, !reverse, collision.selfCollider, collision.otherCollider});
        else component.script->Collision(context, phase, collision);
      });
    }
  };
  if (!firstIsLevel) notify(first, second, secondIsLevel, false);
  if (!secondIsLevel) notify(second, first, firstIsLevel, true);
}

UIId ScriptRuntime::FindUI(std::string_view key, bool byId) const {
  if (!mWorld.ui || key.empty() || key.size() > 128) return {};
  const auto canonical = byId ? scene_object_ids::Canonical(key) : std::string{};
  if (byId && canonical.empty()) return {};
  UIId found;
  for (std::size_t i = 0; i < mWorld.ui->size(); ++i) {
    const auto& node = (*mWorld.ui)[i];
    if (byId ? node.id == canonical : node.name == key) {
      if (found) return {};
      found = {mGeneration, static_cast<std::uint32_t>(i + 1)};
    }
  }
  return found;
}

game_ui::Node* ScriptRuntime::GetUI(UIId id) const {
  if (!mWorld.ui || !id || id.generation != mGeneration || id.slot > mWorld.ui->size()) return nullptr;
  return &(*mWorld.ui)[id.slot - 1];
}

bool ScriptRuntime::ApplyUI(UIId id, const detail::UICommand& cmd) {
  const auto node = GetUI(id);
  if (!node) return false;
  using game_ui::Kind;
  using detail::UIOp;
  if (cmd.op == UIOp::Focus) {
    return !mStopping && mWorld.focusUI && game_ui::IsPointerControl(node->kind) &&
        game_ui::Interactive(*mWorld.ui, *node) && mWorld.focusUI(node->id);
  }
  if (cmd.op == UIOp::ScrollY) {
    if (mStopping || node->kind != Kind::ScrollView || !std::isfinite(cmd.vector.x) || !mWorld.uiScrollViewport) return false;
    const auto viewport = mWorld.uiScrollViewport(true);
    if (!viewport) return false;
    const auto metrics = game_ui::MeasureScrollView(*mWorld.ui, *viewport, *node);
    if (!metrics) return false;
    node->scrollY = std::clamp(cmd.vector.x, 0.f, metrics->limit);
    return true;
  }
  auto next = *node;
  switch (cmd.op) {
    case UIOp::Text:
      if (!game_ui::HasText(node->kind) || cmd.text.size() > 4096) return false;
      if (next.text != cmd.text) next.textSelection = {};
      next.text = cmd.text; break;
    case UIOp::Checked:
      if (next.kind != Kind::Checkbox) return false;
      next.checked = cmd.flag; break;
    case UIOp::Visible: next.visible = cmd.flag; break;
    case UIOp::Enabled: next.enabled = cmd.flag; break;
    case UIOp::Value:
      if (next.kind != Kind::ProgressBar) return false;
      next.value = cmd.vector.x; break;
    case UIOp::SliderValue:
      if (next.kind != Kind::Slider) return false;
      next.value = cmd.vector.x; break;
    case UIOp::DropdownOption:
      if (next.kind != Kind::Dropdown || !(cmd.vector.x >= 0 && cmd.vector.x < next.options.size()) ||
          std::floor(cmd.vector.x) != cmd.vector.x) return false;
      next.selectedOption = static_cast<int>(cmd.vector.x); break;
    case UIOp::Maximum:
      if (next.kind != Kind::ProgressBar) return false;
      next.maximum = cmd.vector.x;
      next.value = std::min(next.value, next.maximum); break;
    case UIOp::Color: next.color = cmd.vector; break;
    case UIOp::Image:
      if (next.kind != Kind::Image || cmd.text.size() > 512 || (!cmd.text.empty() &&
          (!mWorld.hasUIImage || !mWorld.hasUIImage(cmd.text)))) return false;
      next.image = cmd.text; break;
    case UIOp::Position:
      if (next.kind == Kind::Canvas) return false;
      next.transform.position = glm::vec2(cmd.vector); break;
    case UIOp::Size:
      if (next.kind == Kind::Canvas) return false;
      next.transform.size = glm::vec2(cmd.vector); break;
    default: return false;
  }
  if (!game_ui::ValidateNode(next)) return false;
  *node = std::move(next);
  return true;
}

bool ScriptRuntime::QueueUIActivation(std::string_view guid) {
  if (mStopping || mUIEvents.size() >= 128) return false;
  const auto id = FindUI(guid, true);
  const auto* node = GetUI(id);
  if (!node || !game_ui::IsClickable(node->kind)) return false;
  mUIEvents.push_back({id, {}});
  return true;
}

bool ScriptRuntime::QueueUISliderSample(std::string_view guid, float fraction) {
  if (mStopping || !(fraction >= 0.f && fraction <= 1.f)) return false;
  const auto id = FindUI(guid, true);
  const auto* node = GetUI(id);
  if (!node || node->kind != game_ui::Kind::Slider) return false;
  // Coalesce adjacent samples of this slider without reordering other UI input.
  if (!mUIEvents.empty() && mUIEvents.back().id == id && mUIEvents.back().sliderFraction) {
    mUIEvents.back().sliderFraction = fraction;
    return true;
  }
  if (mUIEvents.size() >= 128) return false;
  mUIEvents.push_back({id, fraction});
  return true;
}

bool ScriptRuntime::QueueUISliderStep(std::string_view guid, bool increase) {
  if (mStopping || mUIEvents.size() >= 128) return false;
  const auto id = FindUI(guid, true);
  const auto* node = GetUI(id);
  if (!node || node->kind != game_ui::Kind::Slider) return false;
  mUIEvents.push_back({id, {}, increase ? 1 : -1});
  return true;
}

bool ScriptRuntime::QueueUIDropdownOption(std::string_view guid, int index) {
  if (mStopping || mUIEvents.size() >= 128) return false;
  const auto id = FindUI(guid, true);
  const auto* node = GetUI(id);
  if (!node || node->kind != game_ui::Kind::Dropdown || index < 0 || static_cast<std::size_t>(index) >= node->options.size()) return false;
  mUIEvents.push_back({.id = id, .dropdownOption = index});
  return true;
}

bool ScriptRuntime::QueueUITextAction(std::string_view guid, UITextAction action, char32_t character, bool extend) {
  if (mStopping || mUIEvents.size() >= 128) return false;
  if (action == UITextAction::Append && game_ui::EncodeInputCharacter(character).empty()) return false;
  const auto id = FindUI(guid, true);
  const auto* node = GetUI(id);
  if (!node || node->kind != game_ui::Kind::TextInput) return false;
  mUIEvents.push_back({id, {}, 0, action, character, extend});
  return true;
}

void ScriptRuntime::UpdateUIBindings() {
  if (!mWorld.ui || mStopping) return;
  for (auto& node : *mWorld.ui) {
    if (!node.progressBinding) continue;
    const auto& binding = *node.progressBinding;
    const auto found = mSceneObjectHandles.find(binding.object);
    const auto* actor = found != mSceneObjectHandles.end() ? FindActor(found->second) : nullptr;
    if (!actor || !actor->active) continue;
    const auto number = [&](std::string_view key) -> std::optional<float> {
      const auto it = actor->variables.find(key);
      if (it == actor->variables.end()) return {};
      return std::visit([](const auto& value) -> std::optional<float> {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, int> || std::is_same_v<T, float> || std::is_same_v<T, double>) {
          if (std::isfinite(value) && std::abs(static_cast<double>(value)) <= (std::numeric_limits<float>::max)())
            return static_cast<float>(value);
        }
        return {};
      }, it->second);
    };
    const auto value = number(binding.value);
    const auto maximum = binding.maximum.empty() ? std::optional<float>(node.maximum) : number(binding.maximum);
    if (!value || !maximum || *maximum <= 0) continue;
    node.maximum = *maximum;
    node.value = std::clamp(*value, 0.0f, *maximum);
  }
}

void ScriptRuntime::SampleUIPointer(std::string_view guid) {
  if (mStopping) return;
  if (const auto* current = GetUI(mSampledUIHover); current && current->id == guid) return;
  const auto id = FindUI(guid, true);
  const auto* node = GetUI(id);
  mSampledUIHover = node && game_ui::IsPointerControl(node->kind) ? id : UIId{};
}

void ScriptRuntime::DeliverUIEvent(UIId id, std::string_view name, detail::UIInterest interest,
                                   std::optional<ScriptValue> payload) {
  const ScriptEvent message{std::string(name), {}, std::move(payload), id};
  for (auto& actor : mActors) {
    if (!actor->CanUseUI()) continue;
    for (auto& component : actor->components) {
      if (actor->destroyPending) break;
      if (!component.CanDispatch()) continue;
      const auto it = component.uiSubscriptions.find(id);
      if (it == component.uiSubscriptions.end() || !(it->second & static_cast<unsigned>(interest))) continue;
      ScriptContext ctx(actor.get(), ScriptActorState::Host, actor->variables, component.properties,
                        component.metadata, component.classId, &component);
      component.healthy = Invoke(component.classId, name.data(), [&] { component.script->Event(ctx, message); });
    }
  }
}

void ScriptRuntime::DispatchUIEvents() {
  if (mStopping) return;
  const auto batch = std::exchange(mUIEvents, {});
  for (const auto& input : batch) {
    const auto id = input.id;
    auto* node = GetUI(id);
    if (!node || !game_ui::Interactive(*mWorld.ui, *node)) continue;
    if (input.dropdownOption) {
      const auto index = *input.dropdownOption;
      if (node->kind == game_ui::Kind::Dropdown && index >= 0 && static_cast<std::size_t>(index) < node->options.size() &&
          index != node->selectedOption) {
        node->selectedOption = index;
        DeliverUIEvent(id, UIValueChanged, detail::UIInterest::Value, ScriptValue{index});
      }
      continue;
    }
    if (input.textAction) {
      if (node->kind != game_ui::Kind::TextInput) continue;
      if (*input.textAction == UITextAction::Submit) {
        DeliverUIEvent(id, UISubmit, detail::UIInterest::Submit, ScriptValue{node->text});
        continue;
      }
      if (*input.textAction == UITextAction::Copy || *input.textAction == UITextAction::Cut) {
        const auto selected = game_ui::SelectedInputText(node->text, node->textSelection);
        if (!selected.empty() && mWorld.writeUIClipboard && mWorld.writeUIClipboard(selected) &&
            *input.textAction == UITextAction::Cut &&
            game_ui::EditInputText(node->text, node->textSelection, game_ui::TextEdit::Delete)) {
          DeliverUIEvent(id, UIValueChanged, detail::UIInterest::Value, ScriptValue{node->text});
        }
        continue;
      }
      using Edit = game_ui::TextEdit;
      Edit edit;
      switch (*input.textAction) {
        case UITextAction::Append: edit = Edit::Insert; break;
        case UITextAction::Backspace: edit = Edit::Backspace; break;
        case UITextAction::Delete: edit = Edit::Delete; break;
        case UITextAction::Left: edit = Edit::Left; break;
        case UITextAction::Right: edit = Edit::Right; break;
        case UITextAction::Home: edit = Edit::Home; break;
        case UITextAction::End: edit = Edit::End; break;
        case UITextAction::SelectAll: edit = Edit::SelectAll; break;
        case UITextAction::Paste: edit = Edit::Paste; break;
        default: continue;
      }
      const auto paste = edit == Edit::Paste && mWorld.readUIClipboard ? mWorld.readUIClipboard() : std::string{};
      if (game_ui::EditInputText(node->text, node->textSelection, edit, input.character, input.extendSelection, paste))
        DeliverUIEvent(id, UIValueChanged, detail::UIInterest::Value, ScriptValue{node->text});
      continue;
    }
    const bool slider = input.sliderFraction.has_value() || input.sliderStep != 0;
    if (slider ? node->kind != game_ui::Kind::Slider : !game_ui::IsClickable(node->kind)) continue;
    const bool checkbox = node->kind == game_ui::Kind::Checkbox;
    const auto name = slider || checkbox ? UIValueChanged : UIButtonClick;
    ScriptValue payload;
    if (slider) {
      const double low = node->minimum, high = node->maximum;
      const auto next = static_cast<float>(input.sliderFraction
          ? std::lerp(low, high, double(*input.sliderFraction))
          : std::clamp(double(node->value) + (high - low) * 0.05 * input.sliderStep, low, high));
      if (next == node->value) continue;
      node->value = next;
      payload = next;
    } else if (checkbox) {
      node->checked = !node->checked;
      payload = node->checked;
    } else payload = node->id;
    DeliverUIEvent(id, name, slider || checkbox ? detail::UIInterest::Value : detail::UIInterest::Button,
                   std::move(payload));
  }
  // Use only the latest sample; hover cannot displace clicks and slider updates in the queue.
  const auto eligible = [&] {
    const auto* node = GetUI(mSampledUIHover);
    return node && game_ui::Interactive(*mWorld.ui, *node);
  };
  const auto next = eligible() ? mSampledUIHover : UIId{};
  if (next == mDispatchedUIHover) return;
  if (const auto previous = std::exchange(mDispatchedUIHover, {}); GetUI(previous))
    DeliverUIEvent(previous, UIPointerExit, detail::UIInterest::Pointer);
  if (next && eligible()) { // An Exit handler can hide the next control.
    mDispatchedUIHover = next;
    DeliverUIEvent(next, UIPointerEnter, detail::UIInterest::Pointer);
  }
}

void ScriptRuntime::DispatchEvents() {
  if (mStopping || mTime.paused || mDispatchingEvents || mEvents.empty()) return;
  mDispatchingEvents = true;
  auto batch = std::exchange(mEvents, {});
  for (const auto& delivery : batch) {
    mEventHops = delivery.hops;
    for (auto& actor : mActors) {
      if (!actor->active || actor->destroyed || actor->destroyPending) continue;
      if (delivery.target && delivery.target != actor->id) continue;
      if (!delivery.tag.empty() && actor->tag != delivery.tag) continue;
      for (auto& component : actor->components) {
        if (actor->destroyPending) break;
        if (!component.CanDispatch() || (!delivery.target && !component.subscriptions.contains(delivery.message.name))) continue;
        ScriptContext context(actor.get(), ScriptActorState::Host, actor->variables, component.properties, component.metadata,
                              component.classId, &component);
        component.healthy = Invoke(component.classId, "Event", [&] { component.script->Event(context, delivery.message); });
      }
    }
  }
  mEventHops = 0;
  mDispatchingEvents = false;
}

void ScriptRuntime::DispatchAnimationEvent(GameObjectId owner, const ScriptAnimationEvent& event) {
  if (mStopping || mTime.paused) return;
  auto* actor = FindActor(owner);
  if (!actor || !actor->active) return;
  for (auto& component : actor->components) {
    if (actor->destroyPending) break;
    if (!component.CanDispatch()) continue;
    ScriptContext ctx(actor, ScriptActorState::Host, actor->variables, component.properties, component.metadata,
                      component.classId, &component);
    component.healthy = Invoke(component.classId, "AnimationEvent", [&] { component.script->AnimationEvent(ctx, event); });
  }
}

void ScriptRuntime::DispatchTimers() {
  if (mStopping || mFrameTimersDispatched || !mFrameTicked || mTime.delta <= 0) return;
  mFrameTimersDispatched = true;
  struct Due { ScriptActorState& actor; ActiveComponent& component; std::string name; std::uint64_t revision; };
  std::vector<Due> due;
  for (auto& actor : mActors) {
    if (!actor->active || actor->destroyed || actor->destroyPending) continue;
    for (auto& component : actor->components) {
      if (!component.CanDispatch()) continue;
      for (auto& [name, timer] : component.timers) {
        if (timer.paused || timer.expired || timer.changedFrame == mFrameSerial) continue;
        timer.elapsed += mTime.delta;
        if (timer.elapsed < timer.duration) continue;
        timer.expired = !timer.repeat;
        // Coalesce missed periods but carry the fractional remainder (no drift or burst).
        timer.elapsed = timer.repeat ? std::fmod(timer.elapsed, timer.duration) : timer.duration;
        due.push_back({*actor, component, name, timer.revision});
      }
    }
  }
  for (const auto& entry : due) {
    auto& [actor, component, name, revision] = entry;
    if (actor.destroyPending || actor.destroyed || !actor.active || !component.CanDispatch()) continue;
    const auto timer = component.timers.find(name);
    if (timer == component.timers.end() || timer->second.revision != revision) continue;
    ScriptContext ctx(&actor, ScriptActorState::Host, actor.variables, component.properties, component.metadata,
                      component.classId, &component);
    component.healthy = Invoke(component.classId, "TimerExpired", [&] { component.script->TimerExpired(ctx, name); });
  }
}

void ScriptRuntime::DispatchLateUpdate() {
  if (mStopping || !mFrameTicked || mFrameLateDispatched || mTime.paused) return;
  mFrameLateDispatched = true;
  for (auto& actor : mActors) {
    if (!actor->active || actor->destroyed || actor->destroyPending) continue;
    for (auto& component : actor->components) {
      if (actor->destroyPending) break;
      if (!component.CanDispatch()) continue;
      ScriptContext ctx(actor.get(), ScriptActorState::Host, actor->variables, component.properties, component.metadata,
                        component.classId, &component);
      component.healthy = Invoke(component.classId, "LateTick", [&] { component.script->LateTick(ctx, mTime.delta); });
    }
  }
}

void ScriptRuntime::DispatchDisable(ScriptActorState& actor, void* opaque) {
  auto& component = *static_cast<ActiveComponent*>(opaque);
  if (actor.navigation && actor.navigation->owner == &component) actor.ReleaseNavigation();
  if (!std::exchange(component.liveEnabled, false)) return;
  ScriptContext ctx(&actor, ScriptActorState::Host, actor.variables, component.properties, component.metadata,
                    component.classId, &component);
  const auto ok = Invoke(component.classId, "Disable", [&] { component.script->Disable(ctx); });
  component.healthy &= ok;
}

void ScriptRuntime::EndActor(ScriptActorState& actor) {
  for (auto it = actor.components.rbegin(); it != actor.components.rend(); ++it) DispatchDisable(actor, &*it);
  for (auto it = actor.components.rbegin(); it != actor.components.rend(); ++it) {
    if (!it->initialized) continue;
    ScriptContext context(&actor, ScriptActorState::Host, actor.variables, it->properties, it->metadata, it->classId, &*it);
    Invoke(it->classId, "EndPlay", [&] { it->script->EndPlay(context); });
  }
  actor.ReleaseNavigation();
  actor.components.clear();
  if (actor.changedLocation) actor.actor->SetLocation(actor.initialLocation);
  if (actor.changedRotation) actor.actor->SetRotation(actor.initialRotation);
  if (actor.changedScale) actor.actor->SetScale(actor.initialScale);
  actor.actor->RestoreAnimation();
  actor.actor->RestoreLayer();
  actor.actor->RestoreModelAppearance();
}

void ScriptRuntime::Remove(const void* ownerKey) {
  const auto it = std::find_if(mActors.begin(), mActors.end(),
      [ownerKey](const auto& actor) { return actor->ownerKey == ownerKey; });
  if (it == mActors.end()) return;
  (*it)->destroyPending = true;
  (*it)->UnlinkChildren();
  (*it)->Unlink();
  if (!(*it)->prefabReferenceKey.empty()) mPrefabObjectHandles.erase((*it)->prefabReferenceKey);
  EndActor(**it);
  mActors.erase(it);
}

void ScriptRuntime::EndScene(bool restoreHostMembership, bool retainPersistent) {
  mStopping = true;
  mScenePreparation = {};
  mIncrementalScene = false;
  const auto keep = [retainPersistent](const ScriptActorState& actor) {
    return retainPersistent && actor.persistent && !actor.destroyPending && !actor.destroyed;
  };
  for (auto it = mActors.rbegin(); it != mActors.rend(); ++it) {
    if (!keep(**it)) EndActor(**it);
    else for (auto& component : (*it)->components) component.uiSubscriptions.clear();
  }
  for (const auto& actor : mActors) if (!keep(*actor)) {
    actor->UnlinkChildren();
    actor->Unlink(); // Also remove a discarded child from a retained parent's list.
  }
  mSceneObjectHandles.clear();
  mEnvironmentOverrides = {};
  if (restoreHostMembership) for (const auto& actor : mActors) {
    if (actor->spawned && mWorld.despawn) mWorld.despawn(actor->ownerKey);
    if (!actor->spawned && (actor->destroyed || !actor->active) && mWorld.hide) mWorld.hide(actor->ownerKey, false);
  }
  std::erase_if(mActors, [&](const auto& actor) { return !keep(*actor); });
  std::erase_if(mPrefabObjectHandles, [&](const auto& item) { return !FindActor(item.second); });
  std::erase_if(mDelayedDestroy, [&](const auto& item) { return !FindActor(item.first); });
  // Legacy OnContact should not replay Enter for an unchanged retained object pair.
  // Its level contacts use a null ID and are rebaselined on replacement.
  std::erase_if(mContacts, [&](const auto& pair) {
    return !FindActor(std::get<0>(pair)) || !FindActor(std::get<1>(pair));
  });
  mCommands.clear(); mEvents.clear(); mUIEvents.clear(); mQueuedScene.clear();
  mSampledUIHover = mDispatchedUIHover = {};
  mEventHops = 0; mDispatchingEvents = false; mFixedAccumulator = 0;
  mDebugDraw.Clear();
  mNavigationCache.clear();
  mNewNavigationQueries = mNavigationOwners = mNavigationClearanceTests = mNavigationLookaheadTests = 0;
  mStopping = false;
}

void ScriptRuntime::Stop(bool restoreHostMembership) {
  EndScene(restoreHostMembership);
  mRegistry = {}; mModule.reset(); mWorld = {}; mSaveStore.Stop();
  mCurrentScene.clear(); mSceneLoadState = ScriptSceneLoadState::Idle; mSceneProgress = 0;
  mInput = {}; mFixedInput = {};
  mTime = {}; mNextScale = 1; mNextPaused = mFrameTicked = mFrameTimersDispatched = mFrameLateDispatched = mFixedDispatch = false;
  mFrameSerial = 0;
  mStopping = false;
}

} // namespace scripting
