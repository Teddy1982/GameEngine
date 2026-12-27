#include "../src/model/AssimpInstance.h"
#include "../src/model/PhysXWorld.h"
#include "../src/scripting/ScriptInstanceActor.h"
#include "../src/scripting/ScriptBehaviour.h"
#include "../src/tools/AudioManager.h"
#include "../src/tools/Camera.h"
#include "../src/tools/GroundNavigation.h"

#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <thread>
#include <iostream>
#include <limits>

// The production PhysX, audio and ScriptInstanceActor code are linked without the Vulkan renderer.
std::shared_ptr<AssimpModel> MakeHeadlessAnimatedModel(bool cyclic = false);

namespace {
using namespace scripting;
#define CHECK(x) do { if (!(x)) { std::cerr << __FILE__ << ':' << __LINE__ << " failed: " #x "\n"; std::exit(1); } } while (false)

bool Near(glm::vec3 a, glm::vec3 b, float tolerance = 0.001f) { return glm::length(a - b) < tolerance; }
constexpr float Step = 1.0f / 60.0f;

std::shared_ptr<AssimpInstance> MakeBody(std::string name, PhysicsBodyType type, glm::vec3 position, int index,
                                        PhysicsCollider collider = PhysicsCollider::box,
                                        PhysicsShapeRole role = PhysicsShapeRole::simulation) {
  auto model = std::make_shared<AssimpModel>();
  auto& config = model->getModelSettings();
  config.msModelFilename = std::move(name);
  config.isPhysX = {type, true, true, collider, role};
  auto instance = std::make_shared<AssimpInstance>(model, position);
  instance->setInstanceIndexPosition(index);
  return instance;
}

class NavigationFollowerProbe final : public ScriptBehaviour {
public:
  static inline bool rejected, stop, resume, pause, unpause, release, useAuthored, setRamp, replaceRoute;
  static inline std::optional<bool> canTurn;
  static inline ScriptNavigationState observed;
  static inline std::optional<float> remaining;
  static inline glm::vec3 destination{4,0,0};
  void OnStart(ScriptContext& ctx) override {
    auto nav = ctx.Navigation();
    CHECK(nav.GetState() == ScriptNavigationState::Disabled && !nav.HasPath());
    CHECK(nav.SetNavigationEnabled(true) != rejected);
    if (rejected) return;
    CHECK(nav.GetState() == ScriptNavigationState::Idle);
    CHECK(!nav.SetTurnSpeed(-1) && !nav.SetTurnSpeed(721) && !nav.SetTurnSpeed(std::numeric_limits<float>::quiet_NaN()));
    if (canTurn) {
      CHECK(nav.SetTurnSpeed(180) == *canTurn);
    }
    CHECK(!nav.SetSpeed(0) && !nav.SetSpeed(21) && !nav.SetStoppingDistance(-1));
    CHECK(!nav.SetAcceleration(-1) && !nav.SetAcceleration(0.5f) && !nav.SetAcceleration(101) &&
          !nav.SetAcceleration(std::numeric_limits<float>::quiet_NaN()));
    CHECK(!nav.SetDeceleration(-1) && !nav.SetDeceleration(0.5f) && !nav.SetDeceleration(101) &&
          !nav.SetDeceleration(std::numeric_limits<float>::infinity()));
    if (!useAuthored) CHECK(nav.SetSpeed(6) && nav.SetStoppingDistance(0.25f) && nav.SetAcceleration(0));
    CHECK(nav.SetDestination(destination) && nav.GetDestination() == destination && nav.HasPath());
    CHECK(!nav.GetCurrentPath().empty() && !nav.SetDestination({100,0,0}) && nav.GetDestination() == destination);
    CHECK(!ctx.Transform().SetPosition({9,0,0}) && !ctx.Transform().SetRotation({0,92,0}));
    CHECK(!ctx.Physics().MoveKinematic({9,0,0}) && !ctx.Physics().SetKinematic(false));
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    auto nav = ctx.Navigation();
    observed = nav.GetState(); remaining = nav.GetRemainingDistance();
    CHECK(nav.HasReachedDestination() == (observed == ScriptNavigationState::Reached));
    if (std::exchange(setRamp, false)) CHECK(nav.SetAcceleration(60));
    if (std::exchange(replaceRoute, false)) CHECK(nav.SetDestination(destination));
    if (std::exchange(stop, false)) CHECK(nav.Stop());
    if (std::exchange(resume, false)) CHECK(nav.Resume());
    if (std::exchange(pause, false)) ctx.Time().PauseGame();
    if (std::exchange(release, false)) CHECK(ctx.GameObject().SetComponentEnabled(ctx.Self(), "NavProbe", false));
  }
  void OnPausedUpdate(ScriptContext& ctx, float) override { if (std::exchange(unpause, false)) ctx.Time().ResumeGame(); }
  void OnDisable(ScriptContext& ctx) override { CHECK(!ctx.Navigation().IsNavigationEnabled()); }
};
class NavigationObserver final : public ScriptBehaviour {
  void OnStart(ScriptContext& ctx) override {
    CHECK(!ctx.Navigation().SetNavigationEnabled(true));
    if (!NavigationFollowerProbe::rejected)
      CHECK(ctx.Navigation().HasPath() && !ctx.Navigation().Stop() && !ctx.Navigation().SetAcceleration(60) &&
          !ctx.Navigation().SetDeceleration(10) && !ctx.Navigation().SetTurnSpeed(180) && !ctx.Navigation().SetNavigationEnabled(false));
  }
};

void VerifyNavigationFollower() {
  using Probe = NavigationFollowerProbe;
  using Status = ScriptNavigationState;
  using Face = navigation::GroundNavigation::Face;
  const glm::vec3 a(-10,0,-10), b(-10,0,10), c(10,0,-10), d(10,0,10);
  navigation::GroundNavigation graph;
  CHECK(graph.Rebuild(std::array{Face{a,b,c}, Face{c,b,d}}, 30));
  ScriptRegistry registry;
  CHECK(registry.Register<Probe>("NavProbe", "Navigation Follower"));
  CHECK(registry.Register<NavigationObserver>("NavOther", "Navigation Observer"));
  for (const auto shape : {PhysicsCollider::box, PhysicsCollider::capsule, PhysicsCollider::sphere}) {
    PhysXWorld physics;
    physics.setLevelGeometry({a,b,c,d, {3.8f,0,-3},{3.8f,0,3},{3.8f,3,-3},{3.8f,3,3}}, {0,1,2,2,1,3,4,5,6,6,5,7});
    auto mover = MakeBody("mover", PhysicsBodyType::kinematicBody, {0,0.65f,0}, 1, shape);
    auto authored = mover->getInstanceSettings();
    authored.isScriptNavigation = {3, 0.4f};
    mover->setInstanceSettings(authored);
    auto& settings = mover->getModel()->getModelSettings();
    settings.mManualAabbMinPhysX = {-0.25f,-0.25f,-0.25f};
    settings.mManualAabbMaxPhysX = {0.25f,0.25f,0.25f};
    settings.mCapsuleDimensionsPhysX = {0.25f,0.5f};
    settings.mCapsuleOffsetPhysX = glm::vec3(0);
    settings.BoundingSphereAdjustmentPhysX = {0,0,0,0.25f};
    auto blocker = MakeBody("blocker", PhysicsBodyType::dynamicBody, {2,0.65f,0}, 2, PhysicsCollider::box);
    blocker->getModel()->getModelSettings().mManualAabbMinPhysX = glm::vec3(-0.2f);
    blocker->getModel()->getModelSettings().mManualAabbMaxPhysX = glm::vec3(0.2f);
    auto trigger = MakeBody("trigger", PhysicsBodyType::none, {0.6f,0.65f,0}, 3, PhysicsCollider::box, PhysicsShapeRole::trigger);
    auto queryOnly = MakeBody("query", PhysicsBodyType::none, {0.8f,0.65f,0}, 4, PhysicsCollider::box, PhysicsShapeRole::sceneQuery);
    auto dynamic = MakeBody("unsupported", PhysicsBodyType::dynamicBody, {6,0.65f,5}, 5);
    std::vector<std::shared_ptr<AssimpInstance>> instances{mover, blocker, trigger, queryOnly, dynamic};
    const auto bindings = [&](const auto& target) {
      std::vector<ScriptBinding> result;
      for (const auto& instance : instances) {
        auto binding = BindScriptInstance(instance, nullptr, &physics);
        if (instance == target) binding.settings.components = {{"NavProbe", true, {}}, {"NavOther", true, {}}};
        result.push_back(std::move(binding));
      }
      return result;
    };
    ScriptWorld world;
    world.prepareInitialActors = [&] { physics.update(instances, 0, true, false); };
    world.findNavigationPath = [&](auto start, auto end, float gap) { return graph.FindPath(start,end,gap); };
    ScriptRuntime runtime;
    Probe::rejected = true;
    runtime.Start(registry, bindings(dynamic), {}, {}, world);
    runtime.Stop();
    Probe::rejected = false;
    runtime.Start(registry, bindings(mover), {}, {}, world);
    CHECK(mover->scriptNavigationOwned && !mover->scriptKinematicPose);
    const auto frame = [&](float dt = Step) {
      const auto scaled = runtime.BeginFrame(dt);
      runtime.FlushCommands(); runtime.TickFrame();
      physics.update(instances, scaled, true, false, [&](float step) { runtime.StepNavigation(step); });
    };
    frame(4 * Step);
    CHECK(Near(mover->getWorldPosition(), {0.4f,0.65f,0}));
    Probe::stop = true; frame();
    const auto stopped = mover->getWorldPosition();
    frame(4 * Step); CHECK(Probe::observed == Status::Stopped && mover->getWorldPosition() == stopped);
    Probe::resume = Probe::pause = true; frame();
    const auto pausing = mover->getWorldPosition();
    frame(4 * Step); CHECK(runtime.IsPaused() && mover->getWorldPosition() == pausing);
    Probe::unpause = true; frame(); frame(4 * Step);
    CHECK(!runtime.IsPaused() && mover->getWorldPosition().x > 0.8f);
    for (int i = 0; i < 10; ++i) frame(4 * Step);
    CHECK(Probe::observed == Status::Blocked && mover->getWorldPosition().x < 1.65f);
    CHECK(Near(blocker->getWorldPosition(), {2,0.65f,0}));
    // Move the dynamic object out of the way, but the cooked level wall still blocks the route.
    CHECK(physics.applyScriptBodyCommand(*blocker, {.op=detail::BodyOp::Teleport, .vector={2,0.65f,5}}));
    const float blockedX = mover->getWorldPosition().x;
    Probe::setRamp = Probe::resume = true; frame();
    CHECK(std::abs(mover->getWorldPosition().x - blockedX - Step) < 0.001f);
    for (int i = 0; i < 12; ++i) frame(4 * Step);
    CHECK(Probe::observed == Status::Blocked && mover->getWorldPosition().x > 3.2f && mover->getWorldPosition().x < 3.56f);
    CHECK(Probe::remaining && *Probe::remaining > 0.25f);
    Probe::release = true; frame(); frame();
    CHECK(!mover->scriptNavigationOwned && !mover->scriptKinematicPose);
    runtime.Stop();
    CHECK(Near(mover->getWorldPosition(), {0,0.65f,0}));
    physics.clear();
    Probe::destination = {1,0,0};
    Probe::useAuthored = true;
    runtime.Start(registry, bindings(mover), {}, {}, world);
    frame(4 * Step);
    CHECK(Near(mover->getWorldPosition(), {0.2f,0.65f,0}));
    for (int i = 0; i < 5; ++i) frame(4 * Step);
    CHECK(Probe::observed == Status::Reached && Near(mover->getWorldPosition(), {0.6f,0.65f,0}));
    CHECK(Probe::remaining && std::abs(*Probe::remaining - 0.4f) < 0.001f);
    runtime.Stop(); CHECK(!mover->scriptNavigationOwned);
    CHECK(mover->getScriptNavigationSettings() == authored.isScriptNavigation);
    physics.clear();
    authored.isScriptNavigation.acceleration = 60;
    mover->setInstanceSettings(authored);
    runtime.Start(registry, bindings(mover), {}, {}, world);
    frame(2 * Step); // 1 then 2 world units/s, not the target speed of 3 yet.
    CHECK(Near(mover->getWorldPosition(), {3 * Step,0.65f,0}));
    Probe::pause = true; frame();
    const auto pausedAt = mover->getWorldPosition();
    frame(4 * Step); CHECK(runtime.IsPaused() && mover->getWorldPosition() == pausedAt);
    Probe::unpause = true; frame(); frame();
    CHECK(std::abs(mover->getWorldPosition().x - pausedAt.x - 3 * Step) < 0.001f);
    const float beforeReplacement = mover->getWorldPosition().x;
    Probe::replaceRoute = true; frame();
    CHECK(std::abs(mover->getWorldPosition().x - beforeReplacement - Step) < 0.001f);
    Probe::stop = true; frame();
    const float stoppedX = mover->getWorldPosition().x;
    Probe::resume = true; frame();
    CHECK(std::abs(mover->getWorldPosition().x - stoppedX - Step) < 0.001f);
    for (int i = 0; i < 5; ++i) frame(4 * Step);
    CHECK(Probe::observed == Status::Reached && Near(mover->getWorldPosition(), {0.6f,0.65f,0}));
    runtime.Stop();
    CHECK(mover->getScriptNavigationSettings() == authored.isScriptNavigation);
    physics.clear();
    authored.isScriptNavigation = {3, 0.4f, 60, 10};
    mover->setInstanceSettings(authored);
    runtime.Start(registry, bindings(mover), {}, {}, world);
    float previous = mover->getWorldPosition().x;
    float peakStep = 0;
    unsigned brakingSteps = 0;
    for (int i = 0; i < 80 && (i == 0 || Probe::observed != Status::Reached); ++i) {
      frame();
      const float x = mover->getWorldPosition().x;
      const float step = x - previous;
      CHECK(step >= 0 && step <= 3 * Step + 0.001f && x <= 0.60001f);
      if (step > 0.00001f && step < peakStep - 0.001f) ++brakingSteps;
      peakStep = std::max(peakStep, step);
      previous = x;
    }
    CHECK(brakingSteps >= 4 && peakStep > 2.9f * Step);
    CHECK(Probe::observed == Status::Reached && Near(mover->getWorldPosition(), {0.6f,0.65f,0}));
    runtime.Stop();
    physics.clear();
    authored.isScriptNavigation = {3, 0.4f, 0, 0, 180};
    authored.isWorldRotation = {0,-179,0};
    mover->setInstanceSettings(authored);
    Probe::canTurn = true;
    runtime.Start(registry, bindings(mover), {}, {}, world);
    CHECK(physics.supportsScriptNavigationTurning(*mover));
    {
      frame();
      CHECK(Near(mover->getWorldPosition(), {3 * Step,0.65f,0}));
      CHECK(Near(mover->getRotation(), {0,178,0}));
      frame(4 * Step);
      CHECK(Near(mover->getRotation(), {0,166,0}));
      Probe::stop = true; frame();
      CHECK(Near(mover->getRotation(), {0,166,0}));
    }
    runtime.Stop();
    CHECK(Near(mover->getRotation(), {0,-179,0}));
    physics.clear();
    authored.isScriptNavigation.turnSpeed = 0;
    mover->setInstanceSettings(authored);
    Probe::rejected = false;
    if (shape == PhysicsCollider::sphere) {
      settings.BoundingSphereAdjustmentPhysX.x = 0.12f;
    } else if (shape == PhysicsCollider::capsule) {
      authored.isWorldRotation.x = 15;
      mover->setInstanceSettings(authored);
    }
    const bool upright = shape != PhysicsCollider::capsule;
    Probe::canTurn = upright;
    runtime.Start(registry, bindings(mover), {}, {}, world);
    CHECK(mover->scriptNavigationOwned && physics.supportsScriptNavigationTurning(*mover) == upright);
    frame();
    CHECK(Near(mover->getRotation(), upright ? glm::vec3(0,178,0) : authored.isWorldRotation));
    runtime.Stop();
    Probe::canTurn.reset();
    Probe::useAuthored = false;
    Probe::destination = {4,0,0};
  }
}

void VerifyNavigationTurnClearance() {
  PhysXWorld physics;
  physics.setLevelGeometry({{-10,0,-10},{-10,0,10},{10,0,-10}}, {0,1,2});
  auto mover = MakeBody("long box", PhysicsBodyType::kinematicBody, {0,0.65f,0}, 1);
  auto& shape = mover->getModel()->getModelSettings();
  shape.mManualAabbMinPhysX = {-0.1f,-0.2f,-1};
  shape.mManualAabbMaxPhysX = {0.1f,0.2f,1};
  auto wall = MakeBody("wall", PhysicsBodyType::staticBody, {0.32f,0.65f,0}, 2);
  auto& wallShape = wall->getModel()->getModelSettings();
  wallShape.mManualAabbMinPhysX = {-0.05f,-0.5f,-2};
  wallShape.mManualAabbMaxPhysX = {0.05f,0.5f,2};
  const std::vector<std::shared_ptr<AssimpInstance>> instances{mover, wall};
  physics.update(instances, 0, true, false);
  CHECK(physics.supportsScriptNavigationTurning(*mover));
  physics.setScriptNavigationOwnership(*mover, true);
  const glm::vec3 from{0,0.65f,0}, to{0,0.65f,0.02f};
  CHECK(physics.isScriptNavigationSegmentClear(*mover, from, to));
  CHECK(!physics.isScriptNavigationSegmentClear(*mover, from, to, true));
  CHECK(!physics.tryMoveScriptNavigation(*mover, to, 12));
  CHECK(mover->getWorldPosition() == from && mover->getRotation() == glm::vec3(0));
  wall->setWorldPosition({3,0.65f,0});
  physics.update(instances, 0, true, false);
  CHECK(physics.isScriptNavigationSegmentClear(*mover, from, to, true));
  // A rear wall lies outside the entire true turn but inside the old, uniformly
  // inflated hull (its rear extent was >1.10). Keep the earlier side-wall
  // rejection as a regression for the axis that really needs extra room.
  wallShape.mManualAabbMinPhysX = {-2,-0.5f,-0.02f};
  wallShape.mManualAabbMaxPhysX = {2,0.5f,0.02f};
  wall->setWorldPosition({0,0.65f,-1.05f});
  physics.update(instances, 0, true, false);
  CHECK(physics.tryMoveScriptNavigation(*mover, to, 12.0f));
  CHECK(mover->getWorldPosition() == to && mover->getRotation().y == 12);
  physics.setScriptNavigationOwnership(*mover, false);
}

class ClearanceProbe final : public ScriptBehaviour {
public:
  static inline bool tryGoal, goalClear, alternate, budget, autoReplan, sawBlock, stopOnBlock;
  static inline std::vector<glm::vec3> alternatePath;
  static inline bool periodic, pauseBlocked, resumePaused, cancelPeriodic;
  static inline unsigned blockedFrames;
  static inline bool lookahead, localDetours, proactive;
  static inline ScriptNavigationState observed;
  void OnStart(ScriptContext& ctx) override {
    auto nav = ctx.Navigation();
    CHECK(nav.SetNavigationEnabled(true));
    CHECK(!nav.FindPath(ctx.GetActorLocation(), {5,0,0}).empty());
    if (autoReplan) CHECK(nav.SetReplanOnBlock(true));
    if (localDetours) CHECK(nav.SetLocalDetours(true));
    if (proactive) CHECK(nav.SetProactiveDetours(true));
    if (lookahead) {
      CHECK(!nav.SetObstacleLookahead(0.1f) && !nav.SetObstacleLookahead(4.1f));
      CHECK(!nav.SetObstacleLookahead(std::numeric_limits<float>::quiet_NaN()));
      CHECK(nav.SetObstacleLookahead(2));
    }
    if (periodic) {
      CHECK(!nav.SetReplanInterval(0.1f) && !nav.SetReplanInterval(11.0f));
      CHECK(!nav.SetReplanInterval(std::numeric_limits<float>::quiet_NaN()));
      CHECK(nav.SetReplanInterval(0.5f));
    }
    CHECK(nav.SetClearDestination({1,0,0}));
    CHECK(nav.GetDestination() == glm::vec3(1,0,0));
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    auto nav = ctx.Navigation();
    observed = nav.GetState();
    if (observed == ScriptNavigationState::Blocked) {
      sawBlock = true;
      ++blockedFrames;
      if (std::exchange(cancelPeriodic, false)) CHECK(nav.SetReplanInterval(0));
      if (std::exchange(pauseBlocked, false)) CHECK(ctx.Time().PauseGame());
      if (stopOnBlock) CHECK(nav.Stop());
    }
    if (!std::exchange(tryGoal, false)) return;
    const auto oldGoal = nav.GetDestination();
    const auto oldPath = nav.GetCurrentPath();
    if (std::exchange(budget, false)) {
      for (int i = 0; i < 4; ++i) CHECK(nav.SetAlternateDestination({1,0,0}));
      CHECK(!nav.SetAlternateDestination({5,0,0}) && nav.GetDestination() == oldGoal);
      return;
    }
    if (alternate) {
      CHECK(nav.SetAlternateDestination({5,0,0}) == goalClear);
      if (goalClear) alternatePath = nav.GetCurrentPath();
    } else CHECK(nav.SetClearDestination({5,0,0}) == goalClear);
    if (!goalClear) CHECK(nav.GetDestination() == oldGoal && nav.GetCurrentPath() == oldPath);
  }
  void OnPausedUpdate(ScriptContext& ctx, float) override {
    if (std::exchange(resumePaused, false)) CHECK(ctx.Time().ResumeGame());
  }
};

void VerifyNavigationClearance() {
  using Face = navigation::GroundNavigation::Face;
  using Probe = ClearanceProbe;
  const glm::vec3 a(-10,0,-10), b(-10,0,10), c(10,0,-10), d(10,0,10);
  auto graph = std::make_shared<navigation::GroundNavigation>();
  CHECK(graph->Rebuild(std::array{Face{a,b,c}, Face{c,b,d}}, 30));
  PhysXWorld physics;
  physics.setLevelGeometry({a,b,c,d}, {0,1,2,2,1,3});
  auto mover = MakeBody("mover", PhysicsBodyType::kinematicBody, {0,0.65f,0}, 1, PhysicsCollider::sphere);
  mover->getModel()->getModelSettings().BoundingSphereAdjustmentPhysX = {0,0,0,0.35f};
  auto roof = MakeBody("roof", PhysicsBodyType::staticBody, {3,1.15f,0}, 2);
  auto& roofSettings = roof->getModel()->getModelSettings();
  roofSettings.mManualAabbMinPhysX = {-0.4f,-0.25f,-2};
  roofSettings.mManualAabbMaxPhysX = {0.4f,0.25f,2};
  auto blocker = MakeBody("blocker", PhysicsBodyType::kinematicBody, {4,0.65f,8}, 3);
  auto& blockerSettings = blocker->getModel()->getModelSettings();
  blockerSettings.mManualAabbMinPhysX = glm::vec3(-0.2f);
  blockerSettings.mManualAabbMaxPhysX = glm::vec3(0.2f);
  std::vector<std::shared_ptr<AssimpInstance>> instances{mover, roof, blocker};
  ScriptRegistry registry;
  CHECK(registry.Register<Probe>("Clearance", "Clearance"));
  ScriptWorld world;
  world.prepareInitialActors = [&] { physics.update(instances, 0, true, false); };
  world.navigationGraph = graph;
  world.findNavigationPath = [graph](auto start, auto end, float gap) { return graph->FindPath(start,end,gap); };
  ScriptRuntime runtime;
  const auto start = [&] {
    std::vector<ScriptBinding> bindings;
    for (const auto& instance : instances) {
      auto binding = BindScriptInstance(instance, nullptr, &physics);
      if (instance == mover) binding.settings.components = {{"Clearance", true, {}}};
      bindings.push_back(std::move(binding));
    }
    runtime.Start(registry, std::move(bindings), {}, {}, world);
  };
  const auto frame = [&] {
    const auto scaled = runtime.BeginFrame(4 * Step);
    runtime.FlushCommands(); runtime.TickFrame();
    physics.update(instances, scaled, true, false, [&](float step) { runtime.StepNavigation(step); });
  };
  start();
  Probe::tryGoal = true; Probe::goalClear = false; frame(); // Roof blocks the larger sphere.
  CHECK(mover->getWorldPosition().x < 0.21f);
  CHECK(!physics.isScriptNavigationSegmentClear(*mover, {3,0.99f,0}, {3,0.99f,0}));
  CHECK(!physics.isScriptNavigationSegmentClear(*mover, {0,0.65f,0}, {257,0.65f,0}));
  runtime.Stop(); physics.clear();
  mover->getModel()->getModelSettings().BoundingSphereAdjustmentPhysX.w = 0.15f;
  start();
  Probe::tryGoal = Probe::goalClear = true; frame(); // Same route fits the smaller sphere.
  CHECK(physics.applyScriptBodyCommand(*blocker, {.op=detail::BodyOp::Teleport, .vector={4,0.65f,0}}));
  for (int i = 0; i < 30; ++i) frame();
  CHECK(Probe::observed == ScriptNavigationState::Blocked && mover->getWorldPosition().x > 3.4f && mover->getWorldPosition().x < 3.66f);
  runtime.Stop(); physics.clear();

  // Use two triangulated rows around the roof footprint. The original two-face
  // snapshot has no usable detour; the new snapshot offers both flank routes.
  blocker->setWorldPosition({4,0.65f,8});
  mover->getModel()->getModelSettings().BoundingSphereAdjustmentPhysX.w = 0.35f;
  start();
  Probe::alternate = Probe::tryGoal = true; Probe::goalClear = false; frame();
  runtime.Stop(); physics.clear();
  std::vector<Face> grid;
  for (int z = -4; z < 4; z += 2) for (int x = -2; x < 8; x += 2) {
    const glm::vec3 p(x,0,z), q(x,0,z+2), r(x+2,0,z), s(x+2,0,z+2);
    grid.push_back({p,q,r}); grid.push_back({r,q,s});
  }
  auto detour = std::make_shared<navigation::GroundNavigation>();
  CHECK(detour->Rebuild(grid, 30));
  world.navigationGraph = detour;
  world.findNavigationPath = [detour](auto start, auto end, float gap) { return detour->FindPath(start,end,gap); };
  start();
  Probe::tryGoal = Probe::budget = true; frame();
  Probe::tryGoal = Probe::goalClear = true; frame();
  CHECK(std::ranges::any_of(Probe::alternatePath, [](auto point) { return std::abs(point.z) >= 2.5f; }));
  for (int i = 0; i < 100 && Probe::observed != ScriptNavigationState::Reached; ++i) frame();
  CHECK(Probe::observed == ScriptNavigationState::Reached && Near(mover->getWorldPosition(), {5,0.65f,0}, 0.06f));
  runtime.Stop();
  Probe::alternate = false;

  // Accept a clear route, insert an obstacle, then observe a frame-boundary replan.
  // Use the direct point path on the same flat surface; its detailed graph
  // provides detours. A point path from the grid could already miss the blocker.
  world.findNavigationPath = [graph](auto start, auto end, float gap) { return graph->FindPath(start,end,gap); };
  mover->getModel()->getModelSettings().BoundingSphereAdjustmentPhysX.w = 0.15f;
  for (const bool stopOnBlock : {false, true}) {
    physics.clear();
    blocker->setWorldPosition({4,0.65f,8});
    Probe::autoReplan = true;
    Probe::sawBlock = false;
    Probe::stopOnBlock = stopOnBlock;
    start();
    Probe::tryGoal = Probe::goalClear = true; frame();
    CHECK(physics.applyScriptBodyCommand(*blocker, {.op=detail::BodyOp::Teleport, .vector={4,0.65f,0}}));
    for (int i = 0; i < 100; ++i) frame();
    CHECK(Probe::sawBlock);
    if (stopOnBlock) CHECK(Probe::observed == ScriptNavigationState::Stopped && mover->getWorldPosition().x < 4);
    else CHECK(Probe::observed == ScriptNavigationState::Reached && Near(mover->getWorldPosition(), {5,0.65f,0}, 0.06f));
    runtime.Stop();
  }
  Probe::autoReplan = Probe::stopOnBlock = false;

  // No route around the wall on this coarse graph. Wait through failed retries,
  // then remove it while paused and verify the deadline uses scaled game time.
  world.navigationGraph = graph;
  for (const bool cancel : {false, true}) {
    physics.clear();
    blocker->setWorldPosition({4,0.65f,8});
    Probe::periodic = true;
    Probe::blockedFrames = 0;
    start();
    Probe::tryGoal = Probe::goalClear = true; frame();
    CHECK(physics.applyScriptBodyCommand(*blocker, {.op=detail::BodyOp::Teleport, .vector={4,0.65f,0}}));
    for (int i = 0; i < 60 && !Probe::blockedFrames; ++i) frame();
    CHECK(Probe::observed == ScriptNavigationState::Blocked);
    // Seven 4-substep frames are less than the first 0.5s interval.
    const auto atBlock = mover->getWorldPosition();
    for (int i = 0; i < 5; ++i) frame();
    Probe::pauseBlocked = true; frame(); frame();
    CHECK(runtime.IsPaused() && mover->getWorldPosition() == atBlock);
    for (int i = 0; i < 15; ++i) frame();
    CHECK(mover->getWorldPosition() == atBlock);
    Probe::resumePaused = true; frame();
    for (int i = 0; i < 20; ++i) frame();
    CHECK(Probe::observed == ScriptNavigationState::Blocked && mover->getWorldPosition() == atBlock);
    if (cancel) { Probe::cancelPeriodic = true; frame(); }
    CHECK(physics.applyScriptBodyCommand(*blocker, {.op=detail::BodyOp::Teleport, .vector={4,0.65f,8}}));
    for (int i = 0; i < 25; ++i) frame();
    if (cancel) CHECK(Probe::observed == ScriptNavigationState::Blocked && mover->getWorldPosition() == atBlock);
    else CHECK(Probe::observed == ScriptNavigationState::Reached && Near(mover->getWorldPosition(), {5,0.65f,0}, 0.06f));
    runtime.Stop();
  }
  Probe::periodic = false;

  // An unsuccessful proactive search must preserve the brake and prior path.
  for (const bool proactive : {false, true}) {
    physics.clear();
    blocker->setWorldPosition({4,0.65f,8});
    Probe::lookahead = true;
    Probe::proactive = proactive;
    start();
    Probe::tryGoal = Probe::goalClear = true; frame();
    CHECK(physics.applyScriptBodyCommand(*blocker, {.op=detail::BodyOp::Teleport, .vector={4,0.65f,0}}));
    unsigned slowed = 0;
    for (int i = 0; i < 80; ++i) {
      const float before = mover->getWorldPosition().x;
      frame();
      const float after = mover->getWorldPosition().x;
      if (after > 3 && after - before > 0.001f && after - before < 0.18f) ++slowed;
    }
    CHECK(slowed >= 2 && Probe::observed == ScriptNavigationState::Blocked);
    CHECK(std::abs(mover->getWorldPosition().x - 3.625f) < 0.002f);
    runtime.Stop();
  }
  Probe::lookahead = Probe::proactive = false;

  // One triangle has no portals, but its surface extends around both ends of the roof.
  physics.clear();
  const glm::vec3 wideB(-10,0,20), wideC(20,0,-10);
  physics.setLevelGeometry({a,wideB,wideC}, {0,1,2});
  auto singleFace = std::make_shared<navigation::GroundNavigation>();
  CHECK(singleFace->Rebuild(std::array<Face, 1>{Face{a,wideB,wideC}}, 30));
  world.navigationGraph = singleFace;
  world.findNavigationPath = [singleFace](auto from, auto to, float gap) { return singleFace->FindPath(from,to,gap); };
  mover->getModel()->getModelSettings().BoundingSphereAdjustmentPhysX.w = 0.35f;
  blocker->setWorldPosition({4,0.65f,8});
  Probe::alternate = true;
  for (const bool enabled : {false, true}) {
    Probe::localDetours = enabled;
    start();
    Probe::tryGoal = true; Probe::goalClear = enabled; frame();
    if (enabled) {
      CHECK(Probe::alternatePath.size() == 4 && std::abs(Probe::alternatePath[1].z) == 4);
      for (int i = 0; i < 100; ++i) frame();
      CHECK(Probe::observed == ScriptNavigationState::Reached && Near(mover->getWorldPosition(), {5,0.65f,0}, 0.06f));
    }
    runtime.Stop(); physics.clear();
  }
  Probe::alternate = Probe::localDetours = false;

  // With the options combined, a newly inserted obstacle triggers a detour
  // before the follower ever enters Blocked.
  mover->getModel()->getModelSettings().BoundingSphereAdjustmentPhysX.w = 0.15f;
  blocker->setWorldPosition({4,0.65f,8});
  Probe::lookahead = Probe::proactive = Probe::localDetours = true;
  Probe::sawBlock = false;
  start();
  Probe::tryGoal = Probe::goalClear = true; frame();
  CHECK(physics.applyScriptBodyCommand(*blocker, {.op=detail::BodyOp::Teleport, .vector={4,0.65f,0}}));
  float lateral = 0;
  for (int i = 0; i < 80; ++i) {
    frame();
    lateral = std::max(lateral, std::abs(mover->getWorldPosition().z));
  }
  CHECK(!Probe::sawBlock && lateral > 0.35f && Probe::observed == ScriptNavigationState::Reached);
  CHECK(Near(mover->getWorldPosition(), {5,0.65f,0}, 0.06f));
  runtime.Stop(); physics.clear();
  Probe::lookahead = Probe::proactive = Probe::localDetours = false;
  mover->getModel()->getModelSettings().BoundingSphereAdjustmentPhysX.w = 0.35f;
  blocker->setWorldPosition({4,0.65f,8});

  // Check a local detour across a real cooked, flat strip with multiple seams.
  const std::vector<glm::vec3> vertices{{-1,0,-5},{-1,0,5},{2,0,-5},{2,0,5},{6,0,-5},{6,0,5}};
  const std::vector<std::uint32_t> indices{0,1,2,2,1,3,2,3,4,4,3,5};
  std::vector<Face> strip;
  for (std::size_t i = 0; i < indices.size(); i += 3)
    strip.push_back({vertices[indices[i]], vertices[indices[i+1]], vertices[indices[i+2]]});
  navigation::GroundNavigation planar;
  CHECK(planar.Rebuild(strip, 30));
  physics.setLevelGeometry(vertices, indices);
  physics.update(instances, 0, true, false);
  physics.setScriptNavigationOwnership(*mover, true);
  const auto sweep = [&](glm::vec3 from, glm::vec3 to, double offset) -> std::optional<bool> {
    from.y += static_cast<float>(offset);
    to.y += static_cast<float>(offset);
    return physics.isScriptNavigationSegmentClear(*mover, from, to);
  };
  CHECK(!*sweep({0,0,0},{5,0,0},0.65));
  const auto stripPath = planar.FindLocalDetour({0,0.65f,0}, {5,0,0}, 1, sweep);
  CHECK(stripPath.size() > 5 && std::abs(stripPath[1].z) > 0);
  physics.setScriptNavigationOwnership(*mover, false);
}

class DynamicProbe final : public ScriptBehaviour {
  unsigned tick = 0;
public:
  void OnStart(ScriptContext& ctx) override {
    auto body = ctx.Physics();
    CHECK(body.GetBodyState() && !body.IsKinematic() && body.IsGravityEnabled());
    CHECK(body.GetMass() == 1.0f && body.SetMass(2.0f) && body.GetMass() == 2.0f);
    CHECK(body.SetLinearDamping(0) && body.GetLinearDamping() == 0.0f);
    CHECK(body.SetAngularDamping(0.25f) && body.GetAngularDamping() == 0.25f);
    CHECK(!body.SetMass(0) && !body.SetLinearDamping(-1) && !body.SetAngularDamping(INFINITY));
    CHECK(!ctx.Transform().SetPosition({1, 0, 0}) && !body.MoveKinematic({1, 2, 3}));
    CHECK(!body.Teleport({NAN, 1, 2}));
    CHECK(body.SetGravityEnabled(false) && !body.IsGravityEnabled());
    CHECK(body.AddImpulse({4, 0, 0}) && body.SetAngularVelocity({0, 3, 0}));
    CHECK(body.GetAngularVelocity() && Near(*body.GetAngularVelocity(), {0, 3, 0}));
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    auto body = ctx.Physics();
    switch (++tick) {
      case 1: {
        CHECK(!body.IsGravityEnabled() && body.GetVelocity() && Near(*body.GetVelocity(), {2, 0, 0}));
        CHECK(std::abs(ctx.GetActorRotation().y) > 0.5f);
        CHECK(body.Teleport({1, 3, 1}, {0, 40, 0}, true));
        CHECK(Near(ctx.GetActorLocation(), {1, 3, 1}) && Near(*body.GetVelocity(), {2, 0, 0}));
        CHECK(body.AddTorque({0, 20, 0}));
        break;
      }
      case 2:
        CHECK(body.GetAngularVelocity()->y > 3.0f);
        CHECK(body.AddForce({100, 0, 0}));
        CHECK(body.Teleport({0, 0.58f, 0}));
        CHECK(Near(*body.GetVelocity(), {}) && Near(*body.GetAngularVelocity(), {}));
        CHECK(body.IsGrounded() && !body.IsGrounded(90));
        CHECK(body.Sleep() && body.IsSleeping());
        break;
      case 3:
        CHECK(body.IsSleeping() && Near(ctx.GetActorLocation(), {0, 0.58f, 0}));
        CHECK(body.WakeUp() && !body.IsSleeping());
        CHECK(body.Teleport({0, 3, 0}) && !body.IsGrounded());
        CHECK(body.SetGravityEnabled(true) && body.IsGravityEnabled());
        break;
      case 4:
        CHECK(body.GetVelocity()->y < -0.1f); // Per-body true overrides scene false.
        break;
    }
  }
};

class PlatformProbe final : public ScriptBehaviour {
  GameObjectId child;
  bool tested = false;
public:
  void OnStart(ScriptContext& ctx) override {
    CHECK(ctx.Physics().IsKinematic() && !ctx.Physics().GetMass());
    CHECK(!ctx.Physics().AddImpulse({1, 0, 0}) && !ctx.Physics().Sleep());
    child = ctx.FindGameObject("child");
    CHECK(ctx.GameObject().SetParent(child, ctx.Self()));
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    if (std::exchange(tested, true)) return;
    CHECK(ctx.GameObject().GetParent(child) == ctx.Self());
    CHECK(ctx.Physics().MoveKinematic({10, 4, 0}, {0, 90, 0}));
    CHECK(Near(ctx.GetActorLocation(), {10, 4, 0}));
    CHECK(Near(*ctx.GameObject().GetLocation(child), {11, 4, 0}));
  }
};

class RejectedProbe final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    auto body = ctx.Physics();
    if (body.GetBodyState()) { // Legacy upright capsule.
      CHECK(!body.IsKinematic());
      CHECK(!body.AddTorque({1, 0, 0}) && !body.SetAngularVelocity({1, 0, 0}));
      CHECK(body.Teleport({40, 5, 0}, {30, 45, 50}));
      CHECK(Near(ctx.GetActorRotation(), {30, 45, 50}));
    } else {
      CHECK(!body.Teleport({1, 2, 3}) && !body.AddImpulse({1, 2, 3}) && !body.MoveKinematic({1, 2, 3}));
    }
  }
};

