#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
class DebugShapeDemo final : public scripting::ScriptBehaviour {
public:
  void OnStart(scripting::ScriptContext& context) override {
    auto debug = context.Debug();
    debug.LogInfo("Enable View > Script Debug > Draw in Play in the editor to see the overlay.");
    const bool preview = context.GetProperty<bool>("PreviewNavigation").value_or(false);
    const bool follow = context.GetProperty<bool>("FollowNavigation").value_or(false);
    if (!preview && !follow) return;
    const auto destination = context.GetProperty<glm::vec3>("NavigationDestination").value_or(glm::vec3(0));
    auto navigation = context.Navigation();
    if (follow) {
      if (!navigation.SetNavigationEnabled(true)) { debug.LogWarning("Navigation needs a supported kinematic collider."); return; }
      const float acceleration = context.GetProperty<float>("NavigationAccelerationOverride").value_or(-1.0f);
      if (acceleration != -1.0f && !navigation.SetAcceleration(acceleration)) {
        navigation.SetNavigationEnabled(false);
        debug.LogWarning("Navigation acceleration must be 0 or between 1 and 100.");
        return;
      }
      const float deceleration = context.GetProperty<float>("NavigationDecelerationOverride").value_or(-1.0f);
      if (deceleration != -1.0f && !navigation.SetDeceleration(deceleration)) {
        navigation.SetNavigationEnabled(false);
        debug.LogWarning("Navigation deceleration must be 0 or between 1 and 100.");
        return;
      }
      const float turn = context.GetProperty<float>("NavigationTurnSpeedOverride").value_or(-1.0f);
      if (turn != -1.0f && !navigation.SetTurnSpeed(turn)) {
        navigation.SetNavigationEnabled(false);
        debug.LogWarning("Navigation turning requires one upright box, sphere or capsule with no extra shapes.");
        return;
      }
      if (context.GetProperty<bool>("ReplanNavigationOnBlock").value_or(false) && !navigation.SetReplanOnBlock(true)) {
        navigation.SetNavigationEnabled(false);
        debug.LogWarning("Navigation replanning requires a ground graph.");
        return;
      }
      const float retry = context.GetProperty<float>("NavigationReplanInterval").value_or(0.0f);
      if (retry != 0 && !navigation.SetReplanInterval(retry)) {
        navigation.SetNavigationEnabled(false);
        debug.LogWarning("Periodic replanning requires a ground graph and an interval from 0.25 to 10 seconds.");
        return;
      }
      const float lookahead = context.GetProperty<float>("NavigationObstacleLookahead").value_or(0.0f);
      if (lookahead != 0 && !navigation.SetObstacleLookahead(lookahead)) {
        navigation.SetNavigationEnabled(false);
        debug.LogWarning("Obstacle lookahead must be 0 or between 0.25 and 4 world units.");
        return;
      }
      if (context.GetProperty<bool>("NavigationLocalDetours").value_or(false) && !navigation.SetLocalDetours(true)) {
        navigation.SetNavigationEnabled(false);
        debug.LogWarning("Local detours require a ground graph.");
        return;
      }
      if (context.GetProperty<bool>("NavigationProactiveDetours").value_or(false) && !navigation.SetProactiveDetours(true)) {
        navigation.SetNavigationEnabled(false);
        debug.LogWarning("Proactive detours require a ground graph.");
        return;
      }
      const bool requireClear = context.GetProperty<bool>("RequireClearNavigation").value_or(false);
      const bool tryAlternate = context.GetProperty<bool>("TryAlternateNavigation").value_or(false);
      const bool accepted = tryAlternate ? navigation.SetAlternateDestination(destination) :
          requireClear ? navigation.SetClearDestination(destination) : navigation.SetDestination(destination);
      if (!accepted) {
        navigation.SetNavigationEnabled(false);
        debug.LogWarning("No usable ground path between the configured positions.");
        return;
      }
    }
    if (!preview) return;
    const auto path = follow ? navigation.GetCurrentPath() : navigation.FindPath(context.GetActorLocation(), destination);
    if (path.empty()) { debug.LogWarning("No ground path between the configured positions."); return; }
    const auto offset = glm::vec3(0, 0.05f, 0);
    const auto style = scripting::ScriptDebugStyle{.color={0.25f,1,0.8f}, .duration=5,
        .category=scripting::ScriptDebugCategory::Navigation};
    if (path.size() == 1) debug.DrawPoint(path.front() + offset, style);
    for (std::size_t i = 1; i < path.size(); ++i)
      debug.DrawLine(path[i - 1] + offset, path[i] + offset, style);
  }
  void OnUpdate(scripting::ScriptContext& context, float) override {
    const auto at = context.GetActorLocation();
    const auto forward = context.Transform().GetForward();
    auto debug = context.Debug();
    debug.DrawText(at + glm::vec3(0, 2.2f, 0), "Debug Shape Demo", {1.0f, 0.9f, 0.4f});
    debug.DrawArrow(at + glm::vec3(0, 1, 0), at + glm::vec3(0, 1, 0) + forward * 2.0f,
                    {0.2f, 1.0f, 0.3f});
    debug.DrawCapsule(at + glm::vec3(0, 1, 0), 0.5f, 2.0f,
        scripting::ScriptDebugStyle{.color={0.3f, 0.8f, 1.0f}, .depthTest=false,
                                    .category=scripting::ScriptDebugCategory::Physics});
  }
};
}
GAMEENGINE_SCRIPT(DebugShapeDemo, DebugShapeDemo, "Example.DebugShapeDemo", "Debug Shape Demo",
    scripting::ScriptPropertyList{{SCRIPT_PROPERTY(bool, PreviewNavigation, false),
        SCRIPT_PROPERTY(bool, FollowNavigation, false),
        SCRIPT_PROPERTY(bool, RequireClearNavigation, false),
        SCRIPT_PROPERTY(bool, TryAlternateNavigation, false),
        SCRIPT_PROPERTY(bool, ReplanNavigationOnBlock, false),
        SCRIPT_PROPERTY(float, NavigationReplanInterval, 0.0f),
        SCRIPT_PROPERTY(float, NavigationObstacleLookahead, 0.0f),
        SCRIPT_PROPERTY(bool, NavigationLocalDetours, false),
        SCRIPT_PROPERTY(bool, NavigationProactiveDetours, false),
        SCRIPT_PROPERTY(float, NavigationAccelerationOverride, -1.0f),
        SCRIPT_PROPERTY(float, NavigationDecelerationOverride, -1.0f),
        SCRIPT_PROPERTY(float, NavigationTurnSpeedOverride, -1.0f),
        SCRIPT_PROPERTY(glm::vec3, NavigationDestination, glm::vec3(0))}})
