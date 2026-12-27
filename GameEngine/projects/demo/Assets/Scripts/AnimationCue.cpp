#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
class DemoAnimationCue final : public scripting::ScriptBehaviour {
public:
  void OnEvent(scripting::ScriptContext& ctx, const scripting::ScriptEvent& e) override {
    if (e.name != "EnteredZone") return;
    const auto name = ctx.GetProperty<std::string>("Clip").value_or("");
    const auto api = ctx.Animation();
    const bool started = name.empty() ? api.Play(0u, false) : api.Play(name, false);
    if (!started) ctx.Log("Could not play the configured skeletal clip.");
  }
  void OnAnimationEvent(scripting::ScriptContext& ctx, const scripting::ScriptAnimationEvent& e) override {
    if (e.finished) ctx.Events().Emit("DemoClipFinished", e.clipName);
    else if (e.name == "Footstep") ctx.Audio().Emit("footstep");
  }
};
}
GAMEENGINE_SCRIPT(DemoAnimationCue, DemoAnimationCue, "Example.AnimationCue", "Animation Cue", {{"Clip", std::string{}}})