class VisibilityProbe final : public ScriptBehaviour {
  std::optional<RenderingApi> borrowed;
public:
  void OnStart(ScriptContext& ctx) override {
    const auto api = ctx.Rendering();
    const auto other = ctx.FindGameObject("same model");
    CHECK(!api.IsVisible({}) && !api.SetVisible({}, false));
    CHECK(api.IsVisible(ctx.Self()) && api.IsVisible(other));
    CHECK(api.SetVisible(ctx.Self(), false) && !api.IsVisible(ctx.Self()));
    CHECK(api.IsVisible(other) && ctx.GameObject().IsActive(ctx.Self()));
    CHECK(api.GetMaterialColor(other) == glm::vec3(1));
    CHECK(api.SetMaterialColor(other, {0, 0.5f, 1}));
    CHECK(!api.SetMaterialColor(other, {0, -0.5f, 1}) && !api.SetMaterialColor(other, {0, 0.5f, 2}));
    CHECK(!api.SetMaterialColor(other, {NAN, 1, 1}) && !api.SetMaterialColor(other, {1, INFINITY, 1}));
    CHECK(api.GetMaterialColor(other) == glm::vec3(0, 0.5f, 1));
    CHECK(!api.SetMaterialColor({}, glm::vec3(0)) && !api.GetMaterialColor({}));
    CHECK(ctx.Physics().GetBodyState() && ctx.Physics().SetGravityEnabled(false));
    borrowed = api;
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    CHECK(!borrowed->SetVisible(ctx.Self(), true));
    CHECK(!borrowed->GetMaterialColor(ctx.Self()) && !borrowed->SetMaterialColor(ctx.Self(), glm::vec3(0)));
    const auto api = ctx.Rendering();
    const auto other = ctx.FindGameObject("same model");
    CHECK(!api.IsVisible(ctx.Self()) && api.IsVisible(other));
    CHECK(ctx.Physics().GetBodyState() && ctx.Physics().IsCollisionEnabled());
    CHECK(api.SetVisible(other, false));
    CHECK(ctx.GameObject().Destroy(other) && !api.SetVisible(other, true) && !api.IsVisible(other));
    CHECK(!api.SetMaterialColor(other, glm::vec3(1)) && !api.GetMaterialColor(other));
    CHECK(api.SetMaterialColor(ctx.Self(), glm::vec3(0.75f)));
    CHECK(api.SetVisible(ctx.Self(), true) && api.IsVisible(ctx.Self()));
    CHECK(api.SetVisible(ctx.Self(), false));
  }
};

