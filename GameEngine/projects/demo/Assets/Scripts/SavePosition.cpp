#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
class DemoSavePosition final : public scripting::ScriptBehaviour {
public:
  void OnUpdate(scripting::ScriptContext& context, float) override {
    const auto slot = context.GetProperty<std::string>("Slot").value_or("DemoPosition");
    const auto input = context.Input();
    auto data = context.SaveData();
    if (input.IsActionPressed("SavePosition")) {
      if (!data.Set("DemoPosition", context.GetActorLocation()) || !data.Save(slot)) context.Log("Could not save position.");
    }
    if (input.IsActionPressed("LoadPosition")) {
      if (!data.Load(slot)) { context.Log("No valid position save."); return; }
      if (const auto position = data.Get<glm::vec3>("DemoPosition")) {
        if (!context.Physics().Teleport(*position) && !context.Transform().SetPosition(*position))
          context.Log("Could not restore position on this object.");
      }
    }
  }
};
}
GAMEENGINE_SCRIPT(DemoSavePosition, DemoSavePosition, "Example.SavePosition", "Save Position", {{"Slot", std::string("DemoPosition")}})
