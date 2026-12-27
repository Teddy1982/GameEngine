#include "Healthcheck.h"
#include "ScriptModule.h"

void Script_Healthcheck::OnStart(scripting::ScriptContext& /*context*/) {}
void Script_Healthcheck::OnUpdate(scripting::ScriptContext& context, float deltaTime) {
  auto health = context.GetVariable<int>("Health");
  if (health.has_value() && *health > 0) {
    const int next = *health - 1;
    if (context.SetVariable("Health", next) && next == 0) {
      context.Log("HEALTH <= 0");
    }
  }
}
void Script_Healthcheck::OnFixedUpdate(scripting::ScriptContext& /*context*/, float /*deltaTime*/) {}
void Script_Healthcheck::OnDestroy(scripting::ScriptContext& /*context*/) {}

GAMEENGINE_SCRIPT(Healthcheck, Script_Healthcheck, "Healthcheck", "Healthcheck")