void VerifyModelVisibility() {
  PhysXWorld physics;
  auto owner = MakeBody("visible", PhysicsBodyType::dynamicBody, {0, 3, 0}, 1);
  auto other = std::make_shared<AssimpInstance>(owner->getModel(), glm::vec3(5, 3, 0));
  other->setInstanceIndexPosition(2);
  std::vector<std::shared_ptr<AssimpInstance>> instances{owner, other};
  ScriptRegistry registry;
  CHECK(registry.Register<VisibilityProbe>("Visibility", "Visibility"));
  auto first = BindScriptInstance(owner, nullptr, &physics, "owner");
  first.settings.components.push_back({"Visibility", true, {}});
  std::vector<ScriptBinding> bindings;
  bindings.push_back(std::move(first));
  bindings.push_back(BindScriptInstance(other, nullptr, &physics, "same model"));
  ScriptWorld world;
  world.prepareInitialActors = [&] { physics.update(instances, 0, true, true); };
  world.hide = [](const void*, bool) {};
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(bindings), {}, {}, std::move(world));
  CHECK(!owner->scriptModelVisible && other->scriptModelVisible);
  CHECK(owner->scriptMaterialColor == glm::vec3(1) && other->scriptMaterialColor == glm::vec3(0, 0.5f, 1));
  physics.update(instances, Step, true, true);
  const auto hit = physics.raycastGameplayLayers({0, 8, 0}, {0, -1, 0}, 8, LayerBit(0), nullptr);
  CHECK(hit && hit->instance == owner);
  runtime.Tick(Step);
  runtime.FlushCommands();
  CHECK(!owner->scriptModelVisible && other->scriptModelVisible);
  runtime.Stop();
  CHECK(owner->scriptModelVisible);
  CHECK(owner->scriptMaterialColor == glm::vec3(1) && other->scriptMaterialColor == glm::vec3(1));
}

