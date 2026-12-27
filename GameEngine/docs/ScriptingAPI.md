# Gameplay Scripting API

## ABI and lifetime

The module interfaces are header-only and call into the existing host. Rebuild DLLs for ABI 61 with the engine's toolset, architecture and runtime. Old source spellings still work; old compiled DLLs are intentionally rejected. Never store the `ScriptContext&`. Domain views are copyable but only usable on the callback thread during the callback that created them; retained views become inert, even in a later callback of the same script. A rejected operation returns `false`, an empty optional/handle, a default value, or does nothing for logging. Do not start threads that keep executing DLL code after Play stops. Native access violations are process failures.

| Accessor | Operations / behavior |
|---|---|
| `Transform()` | `GetPosition`, `GetRotation`, `GetScale`, `SetPosition`, `SetRotation`, `SetScale`, `Translate`, `Rotate`. World units; XYZ Euler degrees, +Y up, positive uniform scale. `Rotate` adds Euler components. Direction/movement helpers use +Z forward, +X right and +Y up, independent of imported mesh axes. `LookAt(position/id)` is world-space. `TransformDirection` and its inverse rotate only; `TransformPoint` and its inverse apply uniform scale/rotation/translation. Dynamic PhysX bodies reject direct edits. `GetLocalPosition/Rotation/Scale` and `SetLocalPosition/Rotation/Scale` operate in parent space (world space on a root). |
| `GameObject()` | See [GameObject API](GameObjectAPI.md) for all operations. `Self`, `Exists(id)`, `FindGameObject(name)`, `GetVariable<T>(id, key)`, `SetVariable<T>(id, key, value)`, `Destroy(id)`. Names are case-sensitive; the first matching live handle wins. Variables require an existing key and matching type. Destroy is deferred, but the ID stops resolving immediately. |
| `Scene()` | `Spawn(model, position = {})` reserves a generation-local handle and requests insertion at the next safe frame boundary. Only already loaded models are supported; a failed spawn never becomes live. `Instantiate(prefab[, position[, rotation[, parentId]]])` uses the project's prefab catalog; see [Prefab System](PrefabSystem.md). `LoadScene`, `LoadSceneAsync`, `ReloadScene`, `GetCurrentSceneName`, `GetSceneLoadState`, `GetSceneLoadingProgress`, `IsSceneLoaded`, `SetPersistent` manage Play scene state and opt-in object retention; see [Scene API](SceneAPI.md). |
| `Physics()` | Legacy `Raycast`, `GetVelocity`, `SetVelocity`, `AddForce`, plus impulses, box angular dynamics, per-body mass/damping/gravity, sleep/wake, level grounding, teleport, kinematic targets, filtered ray/shape/overlap queries, live mode/collision toggles, and collision/trigger callbacks. See [Physics API](PhysicsAPI.md) for body-specific preconditions. |
| `Input()` | `IsFocused`, `IsKeyDown`, `IsKeyPressed`, `IsKeyReleased`, `GetMousePosition`, `GetMouseDelta`. Raw GLFW key codes plus named actions, 1D/2D axes, scroll and mapped gamepad detection. See [Input API](InputAPI.md). |
| `Audio()` | Configured sources, voice state/overrides, fades, project-local one-shots, spatial playback and Play mixer overrides. See [Audio API](AudioAPI.md). |
| `Animation()` | Named and numeric skeletal playback, seek/progress, explicit-clip crossfade, skeletal joint queries and gameplay markers. See [Animation API](AnimationAPI.md). |
| `Events()` | `Emit(name[, value])`, `Send(id, name[, value])`, `SendToTag(tag, name[, value])`, `Subscribe(name)`, `Unsubscribe(name)`. See [Gameplay events](#gameplay-events). |
| `Timer()` / `Time()` | Per-component timers and the Play-session clock. See [Timer and Time API](TimerAPI.md). |
| `Camera()` | Play-only camera selection, poses, target and lens settings, model layer visibility masks, and screen conversion. See [Camera API](CameraAPI.md). |
| `SaveData()` | Versioned, typed project save slots. See [Save Data API](SaveDataAPI.md). |
| `UI()` | Find and resolve Play UI nodes, update presentation, set keyboard focus and subscribe to button clicks, checkbox/slider/text value changes, text submission and sampled mouse enter/exit. The typed `SetImage` only uses resident images. See [Game UI](GameUI.md). |
| `Navigation()` | `FindPath(start, end[, maxVerticalDistance])` projects endpoints onto the resident level ground graph and returns copied waypoints. The query itself has no movement side effects. Opt-in kinematic followers support destinations, speed, stopping distance and optional acceleration and approach braking and shape-restricted turning (with authored Inspector defaults), stop/resume and swept movement. `SetClearDestination(...)` optionally checks the entire candidate with the current primary collider before accepting it. `SetAlternateDestination(...)` searches alternative shared-edge paths using the same collider. `SetReplanOnBlock(true)` opts into one automatic attempt per accepted destination; `SetReplanInterval` instead schedules periodic attempts in scaled game time. `SetObstacleLookahead(...)` optionally brakes before obstacles on the next straight segment. `SetLocalDetours(true)` adds a checked lateral fallback across up to eight shared edges to alternate planning. `SetProactiveDetours(true)` allows a lookahead hit to initiate one alternate search before stopping. See [Navigation API](NavigationAPI.md). |
| `Debug()` | Class-labelled log levels and bounded world-space line and shape drawing and projected debug labels. See [Debug API](DebugAPI.md). |

```cpp
void Example::OnUpdate(scripting::ScriptContext& ctx, float dt) {
    if (ctx.Input().IsKeyDown(87)) {  // GLFW_KEY_W
        ctx.Transform().Translate({0, 0, dt * 3.0f});
    }
}
```

Only implemented domains have accessors. See [the audit and plan](GameplayScriptingPlan.md) for missing systems and migration requirements.

See [Lifecycle](Lifecycle.md) for initialization, activation, dispatch order and teardown.

See [Script Properties](ScriptProperties.md) for the value types shared by properties, variables and event payloads.

## Gameplay events

Override `ScriptBehaviour::OnEvent(ScriptContext&, const ScriptEvent&)` (or `ScriptComponent::Event`). A `ScriptEvent` contains a name, the original sender's Play handle, and an optional `ScriptValue`. `GetValue<T>()` returns empty for missing or wrong type. A sender may have been destroyed by delivery time; check `Exists(event.sender)` before using it. Broadcast and tag delivery require a matching subscription on each receiving component; `Send(id, ...)` delivers without a subscription. Disabled, failed, inactive or deleted components never receive callbacks.

```cpp
void Example::OnStart(scripting::ScriptContext& ctx) {
    ctx.Events().Subscribe("GameStarted");
}
void Example::OnEvent(scripting::ScriptContext& ctx, const scripting::ScriptEvent& e) {
    if (e.name == "GameStarted") ctx.Events().Send(ctx.Self(), "TakeDamage", 25);
}
```

The runtime snapshots the FIFO once per rendered Play frame after contacts. An event emitted by an event callback is deferred to the next dispatch; at most 16 generations of event-to-event delivery are accepted, with up to 256 queued messages and 64 subscriptions per component. Names are case-sensitive identifiers (up to 96 bytes), string payloads up to 4096 bytes; non-finite numeric payloads are rejected. Success means queued, not delivered. Subscriptions are owned by the runtime component (not DLL callables). Stop clears the queue. `Audio().Emit` is independent.

### Still open

[Rendering API](RenderingAPI.md) documents scene-local Play environment overrides and per-instance model visibility and diffuse color tint. Prefab hierarchies and overrides, the project collision matrix, full level replacement and advanced UI widgets remain separate work. See the [open work list](GameplayScriptingOpenWork.md).
