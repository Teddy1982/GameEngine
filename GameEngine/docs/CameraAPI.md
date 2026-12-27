# Play camera API

`context.Camera()` controls cameras copied at Play Start. The inspector, scene YAML, selected editor camera and Undo continue using the authored cameras. Stop discards the runtime copies. `FindCamera(name)` returns the first exact authored name; `GetActiveCamera()` and `SetActiveCamera(id)` use session-local handles, invalid after Stop. The initial selection comes from the editor, and the engine's camera keys select only the Play copy while playing.

```cpp
void Example::OnStart(scripting::ScriptContext& ctx) {
    auto camera = ctx.Camera();
    if (!camera.SetActiveCamera(camera.FindCamera("FreeCam"))) return;
    camera.SetCameraType(scripting::ScriptCameraType::ThirdPerson);
    camera.SetCameraTarget(ctx.Self());
    camera.SetCameraDistance(8.0f);
    camera.SetCameraOffset({0, 2, 0});
}
```

- `GetState()` includes position, yaw/pitch, FOV, orbit distance, offset, mode and orthographic status. `GetCameraPosition`, `GetCameraRotation` and `GetCameraFOV` read the same active camera. Follow pose is recalculated by the renderer after script callbacks.
- `SetCameraPosition` applies to free and stationary modes (including stationary-following). `SetCameraRotation` uses yaw and pitch in degrees, with pitch in `[-89, 89]`. It is rejected in stationary-following and bone-locked first person, where the target determines orientation.
- `SetCameraTarget(id)` sets an explicit live target; an empty ID clears the target. An explicit target that is removed or deactivated is not silently replaced by the controlled character; a deactivated target may resume if reactivated. With no override, existing controlled-character follow takes precedence over the authored target.
- `SetCameraDistance` applies to third person. `SetCameraOffset` is a world-space offset for orbit/follow and bone-local for first person (model-local for a target without a bone attachment). `SetCameraFOV` applies only to perspective cameras and rounds to the nearest authored degree. Orthographic cameras retain their authored zoom scale.
- `WorldToScreen` and `ScreenToWorldRay` use the last prepared Play view and the same projection as the Vulkan renderer, not changes made later in the current callback. Positions are framebuffer pixels measured from the window's top-left, not logical GLFW units on a scaled display. Points outside the depth range return empty; offscreen X/Y may be returned. Rays start on the near plane and have normalized directions. No results before the first rendered sample or with a zero-size viewport.

Attach **Third Person Camera** in `demo` to the follow target, and set `CameraName` if using a camera other than `FreeCam`. The headless tests verify camera copy isolation, live target handling, session IDs, projection/unprojection and the real demo DLL. The first-person GPU bone path and high-DPI behavior were not interactively tested. Runtime projection edits and camera creation are not supported.

## Camera transitions and shake

```cpp
void Example::OnEvent(scripting::ScriptContext& ctx, const scripting::ScriptEvent& event) {
    const auto camera = ctx.Camera();
    if (event.name == "StartCutscene") {
        camera.BlendToCamera(camera.FindCamera("CinematicCam"), 1.0f);
    } else if (event.name == "Impact") {
        camera.ShakeCamera(0.2f, 0.35f);
    }
}
```