void VerifyRigidBodies() {
  PhysXWorld physics;
  physics.setLevelGeometry({{-50,0,-50}, {-50,0,50}, {50,0,-50}, {50,0,50}}, {0,1,2,2,1,3});
  auto dynamic = MakeBody("dynamic", PhysicsBodyType::dynamicBody, {0, 3, 0}, 1);
  auto platform = MakeBody("platform", PhysicsBodyType::kinematicBody, {6, 4, 0}, 2);
  auto child = MakeBody("child", PhysicsBodyType::none, {6, 4, 1}, 3);
  auto trigger = MakeBody("trigger", PhysicsBodyType::none, {30, 5, 0}, 4, PhysicsCollider::box, PhysicsShapeRole::trigger);
  auto capsule = MakeBody("capsule", PhysicsBodyType::dynamicBody, {41, 5, 0}, 5, PhysicsCollider::capsule);
  std::vector<std::shared_ptr<AssimpInstance>> instances{dynamic, platform, child, trigger, capsule};
  ScriptRegistry registry;
  CHECK(registry.Register<DynamicProbe>("DynamicProbe", "Dynamic"));
  CHECK(registry.Register<PlatformProbe>("PlatformProbe", "Platform"));
  CHECK(registry.Register<RejectedProbe>("RejectedProbe", "Rejected"));
  auto bind = [&](const auto& instance, const char* script) {
    auto binding = BindScriptInstance(instance, nullptr, &physics);
    if (script) binding.settings.components.push_back({script, true, {}});
    return binding;
  };
  std::vector<ScriptBinding> actors;
  actors.push_back(bind(dynamic, "DynamicProbe"));
  actors.push_back(bind(platform, "PlatformProbe"));
  actors.push_back(bind(child, nullptr));
  actors.push_back(bind(trigger, "RejectedProbe"));
  actors.push_back(bind(capsule, "RejectedProbe"));
  ScriptWorld world;
  world.prepareInitialActors = [&] { physics.update(instances, 0, true, true); };
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(actors), {}, {}, std::move(world));
  runtime.FlushCommands();
  physics.update(instances, Step, true, true);
  runtime.Tick(Step);
  const auto before = physics.raycastGameplayLayers({10, 7, 0}, {0, -1, 0}, 4, LayerBit(0), nullptr);
  CHECK(!before || before->instance != platform); // Target is not a teleport.
  physics.update(instances, Step, true, true);
  const auto moved = physics.raycastGameplayLayers({10, 7, 0}, {0, -1, 0}, 4, LayerBit(0), nullptr);
  CHECK(moved && moved->instance == platform);
  runtime.Tick(Step);
  physics.update(instances, Step, true, true);
  runtime.Tick(Step);
  physics.update(instances, Step, true, false);
  runtime.Tick(Step);
  CHECK(dynamic->getModel()->getModelSettings().massPhysX == 1.0f);
  runtime.Stop();
  physics.clear(true);
  CHECK(Near(platform->getWorldPosition(), {6, 4, 0}) && Near(child->getWorldPosition(), {6, 4, 1}));
  CHECK(Near(dynamic->getWorldPosition(), {0, 3, 0}) && Near(dynamic->getRotation(), {}));
  CHECK(!child->scriptParented && !dynamic->scriptPhysicsRotation && !platform->scriptKinematicPose);
  CHECK(!physics.getScriptBodyState(*dynamic));
}
class QueryProbe final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    const auto body = ctx.Physics();
    const auto origin = ctx.GetActorLocation();
    const glm::vec3 right{1, 0, 0};
    const auto pending = ctx.FindGameObject("pending");
    const auto trigger = ctx.FindGameObject("trigger");
    const auto target = ctx.FindGameObject("target");
    const auto sphere = ctx.FindGameObject("query-only");
    auto roundHit = body.Raycast({8, 8, 0}, {0, -1, 0}, 6, {.tag="Round"});
    CHECK(roundHit && roundHit->object == sphere && std::abs(roundHit->distance - 3.5f) < 0.001f);
    CHECK(body.OverlapSphere({8, 4.65f, 0}, 0.1f, {.tag="Round"}).empty());
    CHECK(ctx.Destroy(pending));
    CHECK(body.Raycast(origin, right, 100, ScriptPhysicsFilter{})->object == target);
    CHECK(body.Raycast(origin, right, 100, {.includeTriggers=true})->object == trigger);
    CHECK(body.Raycast(origin, right, 100, {.layers=LayerBit(5), .tag="Target"})->object == target);
    CHECK(!body.Raycast(origin, right, 100, {.layers=LayerBit(2), .tag="Target"}));
    CHECK(body.Raycast(origin, right, 100, {.includeStatic=false, .includeTriggers=true})->trigger);
    CHECK(!body.Raycast(origin, right, 100, {.includeStatic=false}));
    CHECK(body.Raycast(origin, right, 100, {.includeSelf=true})->object == ctx.Self());
    auto level = body.Raycast(origin, {0, -2, 0}, 10, {.layers=0, .includeLevel=true});
    CHECK(level && level->level && !level->object && level->position && level->normal);
    CHECK(!body.Raycast(origin, {0,-1,0}, 10, {.includeStatic=false, .includeLevel=true}));
    CHECK(!body.Raycast(origin, {}, 10, ScriptPhysicsFilter{}));
    CHECK(!body.Raycast(origin, right, -1, ScriptPhysicsFilter{}));

    const auto all = body.RaycastAll(origin, right, 100, {}, 100);
    CHECK(all.size() == 42 && all.front().object == target);
    CHECK(body.RaycastAll(origin, right, 100, {}, 1).front().object == target);
    CHECK(std::ranges::is_sorted(all, {}, &ScriptPhysicsHit::distance));
    for (std::size_t n = 1; n < all.size(); ++n) CHECK(all[n].distance > all[n - 1].distance);
    CHECK(body.RaycastAll(origin, right, 100, {}, 129).empty());

    const ScriptPhysicsFilter tagged{.tag="Target"};
    CHECK(body.SphereCast(origin, 0.25f, right, 10, tagged)->object == target);
    CHECK(body.CapsuleCast(origin, 0.25f, 0.8f, {}, right, 10, tagged)->object == target);
    CHECK(body.BoxCast(origin, {0.4f, 0.5f, 0.4f}, {0,45,0}, right, 10, tagged)->object == target);
    CHECK(body.SphereCast(origin, 0.25f, {0,-1,0}, 10, {.includeLevel=true})->level);
    CHECK(!body.SphereCast(origin, -1, right, 10, tagged));
    CHECK(!body.CapsuleCast(origin, 0.5f, -1, {}, right, 10, tagged));
    CHECK(!body.BoxCast(origin, {1, 0, 1}, {}, right, 10, tagged));
    const glm::vec3 targetCenter{6, 4, 0};
    auto overlap = body.OverlapSphere(targetCenter, 0.25f, tagged);
    CHECK(overlap.size() == 1 && overlap.front().object == target && overlap.front().initialOverlap && !overlap.front().position);
    CHECK(body.OverlapCapsule(targetCenter, 0.15f, 1, {0,0,90}, tagged).size() == 1);
    CHECK(body.OverlapBox(targetCenter, {0.4f,0.4f,0.4f}, {}, tagged).size() == 1);
    CHECK(body.OverlapBox(origin, {100, 1, 1}, {}, {}, 100).size() == 42);
    CHECK(body.OverlapSphere({4,4,0}, 0.2f).empty());
    overlap = body.OverlapSphere({4,4,0}, 0.2f, {.includeTriggers=true});
    CHECK(overlap.size() == 1 && overlap.front().trigger && overlap.front().object == trigger);
  }
};

void VerifyQueries() {
  PhysXWorld physics;
  physics.setLevelGeometry({{-50,0,-50}, {-50,0,50}, {50,0,-50}, {50,0,50}}, {0,1,2,2,1,3});
  std::vector<std::shared_ptr<AssimpInstance>> instances;
  std::vector<ScriptBinding> bindings;
  const auto add = [&](const char* name, PhysicsBodyType type, glm::vec3 position, GameplayObjectSettings gameplay,
                       PhysicsShapeRole role = PhysicsShapeRole::simulation) {
    auto instance = MakeBody(name, type, position, static_cast<int>(instances.size() + 1), PhysicsCollider::box, role);
    if (!gameplay.active) instance->scriptInactive = true;
    auto binding = BindScriptInstance(instance, nullptr, &physics);
    binding.gameplay = std::move(gameplay);
    instances.push_back(std::move(instance));
    bindings.push_back(std::move(binding));
  };
  add("self", PhysicsBodyType::staticBody, {0,4,0}, {});
  bindings.front().settings.components.push_back({"QueryProbe", true, {}});
  add("pending", PhysicsBodyType::staticBody, {2,4,0}, {"Pending", 2});
  add("trigger", PhysicsBodyType::none, {4,4,0}, {"Trigger", 3}, PhysicsShapeRole::trigger);
  add("inactive", PhysicsBodyType::staticBody, {5,4,0}, {"Inactive", 0, false});
  add("target", PhysicsBodyType::staticBody, {6,4,0}, {"Target", 5});
  add("query-only", PhysicsBodyType::none, {8,4,0}, {"Round"}, PhysicsShapeRole::sceneQuery);
  instances.back()->getModel()->getModelSettings().isPhysX.collider = PhysicsCollider::sphere;
  // More than the 32-touch callback batch size. PhysX traversal is not sorted.
  for (int n = 39; n >= 0; --n) add("far", PhysicsBodyType::staticBody, {10.0f + n * 2.0f,4,0}, {});
  ScriptRegistry registry;
  CHECK(registry.Register<QueryProbe>("QueryProbe", "Query"));
  ScriptWorld world;
  world.prepareInitialActors = [&] { physics.update(instances, 0, true, true); };
  world.physicsQuery = [&](const auto& query, const auto& filter, const auto& resolve) { return physics.queryGameplay(query, filter, resolve); };
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(bindings), {}, {}, std::move(world));
  // Trigger's new query role must not change either legacy raycast selection path.
  const auto legacy = physics.raycastSceneShapes({3,4,0}, {1,0,0}, 10, nullptr);
  CHECK(legacy && legacy->instance == instances[5]);
  const auto layered = physics.raycastGameplayLayers({3,4,0}, {1,0,0}, 10, LayerBit(3), nullptr);
  CHECK(!layered);
  runtime.Stop();
}
struct ObservedContact {
  GameObjectId self;
  ScriptContactPhase phase;
  std::optional<ScriptCollision> collision;
  std::optional<ScriptTrigger> trigger;
};
std::vector<ObservedContact> observed;
int legacyCalls = 0;

class ContactProbe final : public ScriptBehaviour {
  void Record(ScriptContext& ctx, ScriptContactPhase phase, const ScriptCollision& result) {
    CHECK(!result.other || ctx.Exists(result.other));
    observed.push_back({ctx.Self(), phase, result, {}});
  }
  void Record(ScriptContext& ctx, ScriptContactPhase phase, const ScriptTrigger& result) {
    CHECK(!result.other || ctx.Exists(result.other));
    observed.push_back({ctx.Self(), phase, {}, result});
  }
  void OnCollisionEnter(ScriptContext& c, const ScriptCollision& e) override { Record(c, ScriptContactPhase::Enter, e); }
  void OnCollisionStay(ScriptContext& c, const ScriptCollision& e) override { Record(c, ScriptContactPhase::Stay, e); }
  void OnCollisionExit(ScriptContext& c, const ScriptCollision& e) override { Record(c, ScriptContactPhase::Exit, e); }
  void OnTriggerEnter(ScriptContext& c, const ScriptTrigger& e) override { Record(c, ScriptContactPhase::Enter, e); }
  void OnTriggerStay(ScriptContext& c, const ScriptTrigger& e) override { Record(c, ScriptContactPhase::Stay, e); }
  void OnTriggerExit(ScriptContext& c, const ScriptTrigger& e) override { Record(c, ScriptContactPhase::Exit, e); }
};
class LegacyProbe final : public ScriptBehaviour {
  void OnContact(ScriptContext&, const ScriptContact&) override { ++legacyCalls; }
};
class DestroyOnTrigger final : public ScriptBehaviour {
  void OnTriggerEnter(ScriptContext& ctx, const ScriptTrigger& event) override {
    CHECK(event.selfIsTrigger && event.other);
    CHECK(ctx.Destroy(event.other));
  }
};

class LayerChangeProbe final : public ScriptBehaviour {
public:
  static inline std::optional<unsigned> nextLayer;
  void OnUpdate(ScriptContext& ctx, float) override {
    if (!nextLayer) return;
    CHECK(ctx.GameObject().SetLayer(ctx.Self(), *nextLayer));
    nextLayer.reset();
  }
};

