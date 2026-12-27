#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
/// Attach to a GameObject with a declared int variable named Health.
class EventHealth final : public scripting::ScriptBehaviour {
public:
  void OnEvent(scripting::ScriptContext& context, const scripting::ScriptEvent& event) override {
    if (event.name != "TakeDamage") return;
    const auto damage = event.GetValue<int>();
    const auto health = context.GetVariable<int>("Health");
    if (!damage || !health || *damage <= 0 || *health <= 0) return;
    const int next = *damage >= *health ? 0 : *health - *damage;
    if (context.SetVariable("Health", next) && next == 0) context.Events().Emit("ActorDied");
  }
};
}
GAMEENGINE_SCRIPT(EventHealth, EventHealth, "Example.EventHealth", "Event Health")