- `BlendToCamera(id, duration)` switches the active ID and controller immediately. The rendered view blends from the last displayed pose **without shake** (or the current controller pose before the first frame). A new blend can interrupt an old one without jumping back to its source. The destination keeps following its target; position and lens use eased interpolation and orientation uses shortest-arc quaternion interpolation. A positive duration up to 60 scaled seconds requires matching projection types. Zero cuts immediately, including between perspective and orthographic cameras. Unknown or stale IDs and invalid durations return `false` without changing presentation state.
- `ShakeCamera(intensity, duration)` replaces the current shake. Intensity is an upper bound on the camera-local translation in world units (`0..10`); it decays to zero over `0..60` scaled seconds. Either argument zero cancels the effect. Invalid values or no active Play camera return `false`. A shake can run during a blend; it does not accumulate or change the authored or Play controller pose.
- Effects use the scaled Play clock and do not advance while paused. An immediate selection (`SetActiveCamera`, camera keys or a zero-duration blend) clears both effects. Scene replacement and Stop clear effects and the projection sample. Camera state getters, gameplay movement and the audio listener still use the destination controller rather than a shaken/interpolated pose. Projection queries and debug labels use the composed view from the last rendered sample, including shake.
- Call these APIs on the game thread in a valid script callback. They hold only scene-local values, not script or Vulkan resources. The demo component **Camera Transition** needs a second authored camera named `CinematicCam` (or change `CameraName`), with the same projection type as the start camera. It blends and shakes once at Play Start. Headless tests cover interruption, live follow, both lens types, invalid inputs, time and scene reset, projection and a call through the real demo DLL. Interactive Vulkan verification remains open.

## Model visibility by layer

```cpp
using scripting::LayerBit;
auto camera = context.Camera();
const auto cinematic = camera.FindCamera("CinematicCam");
if (camera.SetVisibilityMask(cinematic, LayerBit(0) | LayerBit(31))) {
    camera.BlendToCamera(cinematic, 1.0f);
}
```

- `SetVisibilityMask(mask)` applies to the active Play camera. `SetVisibilityMask(cameraId, mask)` edits a specific Play camera without activating it. Both return `false` without changing the mask if the camera or callback is unavailable. The ID overload also rejects empty and stale handles. Use `LayerBit(slot)` (`0..31`), bitwise OR to combine slots, `0` to hide all GameObject models or `AllGameplayLayers` to restore all bits.
- `GetVisibilityMask()` returns the active camera's mask, or an empty optional outside a live callback or without an active camera. `GetState()` includes the same mask. Call on the game thread in a valid script callback. Play entry and scene replacement (including reload) start with the authored defaults. Stop discards script overrides. The script calls never modify YAML or editor cameras.
- A model is submitted only if its existing `Rendering().SetVisible` draw flag is on and its layer bit matches the camera. `GameObject().SetLayer` takes effect after the normal deferred command flush. Camera cuts and blends use the destination camera mask immediately for the next draw; they do not fade between sets of models. Static, skinned and morph meshes keep their original buffer indices. Hidden models still animate, simulate, receive events and use audio. Level meshes, skybox, UI, debug drawing and editor picking are not layer-filtered.

**Authoring:** In Edit mode select a camera, then open **Inspector → Camera: Play Model Layers**. Toggle any of the 32 slots or use **All Layers** / **No Layers**. Each edit is undoable and marks the scene dirty. Names from Project Settings are labels only: renaming does not change the stored bits. The editor view stays unfiltered, even for the selected camera. To change the same feature during Play, use the scripting methods above.

The optional `play-visibility-mask` camera property works in `.acfg` and `Assets/Scenes/*.scene.yml`. It is an unsigned 32-bit mask (for example `2147483648` for only layer 31); `0` hides all model layers. Older files and invalid values use all layers; invalid values log a warning. Saving the all-layer default omits the field.

**Demo:** `VisibleLayer` defaults to `-1` (leave the destination mask unchanged); values `0..31` select one layer. Other values log a warning.

**Manual check:** Load two visible models on layers `0` and `31` and create `CinematicCam`. In the Inspector, leave only layer `31` enabled for that camera. Undo and redo, then save and reopen the `.acfg`. Both objects should still show in Edit; in Play, `CinematicCam` should show only the layer-31 model and switching back to the unmasked camera should reveal both. Optionally add **Camera Transition** with **VisibleLayer** set to `0` to override the destination, then verify the saved layer-31 selection remains after Stop. Headless tests verify both YAML writers, legacy and malformed defaults, camera history, Play isolation, masks and instance indices; interactive Vulkan/Inspector acceptance remains open. The authoring extension does not change ABI 52.