void VerifyLayerCollisions() {
  using Phase = ScriptContactPhase;
  PhysXWorld physics;
  LayerCollisionMatrix matrix;
  CHECK(matrix.SetAllowed(31, 4, false) && matrix.SetAllowed(31, 31, false));
  physics.setLayerCollisions(matrix);
  physics.setLevelGeometry({{-50,0,-50}, {-50,0,50}, {50,0,-50}, {50,0,50}}, {0,1,2,2,1,3});
  const auto make = [&](const char* name, PhysicsBodyType type, glm::vec3 pos, int index, unsigned layer,
                        PhysicsShapeRole role = PhysicsShapeRole::simulation) {
    auto body = MakeBody(name, type, pos, index, PhysicsCollider::box, role);
    auto settings = body->getInstanceSettings();
    settings.isGameplay.layer = layer;
    body->setInstanceSettings(settings);
    return body;
  };
  auto upper = make("upper", PhysicsBodyType::staticBody, {0,1.45f,0}, 1, 4);
  auto dynamic = make("dynamic", PhysicsBodyType::dynamicBody, {0,0.49f,0}, 2, 31);
  auto trigger = make("trigger", PhysicsBodyType::none, {5,2,0}, 3, 4, PhysicsShapeRole::trigger);
  auto visitor = make("visitor", PhysicsBodyType::staticBody, {5,2,0}, 4, 31);
  auto diagonal = make("diagonal", PhysicsBodyType::none, {5,2,0}, 5, 31, PhysicsShapeRole::trigger);
  const std::vector<std::shared_ptr<AssimpInstance>> instances{upper, dynamic, trigger, visitor, diagonal};
  ScriptRegistry registry;
  CHECK(registry.Register<ContactProbe>("ContactProbe", "Contact"));
  CHECK(registry.Register<LayerChangeProbe>("LayerChangeProbe", "Layer Change"));
  std::vector<ScriptBinding> bindings;
  for (const auto& instance : instances) {
    auto binding = BindScriptInstance(instance, nullptr, &physics);
    binding.settings.components.push_back({"ContactProbe", true, {}});
    if (instance == visitor) binding.settings.components.push_back({"LayerChangeProbe", true, {}});
    bindings.push_back(std::move(binding));
  }
  ScriptWorld world;
  world.prepareInitialActors = [&] { physics.update(instances, 0, true, true); };
  ScriptRuntime runtime;
  observed.clear();
  runtime.Start(registry, std::move(bindings), {}, {}, std::move(world));
  const auto visitorId = runtime.FindOwner(visitor.get()), triggerId = runtime.FindOwner(trigger.get());
  const auto countTrigger = [&](Phase phase) {
    return std::ranges::count_if(observed, [&](const auto& event) {
      return event.self == triggerId && event.phase == phase && event.trigger && event.trigger->other == visitorId;
    });
  };
  const auto step = [&] {
    observed.clear();
    physics.update(instances, Step, true, true);
    DispatchScriptPhysicsContacts(physics, runtime);
  };
  step();
  CHECK(!physics.getInstanceContacts().contains({1,2}) && physics.getTriggerOverlaps().empty());
  CHECK(physics.hasLevelContact(dynamic.get()));
  const auto ray = [&] (unsigned layer) { return physics.raycastGameplayLayers({5,5,0}, {0,-1,0}, 10, LayerBit(layer), nullptr); };
  CHECK(ray(31) && ray(31)->instance == visitor && !ray(0));

  const auto changeLayer = [&](unsigned layer) {
    LayerChangeProbe::nextLayer = layer;
    runtime.Tick(Step);
    runtime.FlushCommands();
    CHECK(visitor->getGameplayLayer() == layer);
    step();
  };
  changeLayer(0); // Restore an initially suppressed pair while the shapes are still overlapping.
  CHECK(countTrigger(Phase::Enter) == 1 && physics.getTriggerOverlaps().contains({3,4}));
  CHECK(ray(0) && ray(0)->instance == visitor && !ray(31));
  step();
  CHECK(countTrigger(Phase::Stay) == 1);
  changeLayer(31);
  CHECK(countTrigger(Phase::Exit) == 1 && physics.getTriggerOverlaps().empty());
  step();
  CHECK(countTrigger(Phase::Exit) == 0 && countTrigger(Phase::Stay) == 0);
  changeLayer(0);
  CHECK(countTrigger(Phase::Enter) == 1);
  runtime.Stop();

  // Scene replacement keeps the session policy; explicitly resetting it
  // (as on leaving Play) gives View the old all-enabled behavior.
  physics.clear(true);
  physics.update(instances, Step, true, true);
  CHECK(physics.getTriggerOverlaps().empty());
  physics.clear(true);
  physics.setLayerCollisions({});
  physics.update(instances, Step, true, true);
  CHECK(physics.getInstanceContacts().contains({1,2}));
  CHECK(physics.getTriggerOverlaps().contains({3,4}) && physics.getTriggerOverlaps().contains({5,4}));
}

void VerifyContacts() {
  PhysXWorld physics;
  physics.setLevelGeometry({{-50,0,-50}, {-50,0,50}, {50,0,-50}, {50,0,50}}, {0,1,2,2,1,3});
  auto box = MakeBody("box", PhysicsBodyType::dynamicBody, {0, 0.48f, 0}, 1);
  auto fixed = MakeBody("wall", PhysicsBodyType::staticBody, {19, 3, 0}, 2);
  auto striker = MakeBody("striker", PhysicsBodyType::dynamicBody, {19, 3.98f, 0}, 3, PhysicsCollider::sphere);
  auto trigger = MakeBody("trigger", PhysicsBodyType::none, {5, 3, 0}, 4, PhysicsCollider::box, PhysicsShapeRole::trigger);
  auto visitor = MakeBody("visitor", PhysicsBodyType::staticBody, {5, 3, 0}, 5);
  auto cleaner = MakeBody("cleaner", PhysicsBodyType::none, {30, 3, 0}, 6, PhysicsCollider::box, PhysicsShapeRole::trigger);
  auto disposable = MakeBody("disposable", PhysicsBodyType::staticBody, {30, 3, 0}, 7);
  std::vector<std::shared_ptr<AssimpInstance>> instances{box, fixed, striker, trigger, visitor, cleaner, disposable};
  std::vector<ScriptBinding> bindings;
  for (const auto& instance : instances) {
    auto binding = BindScriptInstance(instance, nullptr, &physics);
    if (instance == cleaner) binding.settings.components.push_back({"DestroyOnTrigger", true, {}});
    binding.settings.components.push_back({"ContactProbe", true, {}});
    if (instance == box) binding.settings.components.push_back({"LegacyProbe", true, {}});
    bindings.push_back(std::move(binding));
  }
  ScriptRegistry registry;
  CHECK(registry.Register<ContactProbe>("ContactProbe", "Contact"));
  CHECK(registry.Register<LegacyProbe>("LegacyProbe", "Legacy"));
  CHECK(registry.Register<DestroyOnTrigger>("DestroyOnTrigger", "Destroy On Trigger"));
  ScriptWorld world;
  world.prepareInitialActors = [&] { physics.update(instances, 0, true, true); };
  world.hide = [&](const void* key, bool hide) {
    if (key == disposable.get() && hide) std::erase(instances, disposable);
  };
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(bindings), {}, {}, std::move(world));
  const auto boxId = runtime.FindOwner(box.get()), fixedId = runtime.FindOwner(fixed.get()), strikerId = runtime.FindOwner(striker.get());
  const auto triggerId = runtime.FindOwner(trigger.get()), visitorId = runtime.FindOwner(visitor.get()), cleanerId = runtime.FindOwner(cleaner.get());
  const auto emit = [&] { DispatchScriptPhysicsContacts(physics, runtime); };
  const auto find = [&](GameObjectId id, ScriptContactPhase phase, bool triggerEvent = false) -> const ObservedContact* {
    const auto it = std::ranges::find_if(observed, [&](const auto& entry) {
      return entry.self == id && entry.phase == phase && entry.trigger.has_value() == triggerEvent;
    });
    return it == observed.end() ? nullptr : &*it;
  };
  using Phase = ScriptContactPhase;
  CHECK(physics.setScriptVelocity(*striker, {0,-2,0}));
  physics.update(instances, Step * 3, true, true);
  CHECK(observed.empty()); // PhysX did not call a script while simulating.
  runtime.DispatchContacts({{boxId, {}, false}}); // Same legacy snapshot dispatch used by the renderer.
  emit();
  const auto* levelEnter = find(boxId, Phase::Enter);
  CHECK(levelEnter && levelEnter->collision->level && !levelEnter->collision->other);
  CHECK(levelEnter->collision->selfCollider == ScriptColliderKind::Box && levelEnter->collision->otherCollider == ScriptColliderKind::TriangleMesh);
  CHECK(levelEnter->collision->position && levelEnter->collision->normal && levelEnter->collision->normal->y > 0.99f);
  const auto* a = find(strikerId, Phase::Enter);
  const auto* b = find(fixedId, Phase::Enter);
  CHECK(a && b && a->collision->other == fixedId && b->collision->other == strikerId && !a->collision->level);
  CHECK(a->collision->normal && b->collision->normal && a->collision->normal->y > 0.99f);
  CHECK(a->collision->selfCollider == ScriptColliderKind::Sphere && b->collision->otherCollider == ScriptColliderKind::Sphere);
  CHECK(Near(*a->collision->normal, -*b->collision->normal));
  CHECK(a->collision->relativeVelocity && b->collision->relativeVelocity && a->collision->relativeVelocity->y < -1);
  CHECK(Near(*a->collision->relativeVelocity, -*b->collision->relativeVelocity));
  CHECK(a->collision->impulse && b->collision->impulse && a->collision->impulse->y >= 0);
  CHECK(Near(*a->collision->impulse, -*b->collision->impulse));
  const auto* triggerEnter = find(triggerId, Phase::Enter, true);
  const auto* visitorEnter = find(visitorId, Phase::Enter, true);
  CHECK(triggerEnter && triggerEnter->trigger->selfIsTrigger && triggerEnter->trigger->other == visitorId);
  CHECK(visitorEnter && !visitorEnter->trigger->selfIsTrigger && visitorEnter->trigger->other == triggerId);
  CHECK(!runtime.FindOwner(disposable.get()) && !find(cleanerId, Phase::Enter, true)); // Later component sees pending destroy.
  CHECK(!find(boxId, Phase::Stay) && !find(triggerId, Phase::Stay, true) && legacyCalls == 1);
  observed.clear();
  emit();
  CHECK(observed.empty()); // Consuming an already-drained queue yields no duplicates.

  runtime.FlushCommands();
  physics.update(instances, 0, true, true);
  emit();
  const auto* removal = find(cleanerId, Phase::Exit, true);
  CHECK(removal && !removal->trigger->level && !removal->trigger->other);
  CHECK(!find(boxId, Phase::Stay)); // No substep in this frame.
  observed.clear();
  CHECK(physics.applyScriptBodyCommand(*box, {detail::BodyOp::Sleep}));
  physics.update(instances, Step * 4, true, true);
  runtime.DispatchContacts({{boxId, {}, false}});
  emit();
  CHECK(find(boxId, Phase::Stay) && find(triggerId, Phase::Stay, true));
  CHECK(!find(boxId, Phase::Stay)->collision->position); // Sleeping report is not a new sample.
  CHECK(std::ranges::count_if(observed, [boxId](const auto& e) { return e.self == boxId && e.phase == Phase::Stay; }) == 1);
  CHECK(legacyCalls == 1);

  observed.clear();
  visitor->setWorldPosition({8,3,0});
  physics.update(instances, Step, true, true);
  emit();
  CHECK(find(triggerId, Phase::Exit, true));
  observed.clear();
  // Cross two simulation substeps before dispatch; an end-of-frame set diff
  // would miss this complete entry and exit.
  visitor->setWorldPosition({5,3,0});
  physics.update(instances, Step, true, true);
  visitor->setWorldPosition({8,3,0});
  physics.update(instances, Step, true, true);
  emit();
  const auto* enter = find(triggerId, Phase::Enter, true);
  const auto* exit = find(triggerId, Phase::Exit, true);
  CHECK(enter && exit && enter < exit);

  observed.clear();
  CHECK(physics.applyScriptBodyCommand(*box, {.op=detail::BodyOp::Teleport, .vector={0,5,0}}));
  physics.update(instances, Step * 2, true, false);
  runtime.DispatchContacts({});
  emit();
  const auto* separation = find(boxId, Phase::Exit);
  CHECK(separation && separation->collision->level && !separation->collision->position && !separation->collision->impulse);
  CHECK(legacyCalls == 2);
  runtime.Stop();
  physics.clear();
  CHECK(physics.takeScriptContacts().empty());
}
class PolicyProbe final : public ScriptBehaviour {
  unsigned tick = 0;
public:
  void OnStart(ScriptContext& ctx) override {
    const auto body = ctx.Physics();
    CHECK(body.IsCollisionEnabled() && !body.IsKinematic());
    CHECK(body.SetMass(3) && body.SetGravityEnabled(false));
    CHECK(body.SetVelocity({4,0,0}) && body.SetAngularVelocity({0,3,0}));
    CHECK(body.SetKinematic(true) && body.IsKinematic());
    CHECK(!ctx.GameObject().SetParent(ctx.FindGameObject("child"), ctx.Self())); // Authored dynamic may be rebuilt.
    CHECK(!ctx.GameObject().SetParent(ctx.Self(), ctx.FindGameObject("parent")));
    CHECK(!body.AddImpulse({1,0,0}) && !body.GetVelocity());
    CHECK(!body.SetMass(1) && body.MoveKinematic({4,4,0}));
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    const auto body = ctx.Physics();
    if (++tick == 1) {
      CHECK(Near(ctx.GetActorLocation(), {4,4,0}));
      CHECK(body.MoveKinematic({15,5,0})); // Overwritten by the mode transition, before simulation.
      CHECK(body.SetKinematic(false) && !body.IsKinematic());
      CHECK(Near(ctx.GetActorLocation(), {4,4,0}));
      CHECK(body.GetMass() == 3.0f && !body.IsGravityEnabled());
      CHECK(body.GetVelocity() && Near(*body.GetVelocity(), {}));
      CHECK(body.GetAngularVelocity() && Near(*body.GetAngularVelocity(), {}));
      CHECK(!ctx.Transform().SetPosition({15,5,0}));
      CHECK(body.SetCollisionEnabled(false) && !body.IsCollisionEnabled() && !body.IsGrounded());
      CHECK(!body.SetMass(1));
      CHECK(body.SetGravityEnabled(true) && body.Teleport({0,0.6f,0}) && body.SetVelocity({0,-16,0}));
    } else if (tick == 2) {
      CHECK(ctx.GetActorLocation().y < 0); // Passed through level while queries remained enabled.
      CHECK(body.SetCollisionEnabled(true) && body.IsCollisionEnabled());
    }
  }
};

class ConvertPlatformProbe final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    const auto body = ctx.Physics();
    CHECK(body.IsKinematic() && body.SetKinematic(false) && !body.IsKinematic());
    CHECK(body.GetMass() == 5.0f && body.AddImpulse({5,0,0}) && body.SetGravityEnabled(false));
  }
};

