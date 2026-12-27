# Gameplay audio API

Named sources in Play scene assets can use scene-local variant IDs; see [Szeneneigene Sound-Assets](SceneAPI.md#szeneneigene-sound-assets). These IDs do not change path-based one-shots. Eligible [persistent objects](SceneAPI.md#audio-auf-persistenten-objekten) keep direct-file named 2D voices across scene changes. Temporary voices still stop at the boundary.

`context.Audio()` is a borrowed game-thread-only view. Existing `PlaySound`, `StopSound`, `SetSoundVolume` and `EmitAudioEvent` calls retain their behavior. The API does not expose a miniaudio voice, device or Steam Audio object.

## Configured sources

Configure a named source on the object in the Inspector. This name is different from the source's file path or scene Sound Asset ID.

| Method | Contract |
|---|---|
| `Play(name)`, `Stop(name)`, `Emit(event)` | Queue/restart one named source, stop it, or use the existing authored audio-event routing. A successful `Play` means accepted, not loaded. |
| `GetSoundState(name)`, `IsSoundPlaying(name)`, `IsSoundPaused(name)` | `Stopped`, `Queued`, `Playing`, `LoadFailed`, or `Paused`. A missing source returns `Stopped`. A queued source is not playing. |
| `PauseSound(name)`, `ResumeSound(name)` | Pause a playing voice or continue a paused voice at the same playback cursor. Return false for the wrong state. Explicit `Play` restarts rather than resuming. |
| `SetSoundVolume(name, gain)`, `GetSoundVolume(name)` | Linear gain `0..2` before distance, occlusion, fade and bus gain. The getter returns the effective configured value or an empty optional if the source is missing. `SetVolume` is equivalent. |
| `SetSoundPitch(name, multiplier)`, `SetSoundLoop(name, enabled)` | Override pitch (`0.25..4`) and looping for the configured source. A spatial source combines pitch with Doppler. An activity-locked voice still stops when its activity ends. |
| `SetSoundPosition(name, worldPosition)` | Override the position of a spatial source with a finite fixed world-space point instead of the authored offset from its object. Rejects 2D sources. |
| `FadeIn(name, seconds)`, `FadeOut(name, seconds)`, `CrossFade(from, to, seconds)` | Start/restart fading in, fade an active voice to a stop, or start a destination and fade the old source out only if the destination voice starts. Durations `0.001..120` in unscaled seconds, evaluated per audio scene update. A paused voice does not advance its fade. |

Overrides belong to a live emitter. An object leaving Play membership loses them. They are never applied to scene YAML or Inspector values. Legacy named source loading still uses the existing synchronous load when a voice starts; use temporary streaming for arbitrary project assets.

## Temporary project audio

```cpp
auto audio = context.Audio();
audio.PlayOneShot("Audio/Sounds/Confirm.wav");
audio.PlayAtLocation("Audio/Sounds/Confirm.wav", context.GetActorLocation());
```

References are exact, forward-slash paths relative to `projects/<project>/Assets`, without an `Assets/` prefix. Supported extensions are WAV, Ogg Vorbis, FLAC and MP3. The bounded Play-start catalog (up to 4096 visited entries, depth 12) rejects redirects and paths outside Assets. Files added after Play starts become visible next session. Calls return false for an uncataloged asset, an invalid bus/position, or a full queue. True means queued; decoding or opening can still fail and is logged by the engine.

A one-shot streams through the miniaudio resource worker and never loops. The audio graph is attached on the game thread after the stream opens. There are up to 64 queued/live voices and up to eight stream starts per scene update. `PlayOneShot` is 2D, preserving stereo. `PlayAtLocation` uses the existing Steam Audio spatial path or miniaudio fallback with distance attenuation and level occlusion. Voices release after playback and the short DSP tail, or when their owner leaves Play membership or Play stops. Cleanup may wait for outstanding work inside miniaudio. No temporary-voice control handles are exposed.

## Buses

`ScriptAudioBus::{Music, Effects, Dialog}` select the existing mixer groups. `SetAudioBusVolume(bus, gain)` accepts `0..2` linear gain. `GetAudioBusVolume(bus)` returns the set gain even while muted. `SetAudioBusMuted(bus, bool)` does not discard the gain. Both overrides reset at Play Stop; the authored mixer remains unchanged. Audio playback and fades use unscaled time and continue while gameplay is paused.

In `demo`, attach **Audio Cue** to the player receiving `EnteredZone` from **Trigger Relay**; its default footstep WAV is a project asset. The tests exercise decoding, mixing, pause/resume, bus muting, temporary cleanup and crossfade failure with real miniaudio PCM output in no-device mode. They do not test a physical audio device or audibly verify HRTF.
