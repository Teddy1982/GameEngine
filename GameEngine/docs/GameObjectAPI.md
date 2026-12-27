# GameObject API

`context.GameObject()` uses runtime `GameObjectId` values, never scene indices. A scene replacement invalidates outgoing handles except for live objects explicitly [marked persistent](SceneAPI.md#gameobjects-über-szenenwechsel-behalten-abi-54). Save neither part of a Play handle. Invalid/stale targets return `false`, `{}` or `std::nullopt`. Call while the originating script callback is active and only on its thread.

| Method | Contract |
|---|---|
| `Self`, `Exists(id)`, `FindGameObject(name)`, `FindGameObjects(name)`, `GetGameObjectName(id)` | Case-sensitive exact names; includes inactive objects. Duplicate names are allowed; results follow insertion order. |
| `SetGameObjectName(id, name)` | Queues a Play-only rename (1..256 bytes, no NUL). |
| `GetTransform/GetLocation/GetRotation/GetScale(id)` | Values or empty optional; world coordinates, Euler degrees and uniform scale. |
| `SetLocation/SetRotation/SetScale(id, value)` | Synchronous non-structural writes. Reject non-finite data, nonpositive scale and dynamic-physics ownership. |
| `GetDistanceTo(id)`, `GetDirectionTo(id)` | From Self, in world space. Coincident direction is empty. |
| `GetVariable<T>/SetVariable<T>(id, key, ...)` | By copy. Writes require an existing typed key. |
| `GetTag`, `SetTag`, `CompareTag`, `FindGameObjectWithTag`, `FindGameObjectsWithTag` | A case-sensitive tag is an optional C++-style identifier (up to 64 bytes); empty clears the tag. Tag searches ignore empty tags and include inactive objects. |
| `GetLayer`, `SetLayer` | Number 0..31; mutation is queued. `scripting::LayerBit(n)` is the corresponding query mask (zero for invalid numbers). The new layer also participates in the [project collision matrix](PhysicsAPI.md#project-layer-collisions) after physics synchronization. Play model draws also use this layer after command flush if the [camera has a visibility mask](CameraAPI.md#model-visibility-by-layer). |
| `SetActive(id, bool)`, `IsActive(id)` | Queued membership change. Inactive handles still resolve; scripts/behaviors, rendering and physics processing skip the object. Audio voices can be released and model physics actors reconstructed on reactivation; their velocity/voice position is not preserved. |
| `HasComponent`, `IsComponentEnabled`, `SetComponentEnabled(id, classId, bool)` | Registered, project-matching script slots only. Queries are true if any matching slot qualifies; changes apply to all duplicates at the boundary. Initially disabled slots start lazily once, and re-enabled started scripts retain instance state. Failed callbacks are not retried. |
| `GetParent(id)`, `GetChildren(id)` | Immediate committed Play links only. Root/invalid parents are empty; children are returned in link order. Pending-destroy handles are excluded. |
| `SetParent(id, parentId)` | Queues a Play-only relationship preserving world pose. `{}` detaches. Self-links, cycles (including queued links), invalid handles and dynamic PhysX endpoints are rejected. Depth is capped at 64; endpoints and pose are revalidated at commit. |
| `Clone(id)` | Queues one object and returns a reserved handle. Copies current pose, model, instance settings and runtime variables. Script components are new instances with configured overrides; live script state, behavior trees, old navigation targets and velocity are not copied. The clone is active and starts on a later update. A missing source fails without creating a live handle. |
| `Destroy(id[, delay])` | At zero delay the handle stops resolving immediately; deletion waits for the frame boundary. Positive finite delays are seconds measured by gameplay frame updates; the shortest pending request wins. |

`BeginPlay` is called once per activated component. All actor bindings exist before the first `BeginPlay`, but native component construction is now lazy, immediately before that component begins. Do not depend on other components having run their C++ constructors when your own component begins. An inactive or disabled component gets no Tick/FixedTick/Contact, but a started component still gets EndPlay at deletion/Stop. Re-enabling does not call Begin again. See [Lifecycle](Lifecycle.md) for the enable/disable callbacks. Subtree clone is not implemented.

Parent and child have independent active states. Deleting a parent detaches its direct children without moving or deleting them. Local transforms use uniform scale and quaternion composition, presented as XYZ Euler degrees. Script writes immediately propagate to descendants; legacy root motion is sampled before script ticks. A linked child does not receive legacy movement controls, navigation steering or movement writes from behavior trees. Static and kinematic colliders follow the resulting world transform through the normal PhysX bridge; direct writes and parenting are rejected for dynamic simulation bodies. Reparenting and local transforms never edit the authored scene.

```cpp
const auto hero = context.GameObject().FindGameObject("Hero");
if (const auto p = context.GameObject().GetLocation(hero)) {
    context.Transform().SetPosition(*p + glm::vec3(0, 0, 2));
}
```

## Authoring

`Inspector > Gameplay Object` stores tag, layer and initial active state in the scene. Old scenes default to empty tag, layer 0 and active. `Project > Project Settings` manages optional suggested tags and names for numbered layer slots in `Gameplay.settings.yml`. Removing a name does not rewrite scene objects or remap a numeric slot. Runtime changes never edit the catalog or YAML.

`context.Physics().Raycast(origin, direction, distance, layers)` tests primary simulation and query shapes, excluding Self, level, triggers and hit zones. Existing three-argument Raycast keeps its old query-role behavior. [Filtered shape casts and overlaps](PhysicsAPI.md) also accept layers. Simulation uses the separate [project collision matrix](PhysicsAPI.md#project-layer-collisions); [Play camera masks](CameraAPI.md#model-visibility-by-layer) affect rendering only. Renderer/PhysX integration builds against real PhysX but was not tested interactively.

### Persistent editor object IDs

`Inspector > Gameplay Object` shows a read-only **Scene object ID** and offers **Copy object ID**. The editor saves it as `object-id` in `.acfg`. It is independent of the object name, hierarchy order, model, and editor selection index. Edits and Undo/Redo preserve it. New objects, clones, and editor prefab instances get independent Windows GUIDs. Prefab assets never carry the source object's scene ID. The engine already links Windows Ole32; no dependency was added to the script SDK.

Legacy `.acfg` files still load. The loader assigns keys to missing or malformed IDs, normalizes ASCII hex to lowercase and replaces every copy of a duplicated ID rather than choosing an ambiguous winner. **Save the scene once** to keep migrated keys on disk. A manually authored `.scene.yml` may omit IDs. If it declares IDs, malformed or duplicate values cause that asset to be rejected; the running scene is unaffected. Copying an entire scene file preserves its IDs, which are scoped to that scene.

These IDs are **not** `GameObjectId` handles. A Play snapshot may retain authored identity internally, but runtime spawns/clones do not inherit an authoring key. Scripts resolve scene-local references with `GameObject().Resolve(reference)`; see [Script Properties](ScriptProperties.md). Project-wide references are not supported. Play mutations still do not modify the authored scene.

### Authored parenting

Select a GameObject and choose **Inspector > Gameplay Object > Parent in Play**. Select **(none)** to detach. This is an Undo/Redo edit; it does not move either object. The stored `parent-id` is the parent's scene-local `object-id`. Both `.acfg` and `.scene.yml` accept this optional field; position, rotation and scale in those files remain world-space. Old scenes without `parent-id` remain flat.

Play reconstructs local transforms before the first script lifecycle callback. Inactive objects may be parents, and active states remain independent. Missing or ambiguous references, cycles, dynamic simulation bodies and chains deeper than 64 are excluded; their world poses are retained. The editor save omits invalid links, including links to deleted objects. Undoing a deletion before closing the scene can recover the link; runtime deletion instead detaches children as before. Cloning a single object or saving a standalone prefab does not copy an external parent link. The **Hierarchy** displays the authored links as an expandable tree. Drag a row onto another object to make it a child, or onto **Drop object here to make it a root** to detach it. The editor records one Undo entry per successful drop. Dropping no longer reorders the flat object list. Invalid drops leave the scene unchanged and report a reason in the log. Deleting a parent leaves its children visible as roots; Undo restores the original row and links. The tree shows authored links, not script-driven Play changes. See below for transform inheritance in Edit mode.

### Transform inheritance in Edit mode

Moving, rotating or uniformly scaling an object with the Inspector's instance sliders or middle-button viewport controls also transforms its authored descendants. Their poses are derived from the gesture's original world poses, so repeated preview updates do not accumulate drift. Editing a child affects its own subtree, not its parent or siblings. **Reset Transform** uses the same path and preserves other instance settings. An invalid or non-finite result is rejected for the whole preview. Undo/Redo restores all affected world poses in one step, without restoring unrelated properties. Reparenting itself still preserves world poses. View-mode physics and script-controlled Play transforms use their existing paths.