class LinkedPlatformProbe final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    CHECK(ctx.GameObject().SetParent(ctx.FindGameObject("child"), ctx.Self()));
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    CHECK(ctx.Physics().IsKinematic() && !ctx.Physics().SetKinematic(false));
  }
};
class LinkedChildProbe final : public ScriptBehaviour {
  void OnUpdate(ScriptContext& ctx, float) override {
    CHECK(ctx.GameObject().GetParent(ctx.Self()) && !ctx.Physics().SetKinematic(false));
  }
};

class ToggleTriggerProbe final : public ScriptBehaviour {
  unsigned tick = 0;
  void OnUpdate(ScriptContext& ctx, float) override {
    const auto body = ctx.Physics();
    CHECK(!body.SetKinematic(true));
    if (++tick == 1) CHECK(body.IsCollisionEnabled() && body.SetCollisionEnabled(false) && !body.IsCollisionEnabled());
    if (tick == 2) CHECK(!body.IsCollisionEnabled() && body.SetCollisionEnabled(true) && body.IsCollisionEnabled());
  }
};

void VerifyRuntimePhysicsPolicy() {
  PhysXWorld physics;
  physics.setLevelGeometry({{-50,0,-50}, {-50,0,50}, {50,0,-50}, {50,0,50}}, {0,1,2,2,1,3});
  auto player = MakeBody("player", PhysicsBodyType::dynamicBody, {0,4,0}, 1);
  auto convert = MakeBody("convert", PhysicsBodyType::kinematicBody, {0,10,0}, 2);
  auto parent = MakeBody("parent", PhysicsBodyType::kinematicBody, {20,3,0}, 3);
  auto child = MakeBody("child", PhysicsBodyType::kinematicBody, {24,3,0}, 4);
  auto trigger = MakeBody("trigger", PhysicsBodyType::none, {12,3,0}, 5, PhysicsCollider::box, PhysicsShapeRole::trigger);
  auto visitor = MakeBody("visitor", PhysicsBodyType::staticBody, {12,3,0}, 6);
  const std::vector<std::shared_ptr<AssimpInstance>> instances{player, convert, parent, child, trigger, visitor};
  convert->getModel()->getModelSettings().massPhysX = 5;
  ScriptRegistry registry;
  CHECK(registry.Register<PolicyProbe>("PolicyProbe", "Policy"));
  CHECK(registry.Register<ConvertPlatformProbe>("ConvertPlatformProbe", "Convert Platform"));
  CHECK(registry.Register<LinkedPlatformProbe>("LinkedPlatformProbe", "Linked Platform"));
  CHECK(registry.Register<LinkedChildProbe>("LinkedChildProbe", "Linked Child"));
  CHECK(registry.Register<ToggleTriggerProbe>("ToggleTriggerProbe", "Toggle Trigger"));
  CHECK(registry.Register<ContactProbe>("ContactProbe", "Contact"));
  const auto bind = [&](const auto& instance, const char* type) {
    auto binding = BindScriptInstance(instance, nullptr, &physics);
    if (type) binding.settings.components.push_back({type, true, {}});
    if (instance == trigger) binding.settings.components.push_back({"ContactProbe", true, {}});
    return binding;
  };
  std::vector<ScriptBinding> bindings;
  bindings.push_back(bind(player, "PolicyProbe"));
  bindings.push_back(bind(convert, "ConvertPlatformProbe"));
  bindings.push_back(bind(parent, "LinkedPlatformProbe"));
  bindings.push_back(bind(child, "LinkedChildProbe"));
  bindings.push_back(bind(trigger, "ToggleTriggerProbe"));
  bindings.push_back(bind(visitor, nullptr));
  ScriptWorld world;
  world.prepareInitialActors = [&] { physics.update(instances, 0, true, true); };
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(bindings), {}, {}, std::move(world));
  runtime.FlushCommands();
  CHECK(!physics.applyScriptBodyCommand(*visitor, {.op=detail::BodyOp::Kinematic, .flag=true}));
  observed.clear();
  physics.update(instances, Step, true, true);
  DispatchScriptPhysicsContacts(physics, runtime);
  CHECK(observed.size() == 1 && observed.front().phase == ScriptContactPhase::Enter);
  CHECK(physics.getScriptVelocity(*convert) && Near(*physics.getScriptVelocity(*convert), {1,0,0}));
  runtime.Tick(Step);
  const auto hit = physics.raycastGameplayLayers({0,0.6f,-2}, {0,0,1}, 5, LayerBit(0), nullptr);
  CHECK(hit && hit->instance == player); // Disabled simulation does not remove queries.
  observed.clear();
  physics.update(instances, Step * 4, true, true);
  DispatchScriptPhysicsContacts(physics, runtime);
  CHECK(observed.size() == 1 && observed.front().phase == ScriptContactPhase::Exit && observed.front().trigger->other);
  runtime.Tick(Step);
  observed.clear();
  physics.update(instances, Step, true, true);
  DispatchScriptPhysicsContacts(physics, runtime);
  CHECK(observed.size() == 1 && observed.front().phase == ScriptContactPhase::Enter);
  runtime.Stop();
  physics.clear(true);
  CHECK(Near(player->getWorldPosition(), {0,4,0}) && Near(convert->getWorldPosition(), {0,10,0}));
  physics.update(instances, 0, true, true);
  CHECK(!physics.getScriptBodyState(*player)->kinematic && physics.getScriptBodyState(*player)->mass == 1);
  CHECK(physics.getScriptBodyState(*convert)->kinematic && physics.isScriptCollisionEnabled(*trigger));
}
class PhysicsClockProbe final : public ScriptBehaviour {
  bool requested = false;
public:
  void OnStart(ScriptContext& ctx) override {
    CHECK(ctx.Physics().SetGravityEnabled(false));
    CHECK(ctx.Physics().SetVelocity({2,0,0}) && ctx.Time().SetTimeScale(0.5f));
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    if (!std::exchange(requested, true)) CHECK(ctx.Time().PauseGame());
  }
  void OnPausedUpdate(ScriptContext& ctx, float) override { CHECK(ctx.Time().ResumeGame()); }
};

void VerifyPhysicsWithGameplayClock() {
  PhysXWorld physics;
  auto player = MakeBody("clock body", PhysicsBodyType::dynamicBody, {0,4,0}, 1);
  const std::vector<std::shared_ptr<AssimpInstance>> instances{player};
  ScriptRegistry registry;
  CHECK(registry.Register<PhysicsClockProbe>("PhysicsClockProbe", "Physics Clock"));
  std::vector<ScriptBinding> bindings;
  auto binding = BindScriptInstance(player, nullptr, &physics);
  binding.settings.components.push_back({"PhysicsClockProbe", true, {}});
  bindings.push_back(std::move(binding));
  ScriptWorld world;
  world.prepareInitialActors = [&] { physics.update(instances, 0, true, true); };
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(bindings), {}, {}, std::move(world));
  const auto advance = [&](float realDelta) {
    const auto delta = runtime.BeginFrame(realDelta);
    runtime.TickFrame();
    if (!runtime.IsPaused()) physics.update(instances, delta, true, true);
  };
  advance(2 * Step);
  CHECK(Near(player->getWorldPosition(), {2 * Step, 4, 0}));
  advance(1.0f);
  CHECK(runtime.IsPaused() && Near(player->getWorldPosition(), {2 * Step, 4, 0}));
  advance(2 * Step);
  CHECK(!runtime.IsPaused() && Near(player->getWorldPosition(), {4 * Step, 4, 0}));
}
// Generates PCM locally; no external assets, device, GUI or playback capture is needed.
void WriteTestTone(const std::filesystem::path& path) {
  std::ofstream out(path, std::ios::binary);
  const auto put = [&](unsigned value, int bytes) {
    for (int i = 0; i < bytes; ++i) out.put(static_cast<char>(value >> (i * 8)));
  };
  constexpr unsigned frames = 12000;
  out.write("RIFF", 4); put(36 + frames * 2, 4); out.write("WAVEfmt ", 8);
  put(16, 4); put(1, 2); put(1, 2); put(48000, 4); put(96000, 4); put(2, 2); put(16, 2);
  out.write("data", 4); put(frames * 2, 4);
  for (unsigned i = 0; i < frames; ++i) put(i % 128 < 64 ? 8000 : static_cast<unsigned>(-8000), 2);
  CHECK(out.good());
}

class AudioProbe final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    const auto audio = ctx.Audio();
    CHECK(!audio.Play("missing") && !audio.GetSoundVolume("missing"));
    CHECK(audio.GetSoundVolume("Tone") == 0.75f);
    CHECK(!audio.SetSoundPitch("Tone", 0) && !audio.SetSoundPosition("Tone", {0, 0, 1}));
    CHECK(audio.SetSoundVolume("Tone", 0.5f) && audio.SetSoundPitch("Tone", 2));
    CHECK(audio.SetSoundLoop("Tone", true) && audio.Play("Tone"));
    CHECK(audio.GetSoundState("Tone") == ScriptSoundState::Queued && !audio.IsSoundPlaying("Tone"));
    CHECK(!audio.PlayOneShot("../tone.wav") && !audio.PlayOneShot("Audio/missing.wav"));
    CHECK(audio.PlayOneShot("Audio/tone.wav") && audio.PlayAtLocation("Audio/tone.wav", {2, 4, -1}, ScriptAudioBus::Dialog));
    CHECK(audio.SetAudioBusVolume(ScriptAudioBus::Effects, 1));
    CHECK(audio.GetAudioBusVolume(ScriptAudioBus::Effects) == 1);
  }
  void OnEvent(ScriptContext& ctx, const ScriptEvent& e) override {
    const auto audio = ctx.Audio();
    if (e.name == "Pause") CHECK(audio.IsSoundPlaying("Tone") && audio.PauseSound("Tone") && audio.IsSoundPaused("Tone"));
  }
};

void VerifyAudio() {
  namespace fs = std::filesystem;
  const auto project = fs::current_path() / "Audio fixture";
  fs::create_directories(project / "Assets/Audio");
  const auto path = project / "Assets/Audio/tone.wav";
  WriteTestTone(path);
  std::ofstream(project / "Assets/Audio/broken.wav") << "not audio";
  auto player = MakeBody("audio", PhysicsBodyType::none, {0, 4, 0}, 1);
  AudioSourceSettings tone;
  tone.file = "Audio fixture/Assets/Audio/tone.wav";
  tone.type = AudioSourceType::dialog2D;
  tone.volume = 0.75f;
  auto missing = tone;
  missing.file = "Audio fixture/Assets/Audio/missing.wav";
  auto settings = player->getInstanceSettings();
  settings.isAudioSources = {{"Tone", tone}, {"Next", tone}, {"Broken", missing}};
  player->setInstanceSettings(std::move(settings));

  AudioManager audio;
  CHECK(audio.init(true));
  audio.setDialogVolume(128);
  audio.beginPlay(project);
  const std::vector<std::shared_ptr<AssimpInstance>> instances{nullptr, player};
  PhysXWorld physics;
  Camera camera;
  camera.setWorldPosition({0, 4, 0});
  camera.refreshViewDirection();
  ScriptRegistry registry;
  CHECK(registry.Register<AudioProbe>("AudioProbe", "Audio Probe"));
  std::vector<ScriptBinding> bindings;
  auto binding = BindScriptInstance(player, &audio, &physics);
  binding.settings.components.push_back({"AudioProbe", true, {}});
  bindings.push_back(std::move(binding));
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(bindings));
  CHECK(audio.temporaryVoiceCount() == 2 && audio.queueOneShot(player, "Audio/broken.wav", {}, ScriptAudioBus::Effects));
  using Op = detail::AudioOp;
  using State = AudioManager::SourceState;
  const auto update = [&] { audio.updateScene(instances, camera, physics, 0.01f, true); };
  const auto apply = [&](const detail::AudioCommand& command) { return audio.applyScriptAudio(player, command); };
  std::array<float, 1024> pcm{};
  // Render enough blocks to exhaust both one-shots. The async resource worker
  // can be delayed by other builds, so allow a bounded real-time wait.
  bool samplesHeard = false;
  CHECK(audio.applyScriptAudio(player, {.op=Op::BusMute, .flag=true, .bus=ScriptAudioBus::Dialog}));
  for (int frame = 0; frame < 500 && audio.temporaryVoiceCount(); ++frame) {
    update();
    CHECK(audio.renderOffline(pcm));
    samplesHeard |= std::ranges::any_of(pcm, [](float v) { return std::abs(v) > 0.001f; });
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  CHECK(samplesHeard && audio.temporaryVoiceCount() == 0);
  CHECK(audio.getSourceState(*player, "Tone") == State::playing);
  CHECK(audio.sourceVolume(*player, "Tone") == 0.5f && player->getAudioSources().at("Tone").volume == 0.75f);
  CHECK(audio.renderOffline(pcm) && std::ranges::all_of(pcm, [](float v) { return std::abs(v) < 0.001f; }));
  CHECK(apply({.op=Op::BusMute, .flag=false, .bus=ScriptAudioBus::Dialog}));
  CHECK(apply({.op=Op::Pause, .name="Tone"}) && audio.getSourceState(*player, "Tone") == State::paused);
  update();
  CHECK(apply({.op=Op::Resume, .name="Tone"}) && !apply({.op=Op::Resume, .name="Tone"}));
  CHECK(apply({.op=Op::CrossFade, .name="Tone", .destination="Broken", .value=0.02f}));
  update(); update(); update();
  CHECK(audio.getSourceState(*player, "Tone") == State::playing && audio.getSourceState(*player, "Broken") == State::loadFailed);
  CHECK(apply({.op=Op::CrossFade, .name="Tone", .destination="Next", .value=0.02f}));
  update(); update(); update();
  CHECK(audio.getSourceState(*player, "Tone") == State::stopped && audio.getSourceState(*player, "Next") == State::playing);
  CHECK(apply({.op=Op::FadeOut, .name="Next", .value=0.02f})); update(); update();
  CHECK(audio.getSourceState(*player, "Next") == State::stopped);
  CHECK(apply({.op=Op::FadeIn, .name="Next", .value=0.02f})); update();
  CHECK(audio.getSourceState(*player, "Next") == State::playing);
  CHECK(audio.queueOneShot(player, "Audio/tone.wav", {}, ScriptAudioBus::Effects));
  audio.updateScene({nullptr}, camera, physics, 0.01f, true);
  CHECK(audio.temporaryVoiceCount() == 0 && audio.getSourceState(*player, "Next") == State::stopped);
  runtime.Stop();
  CHECK(apply({.op=Op::BusVolume, .value=0.25f, .bus=ScriptAudioBus::Effects}));
  audio.replacePlaySceneAudio({});
  CHECK(audio.temporaryVoiceCount() == 0 && audio.scriptBusVolume(ScriptAudioBus::Effects) == 0.25f);
  CHECK(audio.queueOneShot(player, "Audio/tone.wav", {}, ScriptAudioBus::Effects));
  audio.clearScene();
  CHECK(audio.scriptBusVolume(ScriptAudioBus::Effects) == audio.getSoundVolume() / 128.0f);
  CHECK(!audio.queueOneShot(player, "Audio/tone.wav", {}, ScriptAudioBus::Effects));
}
void VerifyPlaySceneAudio() {
  const auto project = std::filesystem::current_path() / "Audio fixture";
  const auto tone = (project / "Assets/Audio/tone.wav").generic_string();
  const auto missing = (project / "Assets/Audio/missing.wav").generic_string();
  auto player = MakeBody("scene audio", PhysicsBodyType::none, {0, 4, 0}, 1);
  auto settings = player->getInstanceSettings();
  settings.isAudioSources["Shared"].asset = "Shared";
  settings.isAudioSources["Local"].asset = "Local";
  settings.isAudioSources["Inherited"].asset = "Inherited";
  for (auto& [unused, source] : settings.isAudioSources) source.type = AudioSourceType::dialog2D;
  player->setInstanceSettings(std::move(settings));
  AudioManager audio;
  CHECK(audio.init(true));
  audio.setSoundAssets({{"Shared", {{missing}}}, {"Inherited", {{tone}}}});
  audio.beginPlay(project);
  Camera camera;
  PhysXWorld physics;
  using State = AudioManager::SourceState;
  const auto play = [&](const char* name) {
    CHECK(audio.playSource(player, name));
    audio.updateScene({nullptr, player}, camera, physics, 0.01f, true);
    return audio.getSourceState(*player, name);
  };
  CHECK(play("Shared") == State::loadFailed);
  CHECK(play("Inherited") == State::playing);
  CHECK(audio.queueOneShot(player, "Audio/tone.wav", {}, ScriptAudioBus::Effects));
  const auto overlay = std::make_shared<const SoundAssetMap>(SoundAssetMap{
      {"Shared", {{tone}}}, {"Local", {{tone}}}});
  audio.replacePlaySceneAudio(overlay);
  CHECK(audio.getSourceState(*player, "Inherited") == State::stopped && audio.temporaryVoiceCount() == 0);
  CHECK(play("Shared") == State::playing && play("Local") == State::playing && play("Inherited") == State::playing);
  audio.replacePlaySceneAudio(overlay); // Reload: same table, new voices.
  CHECK(audio.getSourceState(*player, "Shared") == State::stopped && play("Local") == State::playing);
  audio.replacePlaySceneAudio({}); // Back to @entry or another scene without local assets.
  CHECK(play("Shared") == State::loadFailed && play("Local") == State::loadFailed && play("Inherited") == State::playing);
  audio.replacePlaySceneAudio(overlay);
  audio.clearScene();
  audio.beginPlay(project);
  CHECK(play("Shared") == State::loadFailed && play("Local") == State::loadFailed && play("Inherited") == State::playing);
}

