#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
class TimedPrefabSpawner final : public scripting::ScriptBehaviour {
public:
  void OnStart(scripting::ScriptContext& context) override {
    const auto interval = context.GetProperty<float>("Interval").value_or(5.0f);
    if (!context.Timer().SetTimer("SpawnTarget", interval, true)) context.Log("Invalid spawn interval.");
  }
  void OnTimer(scripting::ScriptContext& context, std::string_view name) override {
    if (name != "SpawnTarget") return;
    if (context.Exists(mLastTarget)) return;
    const auto transform = context.Transform();
    mLastTarget = context.Instantiate("Target.prefab", transform.GetPosition() + transform.GetForward() * 2.0f);
  }
private:
  scripting::GameObjectId mLastTarget;
};
}
GAMEENGINE_SCRIPT(TimedPrefabSpawner, TimedPrefabSpawner, "Example.TimedPrefabSpawner", "Timed Prefab Spawner", {{"Interval", 5.0f}})
