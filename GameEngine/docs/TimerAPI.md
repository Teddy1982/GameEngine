# Gameplay timers and clock

Timers are owned by the individual running script component, not the class or the GameObject. Two instances may use the same name independently. No DLL callable is stored by the timer scheduler.

```cpp
void Example::OnStart(scripting::ScriptContext& ctx) {
    ctx.Timer().SetTimer("SpawnTarget", 5.0f, true);
}
void Example::OnTimer(scripting::ScriptContext& ctx, std::string_view name) {
    if (name == "SpawnTarget") ctx.Instantiate("Target.prefab", ctx.GetActorLocation());
}
```

- `SetTimer(name, seconds, repeat = false)` creates or replaces a timer. Names are case-sensitive identifiers up to 96 bytes, and seconds must be finite in `[0.001, 86400]`. Each component can retain up to 64 timers, including completed one-shots. `CancelTimer` removes a timer.
- `PauseTimer` / `ResumeTimer` freeze or resume the timer's current progression. `ResetTimer` starts the period over without unpausing a paused timer; it can also rearm a completed one-shot. `IsTimerRunning` checks the timer's own flags, not the global pause or owner activation. `GetTimerRemaining` / `GetTimerElapsed` return an optional in scaled seconds, empty for an absent timer. A completed one-shot stays available with zero remaining until cancelled, replaced, or destroyed.
- A timer started or rescheduled during a frame first advances next frame. Disabled/inactive owners freeze their timers without catch-up; deletion, Play Stop, and teardown destroy them. Repeating timers deliver at most once per frame, coalescing any missed periods and retaining the fractional remainder. An earlier callback can cancel or replace a later due timer. New timers cannot recurse in the current dispatch.
- `OnTimer` runs after the frame's physics and gameplay events, in actor/component order and then by timer name. Events emitted from `OnTimer` are eligible for the next event dispatch. Existing start, fixed update, update, contact, and end callbacks retain their relative order. In `demo`, **Timed Prefab Spawner** requests `Target.prefab` until one target exists; load its model before Play.

## Play time

`context.Time()` offers `GetDeltaTime()`, `GetUnscaledDeltaTime()`, `GetFixedDeltaTime()`, `GetGameTime()`, `GetRealTime()`, `GetTimeScale()`, `SetTimeScale(scale)`, `PauseGame()`, `ResumeGame()`, and `IsGamePaused()`. Time values are seconds since Play starts; real time accumulates the unscaled deltas of processed Play frames and includes paused frames, not time spent outside Play. `GetDeltaTime()` matches the current fixed step inside `OnFixedUpdate` and the scaled frame delta otherwise. The fixed step remains `1/60` simulation seconds.

Scale must be finite in `[0.01, 4]`. Scale and pause requests take effect next frame. A paused frame has zero game delta and freezes timers, fixed/frame gameplay callbacks, physics stepping, legacy movement, animation advancement, navigation and behavior ticks. Previously queued object commands can still commit at the ordinary safe frame boundary. Override `OnPausedUpdate(context, unscaledDelta)` to poll a resume action; ordinary `OnUpdate` will not execute while paused. Existing background audio continues, and editor UI/rendering remain responsive. This is not a mixer pause, a scene transaction or an animation-event system. Legacy physics and fixed scripting retain their four-substep catch-up cap; a slow frame can therefore advance frame-based timers farther than simulated PhysX time.