void VerifyPersistentAudio() {
  const auto project = std::filesystem::current_path() / "Audio fixture";
  auto player = MakeBody("persistent emitter", PhysicsBodyType::none, {}, 1);
  auto old = MakeBody("outgoing emitter", PhysicsBodyType::none, {}, 2);
  auto hidden = MakeBody("hidden emitter", PhysicsBodyType::none, {}, 3);
  auto incompatible = MakeBody("scene-local emitter", PhysicsBodyType::none, {}, 4);
  AudioSourceSettings tone;
  tone.file = "Audio fixture/Assets/Audio/tone.wav";
  tone.type = AudioSourceType::dialog2D;
  for (const auto& owner : {player, old, hidden, incompatible}) {
    auto settings = owner->getInstanceSettings();
    settings.isAudioSources = {{"Playback", tone}, {"Paused", tone}, {"Queued", tone}};
    if (owner == incompatible) settings.isAudioSources.at("Playback").asset = "SceneCue";
    owner->setInstanceSettings(std::move(settings));
  }
  CHECK(BindScriptInstance(player, nullptr, nullptr).actor->SupportsScenePersistence());
  CHECK(!BindScriptInstance(incompatible, nullptr, nullptr).actor->SupportsScenePersistence());
  for (int kind = 0; kind < 3; ++kind) {
    auto invalid = tone;
    if (kind == 0) invalid.type = AudioSourceType::dialog3D;
    if (kind == 1) invalid.event = "SomeEvent";
    if (kind == 2) invalid.stateLoop = "walk";
    CHECK(!AudioManager::supportsPersistentSources({{"Invalid", invalid}}));
  }

  AudioManager audio;
  CHECK(audio.init(true));
  audio.setDialogVolume(128);
  audio.beginPlay(project);
  Camera from, to;
  PhysXWorld physics;
  using State = AudioManager::SourceState;
  using Op = detail::AudioOp;
  CHECK(audio.playSource(player, "Playback") && audio.playSource(player, "Paused"));
  for (const auto& owner : {old, hidden, incompatible}) CHECK(audio.playSource(owner, "Playback"));
  audio.updateScene({nullptr, player, old, hidden, incompatible}, from, physics, 0.01f, true);
  CHECK(audio.applyScriptAudio(player, {.op=Op::Pause, .name="Paused"}));
  CHECK(audio.setSourceVolume(player, "Playback", 0.41f));
  std::array<float, 16384> pcm{}; // 8,192 of the fixture's 12,000 sample frames.
  CHECK(audio.renderOffline(pcm));
  CHECK(audio.getSourceState(*player, "Playback") == State::playing);
  CHECK(audio.playSource(player, "Queued"));
  CHECK(audio.queueOneShot(player, "Audio/tone.wav", {}, ScriptAudioBus::Effects));
  hidden->scriptInactive = true;
  const std::array<const AssimpInstance*, 3> retain{player.get(), hidden.get(), incompatible.get()};
  audio.replacePlaySceneAudio({}, retain);
  CHECK(audio.temporaryVoiceCount() == 0);
  for (const auto& owner : {old, hidden, incompatible}) CHECK(audio.getSourceState(*owner, "Playback") == State::stopped);
  CHECK(audio.getSourceState(*player, "Playback") == State::playing);
  CHECK(audio.getSourceState(*player, "Paused") == State::paused);
  CHECK(audio.getSourceState(*player, "Queued") == State::queued);
  audio.updateScene({nullptr, player}, to, physics, 0.01f, true);
  CHECK(audio.getSourceState(*player, "Queued") == State::playing);
  CHECK(audio.getSourceState(*player, "Paused") == State::paused);
  CHECK(audio.sourceVolume(*player, "Playback") == 0.41f);
  audio.stopSource(*player, "Queued");
  CHECK(audio.renderOffline(pcm));
  audio.updateScene({nullptr, player}, to, physics, 0.1f, true);
  CHECK(audio.getSourceState(*player, "Playback") == State::stopped); // Continued from old cursor, no restart.
  CHECK(audio.getSourceState(*player, "Paused") == State::paused);
  CHECK(audio.applyScriptAudio(player, {.op=Op::Resume, .name="Paused"}));
  CHECK(audio.getSourceState(*player, "Paused") == State::playing);
  audio.clearScene();
  CHECK(audio.getSourceState(*player, "Paused") == State::stopped);
}

class SceneBodyProbe final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    CHECK(ctx.Physics().GetBodyState() && ctx.Physics().GetMass() == 1);
    if (ctx.Scene().IsSceneLoaded("@entry")) {
      CHECK(ctx.Physics().SetMass(2) && ctx.Scene().LoadScene("Arena"));
    } else {
      CHECK(ctx.Scene().IsSceneLoaded("Arena") && ctx.GetActorLocation() == glm::vec3(3, 5, 0));
      CHECK(!ctx.FindGameObject("Outgoing"));
    }
  }
  void OnDestroy(ScriptContext& ctx) override {
    CHECK(ctx.Physics().GetBodyState()); // Outgoing PhysX stays available through Destroy.
    if (ctx.Scene().IsSceneLoaded("@entry")) CHECK(ctx.Physics().GetMass() == 2);
  }
};

void VerifyPersistentObjectEligibility() {
  auto visual = MakeBody("visual", PhysicsBodyType::none, {}, 1);
  auto fixed = MakeBody("fixed", PhysicsBodyType::staticBody, {}, 1);
  auto dynamic = MakeBody("dynamic", PhysicsBodyType::dynamicBody, {}, 1);
  CHECK(BindScriptInstance(visual, nullptr, nullptr).actor->SupportsScenePersistence());
  CHECK(BindScriptInstance(fixed, nullptr, nullptr).actor->SupportsScenePersistence());
  CHECK(BindScriptInstance(dynamic, nullptr, nullptr).actor->SupportsScenePersistence());
  visual->setNavigationEnabled(true);
  CHECK(!BindScriptInstance(visual, nullptr, nullptr).actor->SupportsScenePersistence());
  visual->setNavigationEnabled(false);
  visual->getModel()->getModelSettings().msPhysXHitZones.push_back(glm::vec4(0,0,0,1));
  CHECK(BindScriptInstance(visual, nullptr, nullptr).actor->SupportsScenePersistence());
}

void VerifyPhysicsSceneTransition() {
  PhysXWorld physics;
  auto player = MakeBody("Outgoing", PhysicsBodyType::dynamicBody, {0, 5, 0}, 1);
  auto incoming = MakeBody("Incoming", PhysicsBodyType::dynamicBody, {3, 5, 0}, 1);
  std::vector<std::shared_ptr<AssimpInstance>> active{nullptr, player};
  ScriptRegistry registry;
  CHECK(registry.Register<SceneBodyProbe>("SceneBody", "Scene Body"));
  auto bind = [&](const auto& owner) {
    auto binding = BindScriptInstance(owner, nullptr, &physics);
    binding.settings.components.push_back({"SceneBody", true, {}});
    std::vector<ScriptBinding> bindings;
    bindings.push_back(std::move(binding));
    return bindings;
  };
  ScriptWorld world;
  world.hasScene = [](auto name) { return name == "@entry" || name == "Arena"; };
  world.prepareInitialActors = [&] { physics.update(active, 0, true, true); };
  world.prepareScene = [&](auto name) -> std::optional<PreparedScriptScene> {
    CHECK(name == "Arena" && physics.getScriptBodyState(*player)->mass == 2);
    CHECK(!physics.getScriptBodyState(*incoming));
    return PreparedScriptScene{bind(incoming), [&] {
      physics.clear();
      active[1] = incoming;
    }};
  };
  ScriptRuntime runtime;
  runtime.Start(registry, bind(player), {}, {}, std::move(world));
  const auto oldId = runtime.FindOwner(player.get());
  CHECK(oldId && runtime.FlushSceneChange());
  CHECK(!runtime.FindOwner(player.get()) && !physics.getScriptBodyState(*player));
  CHECK(runtime.FindOwner(incoming.get()).generation != oldId.generation && physics.getScriptBodyState(*incoming));
  runtime.Stop();
}

void VerifyPersistentPhysics() {
  PhysXWorld physics;
  const std::vector<std::uint32_t> indices{0,1,2,2,1,3};
  const std::vector<glm::vec3> floor{{-20,0,-20},{-20,0,20},{20,0,-20},{20,0,20}};
  auto lower = floor;
  for (auto& vertex : lower) vertex.y -= 3;
  const auto original = physics.prepareLevel(floor, indices);
  const auto target = physics.prepareLevel(lower, indices);
  CHECK(original && target);
  physics.activateLevel(original);

  auto retained = MakeBody("retained", PhysicsBodyType::dynamicBody, {0, 5, 0}, 1);
  auto outgoing = MakeBody("outgoing", PhysicsBodyType::dynamicBody, {10, 5, 0}, 2);
  auto hidden = MakeBody("hidden", PhysicsBodyType::dynamicBody, {-10, 5, 0}, 3);
  auto incoming = MakeBody("incoming", PhysicsBodyType::dynamicBody, {15, 5, 0}, 2);
  auto trigger = MakeBody("trigger", PhysicsBodyType::none, {5, 4, 0}, 4, PhysicsCollider::box, PhysicsShapeRole::trigger);
  auto visitor = MakeBody("visitor", PhysicsBodyType::staticBody, {5, 4, 0}, 5);
  auto oldTrigger = MakeBody("old trigger", PhysicsBodyType::none, {5, 4, 0}, 6, PhysicsCollider::box, PhysicsShapeRole::trigger);
  const std::vector active{std::shared_ptr<AssimpInstance>{}, retained, outgoing, hidden, trigger, visitor, oldTrigger};
  physics.update(active, Step, true, false);
  CHECK(physics.getTriggerOverlaps().contains({4,5}) && physics.getTriggerOverlaps().contains({6,5}));
  using Op = detail::BodyOp;
  CHECK(physics.applyScriptBodyCommand(*retained, {.op=Op::Mass, .scalar=3.0f}));
  CHECK(physics.applyScriptBodyCommand(*retained, {.op=Op::LinearDamping, .scalar=0.25f}));
  CHECK(physics.applyScriptBodyCommand(*retained, {.op=Op::Gravity, .flag=false}));
  CHECK(physics.setScriptVelocity(*retained, {2,3,0}));
  CHECK(physics.applyScriptBodyCommand(*retained, {.op=Op::AngularVelocity, .vector={0,1,0}}));
  CHECK(physics.applyScriptBodyCommand(*retained, {.op=Op::CollisionEnabled, .flag=false}));
  const auto pose = retained->getWorldPosition();
  hidden->scriptInactive = true;
  const std::array<const AssimpInstance*,4> keep{retained.get(), hidden.get(), trigger.get(), visitor.get()};
  physics.replacePlayScene(keep, target);
  CHECK(physics.takeScriptContacts().empty()); // No outgoing Exit or replayed Enter.
  CHECK(!physics.getScriptBodyState(*outgoing) && !physics.getScriptBodyState(*hidden));
  CHECK(!physics.getScriptBodyState(*incoming));
  const auto ray = physics.raycastLevel({0, 8, 0}, 20);
  CHECK(ray && std::abs(ray->position.y + 3) < 0.001f);
  const std::vector moved{std::shared_ptr<AssimpInstance>{}, retained, incoming, trigger, visitor};
  trigger->setInstanceIndexPosition(3);
  visitor->setInstanceIndexPosition(4);
  physics.update(moved, 0, true, true);
  const auto state = physics.getScriptBodyState(*retained);
  CHECK(state && state->mass == 3 && state->linearDamping == 0.25f && !state->gravityEnabled);
  CHECK(state->angularVelocity == glm::vec3(0,1,0) && physics.getScriptVelocity(*retained) == glm::vec3(2,3,0));
  CHECK(!physics.isScriptCollisionEnabled(*retained) && retained->getWorldPosition() == pose);
  CHECK(physics.getScriptBodyState(*incoming)->mass == 1);
  CHECK(physics.getTriggerOverlaps() == (std::set<std::pair<int,int>>{{3,4}}));
  physics.update(moved, Step, true, true);
  const auto events = physics.takeScriptContacts();
  CHECK(events.size() == 1 && events[0].trigger && events[0].phase == ScriptContactPhase::Stay);
  CHECK(events[0].first.lock() == trigger && events[0].second.lock() == visitor);
  CHECK(retained->getWorldPosition().x > pose.x);
  physics.replacePlayScene({}, original);
  CHECK(!physics.getScriptBodyState(*retained) && physics.getTriggerOverlaps().empty());
}

