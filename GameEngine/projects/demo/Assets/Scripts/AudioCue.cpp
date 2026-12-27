#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
class DemoAudioCue final : public scripting::ScriptBehaviour {
public:
  void OnEvent(scripting::ScriptContext& ctx, const scripting::ScriptEvent& event) override {
    if (event.name != "EnteredZone") return;
    auto audio = ctx.Audio();
    const auto asset = ctx.GetProperty<std::string>("Cue").value_or("Audio/Sounds/Fantozzi-SandL1.wav");
    const auto typed = ctx.GetProperty<scripting::AudioAssetReference>("CueAsset").value_or(scripting::AudioAssetReference{});
    const bool queued = typed.path.empty() ? audio.PlayAtLocation(asset, ctx.GetActorLocation()) :
        audio.PlayAtLocation(typed, ctx.GetActorLocation());
    if (!queued) ctx.Log("Could not queue the configured cue.");
  }
};
}
GAMEENGINE_SCRIPT(DemoAudioCue, DemoAudioCue, "Example.AudioCue", "Audio Cue", {{"Cue", std::string("Audio/Sounds/Fantozzi-SandL1.wav")}, {"CueAsset", scripting::AudioAssetReference{}}})
