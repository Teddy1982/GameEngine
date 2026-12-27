#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
/// Attach to a trigger; forwards entry of the requested tag as a gameplay event.
class TriggerRelay final : public scripting::ScriptBehaviour {
public:
  void OnTriggerEnter(scripting::ScriptContext& context, const scripting::ScriptTrigger& trigger) override {
    if (!trigger.selfIsTrigger || !trigger.other) return;
    const auto tag = context.GetProperty<std::string>("RequiredTag");
    const auto event = context.GetProperty<std::string>("EventName");
    if (tag && event && (tag->empty() || context.GameObject().CompareTag(trigger.other, *tag)))
      context.Events().Send(trigger.other, *event);
  }
};
}
GAMEENGINE_SCRIPT(TriggerRelay, TriggerRelay, "Example.TriggerRelay", "Trigger Relay",
    {{"RequiredTag", std::string("Player")}, {"EventName", std::string("EnteredZone")}})
