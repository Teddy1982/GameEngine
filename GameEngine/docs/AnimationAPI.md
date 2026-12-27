# Gameplay animation API

`context.Animation()` controls the current object's skeletal animation on the game thread. The engine retains the existing numeric `Play(clipIndex, loop)`, `GetState()`, `SetSpeed` and `SetPaused` APIs. Explicit playback owns the pose until Play Stop, which restores authored state. The idle/walk/run/action mixer still drives objects without an explicit clip.

| Method | Contract |
|---|---|
| `Play(name[, loop])` / `PlayAnimation(name[, loop])` | Exact imported clip name; the first occurrence wins on duplicate names. Defaults to looping. Returns false if the clip/model is unavailable or has no usable skeletal timeline. The numeric overload still works. |
| `Pause()`, `Resume()`, `Stop()` | Pause or resume advancement. `Stop()` preserves the current pose, as before. Resume does not restart a finished one-shot. |
| `SetSpeed(multiplier)` | Finite `0..100`; zero freezes the timeline. |
| `GetCurrentAnimation()` | Optional detail: name, index, seconds, duration, explicit/playing/looping flags. For the legacy mixer this describes its dominant clip. During an explicit crossfade it describes the destination. |
| `GetAnimationDuration(name)` / `GetAnimationProgress()` | Optional seconds / normalized progress in `0..1`. Duration is Assimp ticks divided by the imported tick rate (25 if unspecified). |
| `IsAnimationPlaying(name)` | True if the current clip's name matches and it advances. A completed one-shot, paused clip, or zero speed does not count. |
| `SetAnimationTime(seconds)` | Explicit playback only. Seek within `0..duration` without emitting skipped markers. A loop's exact end maps to its start. Seek backwards to replay a finished clip. |
| `CrossFadeAnimation(name, duration[, loop])` | Blend from a frozen explicit source pose to the advancing destination via the existing two GPU blend channels. Duration `0.001..60` seconds in scaled animation time (affected by `SetSpeed`). A new crossfade while another is active, or from the legacy mixer, is rejected. `Play` can interrupt it immediately. Only the destination produces events. |

## Gameplay markers

In the instance Inspector's audio/animation section, open **Gameplay Animation Events**. Choose a clip, a normalized phase from `0` to `1`, and a case-sensitive identifier up to 96 bytes. Markers are per instance and use the same Undo/Redo path as other instance settings. They are stored separately from **Animation Audio Events** so old scenes never gain gameplay callbacks implicitly.

```cpp
void Example::OnAnimationEvent(scripting::ScriptContext& ctx,
                               const scripting::ScriptAnimationEvent& e) {
    if (e.name == "Footstep") ctx.Audio().Emit("footstep");
    if (e.finished) ctx.Events().Emit("ActionFinished", e.clipName);
}
```

By default, markers work for clips started explicitly by a script, including by index. The engine samples the crossed interval, including a loop wrap and phase zero at clip start. It delivers each authored marker at most once per update, in crossing order, even after several loops in a slow frame. A non-looping clip reports `AnimationFinished` automatically once on natural completion, after its end markers; that name is reserved. The payload includes the clip index/name, phase, seconds and completion flag. Up to 64 markers per instance and 4096 queued notifications per frame are supported. Reports are a snapshot: changing the animation in one callback does not change the remaining reports from the completed sample. All callbacks occur after physics, gameplay events, and timers, outside renderer iteration. Inactive, destroyed and failed receivers are skipped; global gameplay pause freezes the timeline. Do not bind the same sound separately to both an audio marker and a gameplay marker unless two sounds are intended.

**Include Mixer** lets an individual marker also fire from the legacy idle/walk/run and action mixer. Old scenes keep the previous behavior unless you opt in (`include-mixer: true` in YAML). Only the dominant clip contributes markers during stable locomotion or action playback. A state or dominant-clip change, a frozen secondary channel, or a blend-only transition does not count as a crossing. Phase zero fires on wrap, not on selecting a mixer clip. The mixer loops and does not synthesize `AnimationFinished`. Payload seconds are the configured phase multiplied by imported clip duration, not elapsed wall time. Audio animation markers are unaffected.

The `demo` **Animation Cue** starts a clip on `EnteredZone` and demonstrates `Footstep` and completion. Leave `Clip` empty to use clip index 0, or enter an actual skeletal clip name and optionally add a gameplay marker. Tests cover imported key sampling, short/long clip duration conversion, loop crossings, seek/pause, crossfade weights, serialization and the demo DLL. Arbitrary multi-clip mixing and interactive Vulkan verification remain open.

## Query a bone's base pose

| Method | Return value |
|---|---|
| `GetBonePosition(name)` | Optional world-space joint origin (`glm::vec3`). |
| `GetBoneRotation(name)` | Optional normalized world-space `glm::quat`. A singular matrix may have a position but no decomposable rotation. |
| `GetBoneTransform(name)` | Optional world-space joint frame (`glm::mat4`), including scale. Multiply a joint-local point with `w = 1` to place an attachment. This is not a skinning matrix: it excludes the inverse bind transform. |

Names are exact and case-sensitive. These methods return empty for a missing skeleton, unknown name, invalid pose sample, or expired callback. The CPU samples the current lookups for the explicit clip, crossfade, or base locomotion/action mixer and composes the parent chain and object transform. The renderer's additive head animation and foot IK run later and are **not** included. There is no GPU readback or resource loading. Query only the bones you need, on the game thread within a valid callback; if using multiple components of the same pose, prefer reading the matrix once. During `OnUpdate` the animation generally still reflects the preceding advance unless the script explicitly starts or seeks a clip. Use `OnLateUpdate` for the pose after the current animation advance.

```cpp
void Example::OnLateUpdate(scripting::ScriptContext& ctx, float) {
    if (const auto joint = ctx.Animation().GetBoneTransform("RightHand")) {
        const auto tip = glm::vec3(*joint * glm::vec4(0, 0.1f, 0, 1));
        ctx.Debug().DrawPoint(tip);
    }
}
```

Attach **Bone Marker** to an animated model (e.g. `Models/woman/Woman.gltf` in `demo`) and enable **View > Script Debug > Draw in Play**. Set `BoneName` to an imported joint; the default `RightHand` is present on that model.
