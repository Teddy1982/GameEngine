# Gameplay Physics API

`context.Physics()` is a borrowed, game-thread-only view. The body methods act on the caller's own instance. Most require a live dynamic or kinematic PhysX simulation body. The collision toggle also works on static simulation shapes and triggers. Getters return `std::nullopt` when unavailable, except `Is...` predicates, which return `false`. A `bool` command returns success, not a promise of future contact. Existing `context.AddForce`, `SetVelocity`, `GetVelocity`, `Raycast` and `OnContact` keep their source interfaces.

## Project layer collisions

In **Project > Project Settings > Layer Collisions**, select two numeric layer slots and turn **Allow contacts and triggers** off to suppress the pair in Play. Rules are symmetric, including pairs on the same layer. The engine saves disabled pairs as `disabled-layer-collisions: [[4, 31]]` in the project's `Gameplay.settings.yml`. Omitted rules allow every pair. Renaming or removing a layer label does not remove its rules. An invalid list rejects the catalog instead of partially applying it.

Play takes a snapshot of the rules at entry, keeps it across runtime scene changes and discards it at Stop. `context.GameObject().SetLayer(id, slot)` queues a layer change; physics uses the new layer after command flush and shape synchronization. An overlapping pair can then produce an Exit or Enter on the next simulation step without recreating either body. Ordinary PhysX restrictions still apply: for example, enabling a pair does not make two trigger shapes interact with each other.

The matrix does not filter the cooked level mesh, raycasts, shape casts, overlaps, audio, navigation sweeps or rendering. Terrain still uses the collider's existing **Collide With Level** setting; gameplay queries use their own explicit layer masks.

Manual check: assign different layers to a trigger and an overlapping collider. Turn the pair off and start Play; verify no trigger callback but that an explicitly layer-filtered query still finds the collider. Stop, enable the pair, and start again; verify that the trigger reports Enter. Editing the matrix while playing is disabled.

## Body operations

| Method | Parameters and behavior |
|---|---|
| `GetBodyState()` | Snapshot for dynamic and kinematic bodies. Mass, damping, angular velocity and sleep in the snapshot describe the PhysX actor; the dedicated dynamic-only getters return empty for kinematics. Gravity reports the effective body setting, not the editor checkbox. |
| `AddForce(force)` / `AddImpulse(impulse)` | Dynamic only; world-space N or N·s at the center of mass. Applied by PhysX on the next substep. Scripts take ownership of horizontal velocity, like `SetVelocity`. |
| `GetVelocity()` / `SetVelocity(velocity)` | Dynamic only; world-space units/s. The setter also releases the horizontal velocity from legacy character movement. |
| `AddTorque(torque)` / `SetAngularVelocity(velocity)` | Dynamic **boxes** only; world-space N·m or radians/s. The first accepted call unlocks angular motion and gives PhysX control of the visible rotation for this body. Upright capsules keep their legacy character lock. |
| `GetAngularVelocity()` | World-space radians/s for a dynamic body. |
| `GetMass()` / `SetMass(kg)` | Dynamic only. `0.001 <= kg <= 1,000,000`; recalculates inertia from current simulation shapes. A write requires collision to be enabled. |
| `GetLinearDamping()` / `SetLinearDamping(damping)` | Dynamic only; finite `0..1000` inverse seconds. |
| `GetAngularDamping()` / `SetAngularDamping(damping)` | Same range, for angular velocity. |
| `SetGravityEnabled(enabled)` / `IsGravityEnabled()` | Dynamic writes only. A body override takes precedence over the global Play gravity toggle. `IsGravityEnabled()` is false on kinematic bodies. |
| `Sleep()` / `WakeUp()` / `IsSleeping()` | Dynamic only. `Sleep` clears momentum and prevents legacy horizontal velocity from waking the body. PhysX contacts and subsequent script writes can still wake it. |
| `IsKinematic()` / `SetKinematic(enabled)` | Reads or switches the live mode of a dynamic or kinematic body. Static actors, triggers and linked children cannot switch; a parent with children cannot become dynamic. Same-mode requests are no-ops. |
| `IsCollisionEnabled()` / `SetCollisionEnabled(enabled)` | Reads or toggles the primary simulation/trigger shape. False for unavailable/query-only shapes. Motion and all query roles remain intact. |
| `IsGrounded(maxSlopeDegrees = 45)` | Uses the same level-mesh ray probe as the renderer, with a caller-provided slope limit in `[0,90)`. Requires a simulation collider allowed to collide with the level. It does not report support from other bodies, including moving platforms. |

