#include "TEST.h"
#include "ScriptModule.h"

void Script_TEST::OnStart(scripting::ScriptContext& context) {
}

void Script_TEST::OnUpdate(scripting::ScriptContext& context, float deltaTime) {}
void Script_TEST::OnFixedUpdate(scripting::ScriptContext& /*context*/, float /*deltaTime*/) {}
void Script_TEST::OnDestroy(scripting::ScriptContext& /*context*/) {}

GAMEENGINE_SCRIPT(TEST, Script_TEST, "TEST", "TEST")
