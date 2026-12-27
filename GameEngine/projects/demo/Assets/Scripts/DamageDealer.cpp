#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
/// In Play, press G to send integer damage to the first GameObject tagged Target.
class DamageDealer final : public scripting::ScriptBehaviour {
public:
  void OnUpdate(scripting::ScriptContext& context, float) override {
    constexpr int KeyG = 71; // GLFW key code; no GLFW or engine dependency.
    if (!context.Input().IsKeyPressed(KeyG)) return;
    const auto target = context.GameObject().FindGameObjectWithTag("Target");
    if (target) context.Events().Send(target, "TakeDamage", 25);
  }
};
}
GAMEENGINE_SCRIPT(DamageDealer, DamageDealer, "Example.DamageDealer", "Damage Dealer")
