# Rendering API: Play environment

`context.Rendering()` is available during a live script callback. Set the scene's optional visual overrides without changing the saved editor scene:

```cpp
context.Rendering().SetEnvironmentOverrides({
    .fogDensity = 0.025f,
    .mainLightColor = glm::vec3(0.65f, 0.75f, 1.0f),
    .mainLightIntensity = 0.7f,
    .skyboxVisible = false,
    .fogEnabled = true,
    .fogColor = glm::vec3(0.1f, 0.2f, 0.3f),
    .ambientLight = glm::vec3(0.06f, 0.08f, 0.12f),
});
```

| Field | Accepted values |
|---|---|
| `fogDensity` | Finite `0` to `0.1`. Omitted uses the authored density. |
| `fogEnabled` | `false` suppresses fog without discarding its density or color. `true` and unset both use the selected density; a density of zero still means no fog. |
| `fogColor` | Linear RGB, each finite channel `0` to `1`. Omitted derives fog color from the effective main-light RGB as before. |
| `ambientLight` | Linear RGB, each finite channel `0` to `1`. Replaces only the ambient contribution; black disables that contribution. Omitted derives it from the effective main light as before. |
| `mainLightColor` | Linear RGB, each finite channel `0` to `1`. |
| `mainLightIntensity` | Finite `0` to `1`. |
| `skyboxVisible` | `false` hides it; `true` draws only an already loaded skybox in perspective view. |

`SetEnvironmentOverrides` replaces the entire set: omitted fields use the renderer's normal values. An invalid field rejects the entire write. `GetEnvironmentOverrides` returns the override set, not the effective renderer values. `ClearEnvironmentOverrides` restores normal rendering. All scripts in the same Play scene share the set; the last successful write wins. A successful scene switch, reload or Stop clears it; a failed scene switch does not. Writes during scene teardown, from inactive or pending-destroy actors, and via expired callback views are rejected.

The renderer applies these values after time-of-day color/intensity calculation without changing the clock or light direction. No resource is loaded or replaced. Attach **Structured Properties** in `demo` and enable `PreviewLighting` to tint the main light using `Color`.

For a manual check, enable `PreviewAtmosphere` on **Structured Properties** in `demo`: it applies fog using `Color` and a cool ambient light. The overrides affect Assimp levels and models, not the skybox, debug overlays or UI. Fog retains the existing distance equation and blending behavior. This is not a full-frame exposure control.

## Point lights

`pointLights` optionally replaces the entire authored list for the current Play scene. An unset optional uses the editor lights; an explicitly empty vector turns off all point lights without turning off the main light. Up to `MaxScriptPointLights` (32) are accepted. Each light has a finite world-space `position`, linear RGB `color` in `[0,1]`, finite nonnegative `intensity`, and finite `range` of at least `0.01`. One invalid light rejects the entire write.

```cpp
if (auto environment = context.Rendering().GetEnvironmentOverrides()) {
    environment->pointLights = std::vector<scripting::ScriptPointLight>{
        {.position = context.GetActorLocation() + glm::vec3(0, 2, 0),
         .color = glm::vec3(1.0f, 0.6f, 0.25f), .intensity = 0.8f, .range = 6.0f}
    };
    context.Rendering().SetEnvironmentOverrides(*environment);
}
```

Call `pointLights.reset()` on the copied override set and write it back to restore just the editor lights. These are world-space values, not attached to an actor. A moving light needs an updated position from the script. In **Structured Properties**, enable `PreviewPointLight` to place a colored light above `Anchor` (or above the script object when no anchor resolves).

## Model visibility

```cpp
const auto id = context.GameObject().FindGameObject("Hologram");
if (id && context.Rendering().SetVisible(id, false)) {
    // The model is hidden, but its collider and scripts still work.
}
```

| Method | Result |
|---|---|
| `SetVisible(GameObjectId id, bool visible)` | Changes one instance's draw flag, not the shared model. Returns `true` on success; `false` for invalid, stale or pending-destroy handles, unavailable models, or unusable callback views. |
| `IsVisible(GameObjectId id)` | Reads the draw flag. Returns `false` for a hidden model or an invalid/unavailable target or callback. It is not a camera-frustum, occlusion, or activity query. |

Both calls require a live Play callback on its own thread. Inactive targets can have their draw flag set by an active script; changing it does not activate them. The flag is readable immediately and is used when the renderer records the next model draws. Physics, audio, animation, hierarchy, and debug overlays are independent. Clones and new scene objects default to visible; teardown restores the default without writing any scene or asset files. In the demo, attach **Structured Properties**, assign `Anchor`, and enable `HideAnchorModel` to see the effect on another object.

The static, skinned, and morph draws preserve original buffer indices (`firstInstance`); hiding a model doesn't skip its animation work or allocate Vulkan resources.

### Manual Vulkan check

In `demo`, place at least three instances of the same model and another instance from a later model group. Set the middle instance as the demo script's `Anchor`. Verify it alone disappears in Play and returns on Stop. Repeat with a skinned model and a morph-animated model: the visible neighbors and later model group should preserve their own transforms, poses and morphs. Also test hiding every instance in one group. For a physics-enabled anchor, check that its collider still answers queries while hidden. These checks complement the headless tests; they were not run as part of this checkpoint.

## Material color tint

```cpp
const auto self = context.Self();
const auto rendering = context.Rendering();
rendering.SetMaterialColor(self, {1.0f, 0.3f, 0.3f});
// Later, restore the imported appearance:
rendering.SetMaterialColor(self, glm::vec3(1.0f));
```

| Method | Result |
|---|---|
| `SetMaterialColor(GameObjectId id, glm::vec3 tint)` | Sets a linear RGB multiplier for all rendered meshes of one model instance. Each channel must be finite and in `[0,1]`. Returns `false` without changing the prior tint if the input, handle, model or callback is invalid. |
| `GetMaterialColor(GameObjectId id)` | Returns the current multiplier (white by default), or an empty optional if the handle, model or callback is unavailable. It does not read the texture or imported base color. |

This works in a live Play callback on its own thread and follows the same handle and teardown rules as model visibility. It multiplies the imported diffuse appearance, not alpha, and does not replace materials or textures. Reusing the per-instance storage buffer keeps tint, transform and picking data associated with the same model instance without allocating resources per tint change. New instances start white, and no asset, prefab or scene data is saved by either API call. PBR parameters, material/texture assignment, opacity and shadow control are not implemented.

For a manual check, enable `PreviewMaterialTint` on **Structured Properties** and set its `Color` property. It tints `Anchor` if assigned, otherwise the script's object. Leave `HideAnchorModel` off. With two instances of the same model, only the target should change color in Play; verify that both look the same again after Stop. Repeat with skinned and morph meshes, including a static model in an earlier draw group. Interactive Vulkan acceptance is still open.

`Rendering().IsVisible(id)` reports the per-instance flag, not effective screen visibility. For the latter, model submission also requires a matching [Play camera layer mask](CameraAPI.md#model-visibility-by-layer). These two filters are independent and neither changes gameplay activity.

Rebuild script DLLs for the [current ABI](ScriptingAPI.md#abi-and-lifetime). Deploy the Engine and updated Assimp SPIR-V files together so the per-instance and scene uniform data are interpreted correctly. Regenerate shaders with `shader/build-assimp-lighting.ps1` when needed.