std::vector<std::string> animationEvents;
class AnimationProbe final : public ScriptBehaviour {
public:
  void OnStart(ScriptContext& ctx) override {
    auto api = ctx.Animation();
    CHECK(!api.Play("Missing") && !api.GetAnimationDuration("Missing"));
    CHECK(api.GetAnimationDuration("Walk") == 1 && api.GetAnimationDuration("Pose") == 0.5f);
    CHECK(!api.SetAnimationTime(0) && !api.CrossFadeAnimation("Pose", 0.1f));
    CHECK(api.Play("Walk") && api.IsAnimationPlaying("Walk"));
    CHECK(!api.GetBonePosition("Missing") && !api.GetBoneTransform("") && !api.GetBoneRotation("hand"));
    const auto pos = api.GetBonePosition("Hand");
    const auto rot = api.GetBoneRotation("Hand");
    const auto matrix = api.GetBoneTransform("Hand");
    CHECK(pos && matrix && glm::vec3((*matrix)[3]) == *pos && glm::length(*pos - glm::vec3(-1, 1, 5)) < 1e-4f);
    CHECK(rot && glm::length(*rot * glm::vec3(1, 0, 0) - glm::vec3(-1, 0, 0)) < 1e-4f);
    CHECK(api.SetAnimationTime(.25f));
    const auto sought = api.GetBonePosition("Hand");
    CHECK(sought && glm::length(*sought - glm::vec3(-1, 1.998f, 5)) < .005f);
    CHECK(api.Play("Walk")); // Restore start-marker semantics for the existing timeline fixture.
    mBorrowed = api;
  }
  void OnAnimationEvent(ScriptContext& ctx, const ScriptAnimationEvent& e) override {
    CHECK(e.finished == (e.name == "AnimationFinished"));
    CHECK(mBorrowed && !mBorrowed->GetBoneTransform("Hand"));
    animationEvents.push_back(e.name);
    if (e.name == "End") {
      auto api = ctx.Animation();
      CHECK(!api.SetAnimationTime(1.1f) && api.SetAnimationTime(0.75f) && api.GetAnimationProgress() == 0.75f);
      CHECK(api.CrossFadeAnimation("Pose", 0.25f, false));
      CHECK(!api.CrossFadeAnimation("Walk", 0.25f));
      CHECK(api.Pause() && !api.IsAnimationPlaying("Pose") && api.Resume());
      CHECK(api.SetSpeed(2));
    }
    if (e.finished) CHECK(!ctx.Animation().IsAnimationPlaying("Pose") && ctx.Animation().GetAnimationProgress() == 1);
  }
private:
  std::optional<AnimationApi> mBorrowed;
};

void VerifyAnimationTimeline() {
  auto model = MakeHeadlessAnimatedModel();
  const auto channel = model->getAnimClips().front()->getChannels().front();
  CHECK(channel->getTranslationData().front().x == 0 && channel->getTranslationData().back().x == 2);
  CHECK(channel->getRotationData().back() == glm::vec4(0, 0, 0, 1) && channel->getScalingData().back() == glm::vec4(1));
  // World rotation plus a child channel check multiplication order and inverse-bind exclusion.
  auto instance = std::make_shared<AssimpInstance>(model, glm::vec3(3, 1, 5), glm::vec3(0, 0, 90), 2.0f);
  auto authored = instance->getInstanceSettings();
  authored.isGameplayAnimationMarkers = {{0, 0, "Start"}, {0, 0.25f, "Step"}, {0, 0.9f, "End"},
      {1, 0, "BeginPose"}, {1, 0.5f, "Settle"}, {1, 1, "AtEnd"}};
  instance->setInstanceSettings(authored);
  ScriptRegistry registry;
  CHECK(registry.Register<AnimationProbe>("AnimationProbe", "Animation Probe"));
  std::vector<ScriptBinding> bindings;
  auto binding = BindScriptInstance(instance, nullptr, nullptr);
  binding.settings.components.push_back({"AnimationProbe", true, {}});
  bindings.push_back(std::move(binding));
  ScriptRuntime runtime;
  runtime.Start(registry, std::move(bindings));
  const auto id = runtime.FindOwner(instance.get());
  const auto advance = [&](float seconds) {
    std::vector<ScriptAnimationEvent> batch;
    instance->updateAnimation(seconds, &batch);
    for (const auto& event : batch) runtime.DispatchAnimationEvent(id, event);
  };
  animationEvents.clear();
  advance(0.25f);
  CHECK((animationEvents == std::vector<std::string>{"Start", "Step"}));
  CHECK(instance->getInstanceSettings().isFirstClipAnimPlayTimePos == 6);
  advance(0.1f); CHECK(animationEvents.size() == 2);
  advance(0.6f); CHECK(animationEvents.back() == "End");
  auto mix = instance->getInstanceSettings();
  CHECK(mix.isFirstAnimClipNr == 0 && mix.isSecondAnimClipNr == 1 && mix.isFirstClipAnimPlayTimePos == 18 && mix.isAnimBlendFactor == 0);
  advance(0.0625f);
  mix = instance->getInstanceSettings();
  CHECK(mix.isAnimBlendFactor == 0.5f && mix.isSecondClipAnimPlayTimePos == 6 && animationEvents.back() == "BeginPose");
  const auto blendedHand = instance->getScriptBonePose("Hand");
  CHECK(blendedHand && glm::length(glm::vec3(blendedHand->transform[3]) - glm::vec3(1, 3, 5)) < .005f);
  advance(0.9375f);
  CHECK((animationEvents == std::vector<std::string>{"Start", "Step", "End", "BeginPose", "Settle", "AtEnd", "AnimationFinished"}));
  advance(2); CHECK(animationEvents.size() == 7);
  runtime.Stop();
  CHECK(!instance->animationInfo()->explicitClip && instance->getInstanceSettings().isFirstClipAnimPlayTimePos == authored.isFirstClipAnimPlayTimePos);

  // Multiple laps in one slow update: each marker is delivered once, without an unbounded replay loop.
  CHECK(instance->playScriptAnimation(0, true));
  std::vector<ScriptAnimationEvent> batch;
  instance->updateAnimation(3.125f, &batch);
  CHECK(batch.size() == 3 && batch[0].name == "Start" && batch[1].name == "Step" && batch[2].name == "End");
  CHECK(instance->animationInfo()->seconds == 0.125f);
  CHECK(instance->seekScriptAnimation(0.875f));
  batch.clear(); instance->updateAnimation(0.375f, &batch);
  CHECK(batch.size() == 3 && batch[0].name == "End" && batch[1].name == "Start" && batch[2].name == "Step");
  AssimpInstance noSkeleton(std::make_shared<AssimpModel>());
  CHECK(!noSkeleton.getScriptBonePose("Root"));
  AssimpInstance cycle(MakeHeadlessAnimatedModel(true));
  CHECK(!cycle.getScriptBonePose("Hand"));
  auto invalid = instance->getInstanceSettings();
  invalid.isSecondAnimClipNr = 99999;
  instance->setInstanceSettings(invalid);
  CHECK(!instance->getScriptBonePose("Hand"));
  CHECK(instance->playScriptAnimation(0, false) && instance->seekScriptAnimation(1));
  const auto atEnd = instance->getScriptBonePose("Hand");
  CHECK(atEnd && glm::length(glm::vec3(atEnd->transform[3]) - glm::vec3(-1, 5, 5)) < 1e-4f);
  instance->setScale(0);
  const auto flat = instance->getScriptBonePose("Hand");
  CHECK(flat && !flat->rotation);
}
void VerifyMixerAnimationMarkers() {
  auto model = MakeHeadlessAnimatedModel();
  auto& config = model->getModelSettings();
  config.msIWRBlendings[moveDirection::any] = {.iwrbIdleClipNr=0, .iwrbWalkClipNr=1, .iwrbRunClipNr=1};
  config.msActionClipMappings[moveState::jump] = {.aaClipNr=1};
  config.msAllowedStateOrder.emplace(moveState::idle, moveState::jump);
  AssimpInstance instance(model);
  auto settings = instance.getInstanceSettings();
  settings.isGameplayAnimationMarkers = {{0, 0, "Wrap", true}, {0, .25f, "Step", true},
      {0, .25f, "ExplicitOnly"}, {1, .25f, "Action", true}};
  instance.setInstanceSettings(settings);
  std::vector<ScriptAnimationEvent> batch;
  instance.updateAnimation(.00625f, &batch);
  CHECK(batch.size() == 1 && batch[0].name == "Step" && batch[0].seconds == .25f);
  batch.clear(); instance.updateAnimation(.060f, &batch); // Several wraps, bounded delivery.
  CHECK(batch.size() == 2 && batch[0].name == "Wrap" && batch[1].name == "Step");
  settings = instance.getInstanceSettings();
  settings.isSpeed = {1, 0, 0}; // Change the dominant clip while crossing a marker.
  settings.isFirstClipAnimPlayTimePos = settings.isSecondClipAnimPlayTimePos = 0;
  instance.setInstanceSettings(settings);
  batch.clear(); instance.updateAnimation(.007f, &batch);
  CHECK(batch.empty() && instance.getAudioClip() == 1);
  instance.updateAnimation(.024f, &batch);
  CHECK(batch.size() == 1 && batch[0].name == "Action" && batch[0].seconds == .125f);
  settings = instance.getInstanceSettings();
  settings.isSpeed = {0, 0, 0};
  instance.setInstanceSettings(settings);
  instance.setNextInstanceState(moveState::jump);
  batch.clear(); instance.updateAnimation(.1f, &batch);
  CHECK(batch.empty() && instance.getAnimState() == animationState::transitionFromIdleWalkRun);
  instance.updateAnimation(.25f, &batch);
  CHECK(batch.empty() && instance.getAnimState() == animationState::transitionToAction);
  instance.updateAnimation(.1f, &batch);
  CHECK(batch.empty() && instance.getAnimState() == animationState::playActionAnim);
  instance.updateAnimation(.024f, &batch);
  CHECK(batch.size() == 1 && batch[0].name == "Action" && !batch[0].finished);
  batch.clear(); instance.setScriptAnimationSpeed(0); instance.updateAnimation(1, &batch);
  CHECK(batch.empty());
}
} // namespace

void TestPreparedPlayLevels() {
  {
    PhysXWorld noGeometry;
    noGeometry.activateLevel(noGeometry.prepareLevel({}, {}));
    CHECK(!noGeometry.raycastLevel({0, 5, 0}, 10));
  }
  PhysXWorld physics;
  const std::vector<glm::vec3> floor{{-10,0,-10}, {-10,0,10}, {10,0,-10}};
  const std::vector<std::uint32_t> indices{0,1,2};
  physics.setLevelGeometry(floor, indices);
  physics.update({}, 0, false, false);
  const glm::vec3 ray{-2, 8, -2};
  const auto original = physics.raycastLevel(ray, 12);
  CHECK(original && std::abs(original->position.y) < .001f);
  auto upper = floor;
  for (auto& vertex : upper) vertex.y += 3;
  const auto saved = physics.prepareLevel(floor, indices);
  const auto target = physics.prepareLevel(upper, indices);
  const auto empty = physics.prepareLevel({}, {});
  CHECK(saved && target && empty && !physics.prepareLevel(upper, {0, 1, 3}));
  CHECK(physics.raycastLevel(ray, 12)->position == original->position);
  physics.activateLevel(target);
  const auto higher = physics.raycastLevel(ray, 12);
  CHECK(higher && std::abs(higher->position.y - 3) < .001f && higher->triangleIndex == 0);
  physics.clear();
  physics.activateLevel(target); // Same scene reload retains the prepared actor.
  CHECK(physics.raycastLevel(ray, 12)->position == higher->position);
  physics.activateLevel(empty);
  CHECK(!physics.raycastLevel(ray, 12));
  physics.activateLevel(saved);
  CHECK(physics.raycastLevel(ray, 12)->position == original->position);
  physics.setLevelGeometry(upper, indices); // Back in Edit: the legacy geometry path can replace the prepared actor.
  physics.update({}, 0, false, false);
  CHECK(physics.raycastLevel(ray, 12)->position == higher->position);
}

int main() {
  TestPreparedPlayLevels();
  VerifyRigidBodies();
  VerifyNavigationFollower();
  VerifyNavigationTurnClearance();
  VerifyNavigationClearance();
  VerifyModelVisibility();
  VerifyQueries();
  VerifyContacts();
  VerifyLayerCollisions();
  VerifyRuntimePhysicsPolicy();
  VerifyPhysicsWithGameplayClock();
  VerifyPhysicsSceneTransition();
  VerifyPersistentObjectEligibility();
  VerifyPersistentPhysics();
  VerifyAudio();
  VerifyPlaySceneAudio();
  VerifyPersistentAudio();
  VerifyAnimationTimeline();
  VerifyMixerAnimationMarkers();
  std::cout << "PhysX scripting tests passed\n";
}
