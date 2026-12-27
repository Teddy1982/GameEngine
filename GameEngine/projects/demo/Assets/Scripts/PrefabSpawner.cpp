#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
/// In Play, press P to place the demo target two units ahead of this object.
class PrefabSpawner final : public scripting::ScriptBehaviour {
public:
  void OnUpdate(scripting::ScriptContext& context, float) override {
    if (mPending) {
      if (!context.Exists(mPending)) context.Debug().Log("Could not spawn the configured asset. Load its model before Play.");
      mPending = {};
    }
    constexpr int KeyP = 80; // GLFW key code; no GLFW or engine dependency.
    if (!context.Input().IsKeyPressed(KeyP)) return;
    const auto transform = context.Transform();
    const auto at = transform.GetPosition() + transform.GetForward() * 2.0f;
    const auto model = context.GetProperty<scripting::ModelAssetReference>("ModelOverride").value_or(scripting::ModelAssetReference{});
    const auto scene = context.Scene();
    mPending = model.path.empty()
        ? scene.Instantiate(context.GetProperty<scripting::PrefabReference>("Prefab").value_or(scripting::PrefabReference{}), at)
        : scene.Spawn(model, at);
  }
private:
  scripting::GameObjectId mPending;
};
}
GAMEENGINE_SCRIPT(PrefabSpawner, PrefabSpawner, "Example.PrefabSpawner", "Prefab Spawner",
    scripting::ScriptPropertyList{{
        SCRIPT_PROPERTY(scripting::PrefabReference, Prefab, (scripting::PrefabReference{"Target.prefab"})),
        SCRIPT_PROPERTY(scripting::ModelAssetReference, ModelOverride, scripting::ModelAssetReference{})}})
