#include "ScriptModule.h"

namespace {

class RotateActor final : public scripting::ScriptComponent {
public:
  void Tick(scripting::ScriptContext& context, float deltaSeconds) override {
    if (!context.GetVariable<bool>("RotateEnabled").value_or(true)) return;
    auto rotation = context.GetActorRotation();
    const float speed = context.GetVariable<float>("RotationSpeed").value_or(
        context.GetProperty<float>("DegreesPerSecond").value_or(45.0f));
    rotation.y = std::fmod(rotation.y + speed * deltaSeconds, 360.0f);
    if (!context.SetActorRotation(rotation) && !mWarned) {
      context.Log("Rotation was rejected (for example, PhysX controls this object).");
      mWarned = true;
    }
  }

private:
  bool mWarned = false;
};

} // namespace

GAMEENGINE_SCRIPT(RotateActor, RotateActor, "Example.RotateActor", "Rotate Actor", {{"DegreesPerSecond", 45.0f}})