## Teleport and kinematic movement

```cpp
// Dynamic body: a level-only grounded check and an upward impulse.
auto physics = context.Physics();
if (physics.IsGrounded()) physics.AddImpulse({0, 5, 0});

// Reset position and stop the body's motion (the default).
physics.Teleport({0, 5, 0});
```

- `Teleport(position[, rotation][, preserveVelocity])` writes both PhysX and the visible world pose immediately. It does not sweep the destination. Euler rotation is optional and uses XYZ degrees; dynamic capsules still use yaw for their PhysX collider. By default it clears dynamic velocities and pending force/torque, including impulses. Preserving velocity also leaves pending forces untouched. Static bodies and linked children are rejected.
- `MoveKinematic(position[, rotation])` updates the desired world pose immediately for script/render use. PhysX receives that pose as its target on the next simulation substep. Multiple calls before a substep use the last target, not a chain of intermediate poses. A kinematic root propagates its pose to descendants; a linked child must be moved via its hierarchy. After the first explicit kinematic motion or teleport, legacy keyboard, navigation and behavior movement no longer drive that body while it remains live.
- No command executes inside a PhysX callback. Scripts run before simulation or after fetch; post-physics writes affect the next step where applicable. These operations do not change authored model/scene settings. Mass, damping, gravity and angular/kinematic ownership are per live body and reset if the actor is removed/recreated (for example on deactivate/reactivate), as well as at Play Stop. Transform setters still reject dynamic bodies, even with physics ownership.

## Queries

`Raycast(origin, direction, distance)` retains its existing object query behavior; `Raycast(origin, direction, distance, layers)` tests primary simulation/query shapes and uses the existing 32-bit layer channel. Both exclude Self, level and triggers. The legacy queries retain their selection behavior.

### Extended queries (separate from the two legacy `Raycast` overloads)

| Method | Contract |
|---|---|
| `Raycast(origin, direction, distance, filter)` | Nearest primary-shape hit, or `std::nullopt`. |
| `RaycastAll(origin, direction, distance, filter = {}, maxHits = 32)` | Up to `maxHits` closest hits, sorted by distance, then by Play handle for ties (level last on a tie). The limit is `1..128`; hit storage is bounded even in a crowded scene. Does not enumerate every triangle of a mesh. |
| `SphereCast(center, radius, direction, distance[, filter])` | Nearest hit of a swept sphere. |
| `CapsuleCast(center, radius, halfHeight, rotation, direction, distance[, filter])` | Nearest hit of a swept capsule. `halfHeight` excludes the rounded ends. The unrotated capsule axis is +Y. |
| `BoxCast(center, halfExtents, rotation, direction, distance[, filter])` | Nearest hit of a swept oriented box. |
| `OverlapSphere(center, radius[, filter[, maxHits]])` / `OverlapCapsule(center, radius, halfHeight, rotation[, filter[, maxHits]])` / `OverlapBox(center, halfExtents, rotation[, filter[, maxHits]])` | Returns live hits at the supplied pose, ordered by Play handle, then the level if present. Default limit 32; allowed range `1..128`. An overlap contains no contact position or normal. |

Centers and distances use world units; directions are normalized and must be finite and nonzero. Shape radii/extents must be valid; rotations are XYZ Euler degrees. Invalid inputs return an empty result. A hit includes `object`, `level`, `trigger`, `initialOverlap`, `distance`, and optional world `position` / `normal` when reported by PhysX. The level has no object handle. Check `initialOverlap` before treating a zero-distance hit as an impact. Primary box, sphere and capsule colliders are supported across the authored simulation, scene-query and trigger roles. Select the shape in **Inspector > Model PhysX > Collider**; the sphere uses its authored radius and center offset. Static query-only and simulation shapes are included by default; independent spherical hit zones are not. Nearest queries do not promise a specific winner on a distance tie.

A `ScriptPhysicsFilter` defaults to all object layers, static and dynamic (including kinematic) objects, no triggers, no Self, no level, and no tag restriction. `tag` is a case-sensitive identifier; `layers` is the object mask. `includeTriggers` adds trigger shapes, categorized as dynamic. `includeLevel` adds the cooked level if `includeStatic` is true; the level does not have a tag or layer. Inactive and pending-destroy objects do not block these queries. Query hits describe current PhysX geometry, not an unsimulated kinematic target visible to scripts. No filter changes which bodies collide with each other.

