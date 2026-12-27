#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
class ActionJump final : public scripting::ScriptBehaviour {
public:
  void OnFixedUpdate(scripting::ScriptContext& context, float) override {
    if (!context.Input().IsActionPressed("Jump")) return;
    auto physics = context.Physics();
    if (physics.IsGrounded()) physics.AddImpulse({0, context.GetProperty<float>("Impulse").value_or(5.0f), 0});
  }
};
}
GAMEENGINE_SCRIPT(ActionJump, ActionJump, "Example.ActionJump", "Action Jump", {{"Impulse", 5.0f}})
