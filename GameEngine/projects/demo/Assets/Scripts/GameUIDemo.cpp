#include "ScriptBehaviour.h"
#include "ScriptModule.h"
#include <algorithm>

namespace {
using namespace scripting;
class GameUIDemo final : public ScriptBehaviour {
  UIId stamina, score, pause, over, resume, retry, showStamina, effectsVolume, effectsLabel, nameInput, hudStyle, pauseHelp;
  bool compactHUD = false;
  std::string playerName;
  int hp = 100, energy = 100, points = 0;
  void UpdateVolumeLabel(ScriptContext& ctx, float volume) {
    ctx.UI().SetUIText(effectsLabel, "Effects volume: " + std::to_string(int(volume * 100.f + 0.5f)) + "%");
  }
  void UpdateHUD(ScriptContext& ctx) {
    auto ui = ctx.UI();
    // HealthBar binds to this GameObject; StaminaBar demonstrates direct API writes.
    ctx.SetVariable("Health", hp);
    ctx.SetVariable("MaxHealth", 100);
    ui.SetUIProgressBarValue(stamina, float(energy));
    ui.SetUIText(score, "Score: " + std::to_string(points) + (playerName.empty() ? "" : " (" + playerName + ")") +
        (compactHUD ? "" : "   F2: Damage  F3: Sprint  F4: Pause"));
  }
public:
  void OnStart(ScriptContext& ctx) override {
    auto ui = ctx.UI();
    stamina = ui.Find("StaminaBar"); score = ui.Find("Score");
    pause = ui.Find("PauseMenu"); over = ui.Find("GameOverPanel");
    resume = ui.Find("Resume"); retry = ui.Find("Retry");
    ui.SubscribeButton(resume); ui.SubscribeButton(retry);
    showStamina = ui.Find("ShowStamina");
    ui.SubscribePointer(showStamina);
    if (ui.SubscribeValueChanged(showStamina))
      ui.SetUIVisible(stamina, ui.GetChecked(showStamina).value_or(true));
    effectsVolume = ui.Find("EffectsVolume"); effectsLabel = ui.Find("EffectsVolumeLabel");
    if (ui.SubscribeValueChanged(effectsVolume)) {
      if (const auto volume = ctx.Audio().GetAudioBusVolume(ScriptAudioBus::Effects))
        ui.SetSliderValue(effectsVolume, std::clamp(*volume, 0.f, 1.f));
      if (const auto value = ui.GetSliderValue(effectsVolume)) UpdateVolumeLabel(ctx, *value);
    }
    nameInput = ui.Find("PlayerName");
    ui.SubscribeSubmit(nameInput);
    hudStyle = ui.Find("HUDStyle");
    pauseHelp = ui.Find("PauseHelp");
    if (ui.SubscribeValueChanged(hudStyle)) compactHUD = ui.GetDropdownOption(hudStyle) == 1;
    ui.SetUIVisible(pause, false); ui.SetUIVisible(over, false);
    if (const auto icon = ctx.GetProperty<TextureAssetReference>("HudIconTexture"); icon && !icon->path.empty()) {
      if (!ui.SetImage(ui.Find("HudIcon"), *icon)) ctx.Debug().LogWarning("HUD icon texture is not available in the Play UI catalog.");
    }
    UpdateHUD(ctx);
  }
  void OnUpdate(ScriptContext& ctx, float) override {
    auto input = ctx.Input();
    if (input.IsKeyPressed(291)) { hp = std::max(0, hp - 25); UpdateHUD(ctx); }
    if (input.IsKeyPressed(292)) { energy = std::max(0, energy - 20); points += 10; UpdateHUD(ctx); }
    if (hp == 0) {
      ctx.UI().SetUIVisible(over, true);
      ctx.UI().SetFocus(retry);
      ctx.Time().PauseGame();
    } else if (input.IsKeyPressed(293)) {
      ctx.UI().SetUIVisible(pause, true);
      ctx.UI().SetScrollY(pauseHelp, 0.f);
      ctx.UI().SetFocus(showStamina);
      ctx.Time().PauseGame();
    }
  }
  void OnEvent(ScriptContext& ctx, const ScriptEvent& event) override {
    if (!event.ui) return;
    if (event.ui == hudStyle && event.name == UIValueChanged) {
      if (const auto index = event.GetValue<int>()) { compactHUD = *index == 1; UpdateHUD(ctx); }
      return;
    }
    if (event.ui == nameInput && event.name == UISubmit) {
      if (const auto text = event.GetValue<std::string>()) {
        playerName = *text;
        UpdateHUD(ctx);
      }
      return;
    }
    if (event.ui == showStamina && (event.name == UIPointerEnter || event.name == UIPointerExit)) {
      ctx.UI().SetUIText(showStamina, event.name == UIPointerEnter ? "Show stamina (toggle HUD)" : "Show stamina");
      return;
    }
    if (event.name == UIValueChanged && event.ui == showStamina) {
      if (const auto checked = event.GetValue<bool>()) ctx.UI().SetUIVisible(stamina, *checked);
      return;
    }
    if (event.name == UIValueChanged && event.ui == effectsVolume) {
      if (const auto value = event.GetValue<float>()) {
        ctx.Audio().SetAudioBusVolume(ScriptAudioBus::Effects, *value);
        UpdateVolumeLabel(ctx, *value);
      }
      return;
    }
    if (event.name != UIButtonClick) return;
    if (event.ui == retry) { hp = energy = 100; points = 0; UpdateHUD(ctx); ctx.UI().SetUIVisible(over, false); }
    else if (event.ui == resume) ctx.UI().SetUIVisible(pause, false);
    else return;
    ctx.Time().ResumeGame();
  }
};
}
GAMEENGINE_SCRIPT(GameUIDemo, GameUIDemo, "Example.GameUIDemo", "Game UI Demo",
    scripting::ScriptPropertyList{{SCRIPT_PROPERTY(scripting::TextureAssetReference, HudIconTexture, scripting::TextureAssetReference{})}})