```cpp
scripting::ScriptPhysicsFilter filter{.layers = scripting::LayerBit(3), .tag = "Enemy"};
if (const auto hit = context.Physics().SphereCast(context.GetActorLocation(), 0.3f,
        context.Transform().GetForward(), 12.0f, filter)) {
    context.Events().Send(hit->object, "TakeDamage", 25);
}
```

## Collision and trigger callbacks

Override `OnCollisionEnter`, `OnCollisionStay`, or `OnCollisionExit` on `ScriptBehaviour` with a `const ScriptCollision&` argument after the context. Override `OnTriggerEnter`, `OnTriggerStay`, or `OnTriggerExit` with `const ScriptTrigger&`. Direct `ScriptComponent` subclasses can override `Collision(context, phase, data)` and `Trigger(context, phase, data)` instead. Like all script callbacks, these run on the game thread, not in PhysX. Legacy `OnContact` still receives its original frame-end pair diffs and no additional calls. If you explicitly override both streams, give them different responsibilities or use only one for a given gameplay action.

- Enter and Exit are recorded in simulation report order and can both be delivered in the same frame. An isolated CCD-only report is treated as a transient impact. Stay is delivered at most once per pair in a frame with one or more PhysX substeps, only when that pair did not enter in that frame. A persistent sleeping pair can still receive Stay, but without stale contact measurements. PhysX does not guarantee order between unrelated pairs.
- The renderer dispatches after `fetchResults` and pose synchronization, after legacy `OnContact` and before queued gameplay events. Stops and scene teardown discard pending physics notifications. Disabled, failed, inactive or deleted receivers are skipped. The surviving side can get Exit on removal; `other` is empty if the counterpart no longer resolves. Enter and Stay require a live counterpart unless it is the level.
- Both sides get their own perspective. `selfCollider` and `otherCollider` identify the shape kinds. `level` indicates contact with the cooked level, not just a missing handle. For `ScriptCollision`, PhysX can provide one representative `position`, a `normal` oriented from Other toward Self, a pre-solver linear `relativeVelocity` (Self minus Other) and the solver `impulse` for that point. All four are optional. Exit never includes measurements. `ScriptTrigger` has no such measurements; `selfIsTrigger` identifies the volume owner.

```cpp
void Example::OnTriggerEnter(scripting::ScriptContext& ctx, const scripting::ScriptTrigger& e) {
    if (e.selfIsTrigger && e.other && ctx.GameObject().CompareTag(e.other, "Player"))
        ctx.Events().Send(e.other, "EnteredZone");
}
```

In the demo, attach **Trigger Relay** to an enabled PhysX trigger. It sends `EnteredZone` to an entering object tagged `Player` by default. Both strings are configurable in the Script Inspector. The receiver can handle the message in `OnEvent`.

## Runtime mode and collision toggles

`SetKinematic` switches the existing actor in place, clears momentum, and uses the committed physics pose instead of jumping to an unstepped target. Body mass/damping and any gravity override are retained. Returning to dynamic restores CCD and legacy locked rotation; scripts can unlock box rotation again using `AddTorque` or `SetAngularVelocity`. After a mode switch, legacy movement does not drive the body's horizontal velocity. The authored model remains unchanged. An authored dynamic body cannot enter the transform hierarchy even during a kinematic override, since actor recreation restores its dynamic type.

`SetCollisionEnabled(false)` removes the primary shape from contact solving or trigger events, not from raycasts, overlaps or other queries. The body can still move or fall; `IsGrounded` returns false while its simulation shape is disabled. Active pairs close with Exit, and re-enabling allows a fresh Enter on a later substep. Alternate contact policies (e.g. retain triggers while disabling only collision between layers) are not implied by this switch. Both changes apply to the live actor only; actor recreation and Play Stop restore the authored defaults.

**Scope and verification:** Phase 7 exposes live body controls, queries and deferred callbacks through the production binding. The headless suite uses the bundled PhysX SDK for contacts, removal, mode switches, query-preserving collision toggles and primary sphere hits. The YAML codec keeps the same box and capsule tokens and uses `sphere` only when explicitly selected. Engine Debug/Release x64 and the four Script-DLL configurations were built. No interactive Play test was performed. The project-wide collision matrix and visibility masks remain separate work.

**Demo:** In `demo`, configure an object to use an enabled kinematic simulation collider and attach **Moving Platform**. It oscillates around its starting position in `OnFixedUpdate`. This sample demonstrates target motion, not character riding or grounding on the platform.

### Persistent runtime bodies

An active runtime object marked with `Scene().SetPersistent()` retains its existing body across replacement or reload. See [the scene contract](SceneAPI.md#physx-auf-persistenten-objekten) for contact and inactive membership behavior.
