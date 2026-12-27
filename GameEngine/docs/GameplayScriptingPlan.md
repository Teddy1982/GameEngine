# Gameplay scripting: architecture audit and migration plan

The table below describes the original baseline. For the current implementation and remaining work, see [GameplayScriptingOpenWork.md](GameplayScriptingOpenWork.md) and [PROMPT_LOG.txt](../PROMPT_LOG.txt).

Baseline: the existing native module is retained. The renderer owns the game thread, Play world membership and GPU fence boundary. `ScriptRuntime` owns instances and the DLL lease; the ABI is not a stable cross-toolchain plugin ABI. `ScriptRegistry` provides factories, declared properties and source origin. Session handles contain generation and serial; the editor's `GameObject::id` is monotonic during the editor process, **not** a persisted entity key. Hierarchy drag/drop currently reorders a flat list. `InstanceSettings` and its YAML codec are the scene persistence points. Editor instance changes go through `AssimpSettingsContainer`. Compile/stage/register remain in `ProjectScripts` / `VisualStudioScripts`, with a shared MSBuild receipt and lock. Templates and the demo use the same SDK as external projects.

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Modular API | Host table, flat Context, DLL ABI gate | Domain functionality in flat methods | Borrowed wrappers | `ScriptComponent`, `ScriptHost`, `ScriptRuntime`, `ScriptModule`, generator/build SDK inputs | Extract thin domain wrappers; old methods forward; invalidate escaped wrappers | SDK / ABI | S |
| GameObjects | Session IDs, name lookup, typed vars, queued spawn/destroy | Editor identity and runtime membership | Multi-lookup, other transforms, clone, active, component controls, parent graph | `ScriptRuntime`, `ScriptInstanceActor`, `VkRenderer`, `GameObjectHierarchy`, `AssimpSettingsContainer` | Host-domain queries; queued changes; distinct scene IDs only when persistence is needed | Wrappers, lifecycle; hierarchy in transform phase | L |
| Tags/layers | - | PhysX shape/query categories (not gameplay layers) | Persisted fields, catalog, gameplay and physics filters | `InstanceSettings`, `YamlParser*`, `Inspector`, `Project`, `PhysXWorld` | Backward-compatible defaults; stable layer numbers; keep existing query-role bits separate | GameObject API | L |
| Transform | World position, Euler, uniform scale, dynamic write guard | Host-side GLM transforms | Local pose, parenting, point/direction helpers | `ScriptInstanceActor`, `ScriptRuntime`, `VkRenderer`, `AssimpInstance`, `PhysXWorld` | Quaternion math at API boundary; resolve hierarchy without exposing pointers; physics ownership explicit | GameObject handles, safe mutation | L |
| Gameplay events | Audio events only | Existing post-physics dispatch | Typed target/tag/broadcast gameplay queue | `ScriptBehaviour`, `ScriptRuntime`, `ScriptTypes` | Bounded FIFO, snapshot per dispatch, subscriptions; no persistent DLL callbacks | Handles, tags | M |
| Prefabs | Instance YAML, loaded-model spawn | Shared model owns material/collider settings | Prefab files, stable asset links, editor actions, subtree transactions | `Project`, `Inspector`, `GameObjectHierarchy`, `YamlParserTypes`, `VkRenderer` | Versioned simple prefab reusing instance codec; validate before publish; then instance links and editor undo | Entity identity, hierarchy, assets | XL |
| PhysX | Dynamic force/velocity, query ray, contact/trigger pairs | Model shape roles, level mesh, per-step contact snapshots | Controlled body ops, mask queries/sweeps/overlaps, richer contact events | `PhysXWorld`, `ScriptInstanceActor`, `VkRenderer`, `ScriptRuntime` | Extend existing actor validation; collect structured events outside simulation | Gameplay layers, transforms, lifecycle | XL |
| Input actions | GLFW key/cursor snapshots with fixed-edge handling | Editor controls config (not gameplay) | Project actions, mouse/gamepad bindings | `Controls`, `Window`, `VkRenderer`, `Project`, `ScriptRuntime` | Separate per-project action asset, evaluate from one frame sample; test edge consumption | Focus policy, Play timing | L |
| Timers/time/lifecycle | Begin/Fixed/Tick/End, deterministic Stop and module lease | `rdTimeScaleFactor` is time-of-day only | Gameplay clock, pause, lifecycle transitions, per-instance timers | `ScriptRuntime`, `ScriptBehaviour`, `VkRenderer`, `PhysXWorld` | Named host-owned timers, no DLL lambdas; keep legacy order and distinguish scaled sim from render time | Events and activation | L |
| Cameras | Existing free/follow modes, FOV/projection and runtime target | Editor/game share camera objects and selection | Gameplay camera handles, transitions/shake | `Camera`, `CameraSettings`, `VkRenderer` | Snapshot Play cameras/selection before permitting script mutation, then projection and blending | Play ownership | L |
| Audio | Named sources, events, gain override, spatial audio and Music/Effects/Dialog | Bus controls, miniaudio voices | Asset one-shots, pitch/pause/fades | `AudioManager`, `AudioSourceSettings`, `ScriptInstanceActor` | Reuse audio graph; temporary voices with bounded cleanup, separate sources/assets | Asset resolver and clock | L |
| Animation | Clip index, speed/pause, Assimp mixer | Audio animation markers and GPU bone buffers | General markers/queries/controlled mixing | `AssimpInstance`, `AssimpAnimClip`, `AudioManager`, `VkRenderer` | Reuse animation timeline; sample crossed intervals; no synchronous GPU readback per callback | Late dispatch and animation timing | L |
| Scene switching | Destructive editor `.acfg` loader | Lifecycle and Vulkan fences | Isolated runtime scene transaction/progress/persistent objects | `VkRenderer`, `YamlParser`, `ProjectScripts` | Stage data before commit; explicit runtime ownership; no async Vulkan on current loader | Asset and world isolation | XL |
| Game UI | Dear ImGui editor, not a game UI | Renderer UI submission infrastructure | Persistent canvas/widgets, input routing, scene/editor authoring | `UserInterface`, `VkRenderer`, `Window`, `Inspector`, `GameObjectHierarchy` | Separate game UI model; input routing and lifecycle first, then render/editor integration | Runtime scene/assets/input | XL |
| Rendering | Shared Assimp materials, point lights, skybox/fog/time of day | Renderer uniforms and safe reload paths | Per-instance overrides / script-safe resource ownership | `AssimpModel`, `VkRenderer`, `VkRenderData`, shaders | Start with copied Play environment settings; per-instance material only after renderer support | Fences and material ownership | XL |
| Navigation | Triangle-octree adjacency/A*, path following and debug lines | Existing navigation instance fields | Stable destination/agent API, clearance/avoidance | `PathFinder`, `AssimpInstance`, `VkRenderer` | Reuse triangle graph first; snapshot for async path work; evaluate Recast only for missing clearance/agent support | Scene mesh validity and agent ownership | L/XL |
| Save data | YAML codec for transient script configuration | Validated project directory logic | Versioned save slots and atomic replacement | `ScriptSerialization`, `ProjectScripts`, new save service | Separate project directory and allowed slot names; stage atomically; no Play IDs | Storage and type codec | L |
| Debug | Logger, reusable Vulkan debug line paths | Line/mesh render switches | Gameplay debug command buffer (delivered in 18A); world text still open | `Logger`, `VkRenderer`, `UserInterface` | Bounded CPU debug batch; reuse line buffer, explicit lifetime/depth | Clock and rendering | M/L |
| Properties / examples / testing | Typed values, metadata, legacy macros, demo, headless DLL tests | Editor widgets, build matrix | Stable serializable reference types and feature samples | `ScriptTypes`, `ScriptSerialization`, `ScriptInspector`, `projects/demo`, `tests` | Append type tokens; no fake references; phase-specific runnable samples and fixtures | Schema and API gates | L |

S = small isolated change, M = one subsystem, L = multiple integrations, XL = engine ownership / format migration. These are relative estimates, not completion claims.

## Implementation order and gates

1. Extract the existing seven functional domains without adding empty modules. Keep legacy calls and introduce a callback-scope lease (wrappers may be copied, but usable only on the owning callback thread). Add the new SDK header to both fingerprint paths and the VS project. Check legacy plus wrapper behavior, then Engine/MSBuild and real script DLLs.
2. Add object lookup and operations using generation/serial. Keep cheap data/read-only queries in `ScriptRuntime`; route renderer membership through the existing frame-boundary queue. Add component state and timing only with explicitly tested lifecycle semantics.
3. Persist gameplay metadata with legacy defaults. Layer numbers are distinct from scene indices and collider-role flags. Do not expose a claimed collision matrix before real PhysX integration.
4. Add transform math and an acyclic runtime parent graph preserving world pose on reparent. Reject relationships the physics bridge cannot maintain. Persisted editor parenting requires independent persistent IDs and a migration; never write session handles to YAML.
5. Add typed gameplay events with bounded snapshot dispatch. Events emitted from a callback are never dispatched recursively. Keep compatibility with `OnContact` and sound events.
6. Prefabs need a validated asset resolver and transactional instance creation before public APIs/editor controls. Physics adds only supported operations on validated actors at safe points. Later systems follow the dependencies above.

### Continuation: Phase 14A

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Checkbox | UI layout, editor history, pointer ownership, UI queue | Button-only activation | Authored boolean, typed value event | `GameUI*`, `GameUIEditor`, `GameUIRenderer`, `ScriptApi`, `ScriptRuntime` | Extend version-1 widget tokens without changing older documents; reuse the modal/capture policy; toggle at dispatch; append typed read and validate subscriptions; rebuild ABI 55 and test demo DLL | Existing Game UI and scene-local handles | M |

After each implemented checkpoint: run `tests/RunScriptingTests.cmd` (builds real DLLs in four configurations) and Engine/MSBuild in isolated output directories; record the actual status in `PROMPT_LOG.txt` and document scope/limits. Keep the optional real IDE workflow opt-in. The headless host is not a substitute for interactive Vulkan/PhysX/audio testing.

## Delivered checkpoints and next migration

- Phase 1: the eight existing functional domains now have borrowed views (plus `Events` from phase 5). Legacy methods are forwarding entry points.
- Phase 2 (partial): safe-name/transform/activation/component/clone/destroy API delivered. Play-only parent/children are implemented; stable scene IDs are not exposed.
- Phase 3 (partial): catalog, Inspector, persistence and layer-filtered raycasts delivered. Collision matrix, visibility mask and shape casts are deferred.
- Phase 4 (partial): quaternion-backed world basis, movement, point/direction conversion and LookAt delivered. Play-only local poses and parent graph are implemented; explicit kinematic movement and teleport are deferred.
- Phase 5: typed bounded gameplay events delivered. Subscribers/queues are per Play runtime and cleared before DLL unload.
- Phase 6 (partial): single-object prefab format, project asset creation/instantiation, Hierarchy drag/drop and deferred script instantiation. No live instance links, subtrees, apply/revert or viewport placement.
- Phase 7 complete (7A-C plus collider coverage): live body operations, runtime kinematic and simulation/trigger shape toggles, filtered queries against primary box/sphere/capsule and cooked level shapes, and deferred rich collision/trigger callbacks. The original methods and legacy contact stream remain available. Collision matrix and visibility masks remain separate from the body API.
- Phase 8: project-local named inputs, axes and alternate bindings. Cooked Play samples retain legacy raw keys and deliver fixed edges once; see [InputAPI.md](InputAPI.md).
- Phases 9 and 20 (clock-first): named, component-owned timers and scaled/paused Play time; see [TimerAPI.md](TimerAPI.md). The clock was implemented here because timers must share the simulation pause and scale policy.
- Phase 10 (first checkpoint): copied Play cameras, selection/target/control, preserved editor settings, framebuffer projection and unprojection. Blends/shake require the separate render-pose layer below.
- Phase 11: named source controls, temporary 2D/spatial voices, fades and Play-scoped bus overrides through the existing audio graph.
- Phase 12 (first checkpoint): named skeletal playback, CPU timeline and explicit-clip markers/crossfades. Bone queries and legacy-mixer gameplay markers remain open.
- Phase 13A: frame-boundary replacement/reload of independent Play instance and camera snapshots over resident assets; see [SceneAPI.md](SceneAPI.md). Full level/world replacement and cross-scene object persistence are not implemented.
- Phase 17: versioned project-local save slots for scalar and vector values. This work does not depend on scene replacement because it never stores Play IDs.
- Phase 19: optional Awake, Enable, Disable and LateUpdate callbacks without moving existing callbacks. Cross-scene persistence still depends on scene ownership.
- Phase 22 (partial): `EventHealth` and `DamageDealer` demonstrate Play handles and events; `PrefabSpawner` demonstrates deferred prefab placement. Phase 23 has automated coverage of these delivered increments. The demo also includes Action Jump, Timed Prefab Spawner, Third Person Camera and Save Position; Phase 23 covers their DLL dispatch. Follow-on subsystems are listed under the remaining dependency gates.

For parented transforms and prefabs, introduce an optional **scene-local authoring ID** and parent authoring ID in the instance codec; preserve existing scene order and world pose during migration. Build/validate an acyclic graph before attaching scripts, not via a pointer into ImGui hierarchy data. Allocate a separate Play handle for each authoring ID at load. Preserve world pose on reparent; clear invalid or cyclic links with a diagnostic; forbid directly parented dynamic children until a physics-supported ownership policy exists. Apply hierarchy/group changes as a transaction at the frame boundary. Persist authoring IDs only, and allocate new IDs for every prefab instantiation. Keep the existing flat YAML valid when keys are absent. First prefabs should refer to a validated project asset/model and reuse the instance codec without modifying shared model/collider/material state. Stage all instances and validate assets before publishing; rollback failed instances as a group. Only then add editor Undo, drag/drop, apply/revert and Play spawn integration.

The collision-layer matrix is another independent prerequisite: store stable numeric layer slots and masks, then pass the masks to the PhysX filter shader separately from level/trigger/query role bits. Refilter on a safe boundary, preserve body state where possible, and regression-test legacy level/trigger behavior. Do not equate the current query mask with a collision mask.

## Continuation plan after gameplay events

1. Implement a Play-only parent graph in `ScriptRuntime`, preserving world pose on link/unlink and using quaternion-based local poses. Commit links at the existing frame boundary. Keep `AssimpInstance` in world space so rendering/PhysX consume the same transform; skip legacy movement/rotation writers for linked children and reject dynamic bodies at either end of a link. Delete a parent by detaching its direct children, not by implicitly deleting a subtree. Test world/local math, queued cycles, deletion, stale handles and Play restoration, then rebuild engine and DLLs.
2. Add a first prefab increment only after the transform gate: versioned project-relative assets using the instance codec, resolved before Play to avoid disk I/O from callbacks. Instantiate already-loaded model assets at the existing frame boundary, with lifecycle after Physics membership refresh. Keep asset authoring/instance-link concerns separate from runtime state; no persisted Play handles. Verify malformed paths/files, unknown models, and lifecycle before adding more editor operations.

### Next checkpoint: controlled PhysX body operations

Start with validated live dynamic and kinematic actors at the existing pre-simulation boundary, not a new physics backend. Preserve the character controller's ownership of rotation and gravity unless an explicit per-body override is introduced. Test impulses, teleports and kinematic targets against real PhysX in a separate headless test before extending contact payloads and shape queries. Leave the legacy `OnContact` contract unchanged. Persisted editor hierarchy and linked prefab instances remain separate authoring migrations.

#### Phase 7A implementation gate

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Effort |
|---|---|---|---|---|---|---|---|
| Rigid body state and commands | Velocity and force; static/dynamic/kinematic model settings | Controller owns linear XZ, angular rotation and gravity | Impulse, mass, damping, gravity override, sleep/wake, dynamic box angular control | `ScriptApi`, `ScriptRuntime`, `ScriptInstanceActor`, `PhysXWorld`, `VkRenderer` | Validate a live simulation body, dispatch typed values on the game thread, opt into rotation ownership only for boxes | PhysX SDK, existing body registry | M |
| Pose authority | Transform writes for non-dynamic objects; kinematic target loop | Level-ground probe | Explicit teleport and kinematic move | `PhysXWorld`, `ScriptRuntime`, `AssimpInstance`, `VkRenderer` | Teleport updates actor and instance immediately; movement publishes the desired pose for the next PhysX step; reject linked children and propagate validated parent poses | Play transform graph, existing PhysX step | M |
| Physics verification | Script-host and ABI tests | Engine x64 build uses PhysX | Automated SDK-backed body fixtures | `tests/RunScriptingTests.cmd`, `tests/PhysicsScriptingTests.cpp` | Run body APIs through the production binding and a headless PhysX scene; build the demo and rerun regression matrix | Bundled x64 PhysX DLLs and VS 2022 | M |
| Phase 7B query / contact expansion | Legacy raycasts and contact/trigger pair snapshots | Layer filtering for raycasts | Casts, multihit, rich enter/stay/exit, mask matrix, runtime body-type / collision changes | `PhysXWorld`, `ScriptRuntime`, project settings | Follow-up after body operation verification; preserve legacy `OnContact` | Explicit query/body policies, shape lifetime | L |

#### Phase 7B1: extended queries

Add a value-only query descriptor plus filtered engine bridge. Reuse the primary-shape layer channel; give trigger shapes query participation under a new role that neither legacy rays nor audio/hit-zone queries select. Treat level geometry separately from object layers. Resolve generation handles and optional tags before accepting an object in the PhysX prefilter so a pending-destroy object cannot occlude a valid result. Use blocking nearest-hit and streamed, bounded multi-hit collection; do not make a fixed touch buffer silently drop nearest results. Verify all casts/overlaps and filters in the existing real headless PhysX fixture before extending contact callbacks in a separate checkpoint.

#### Phase 7B2/7C design constraints

Keep the legacy once-per-frame pair diffs for `OnContact`. A separate copied PhysX contact record should carry counterpart identity, shape role and optional measurements, never a PhysX pointer into a DLL. Define how to preserve transient enter/exit pairs across multiple substeps and what exit data remains after a collider is removed. Revalidate actors at dispatch, then add real PhysX fixtures for persistent, sleeping, trigger, level and destroyed pairs. Runtime body-type switches and collision disabling require a separate policy for re-filtering, ownership and state restoration; neither is implied by the query filter switches.

#### Phase 7B2 implementation gate

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Effort |
|---|---|---|---|---|---|---|---|
| Rich collision / trigger delivery | Legacy pair set diff and PhysX callbacks | Level normals and trigger membership | Six optional lifecycle callbacks and copied payloads | `PhysXWorld`, `ScriptInstanceActor`, `ScriptTypes`, `ScriptRuntime`, `ScriptComponent`, `ScriptBehaviour`, `VkRenderer` | Queue edges as reported during substeps; generate at most one Stay per persistent pair per stepped frame; copy representative contact and pre-solver velocity; dispatch after fetch and revalidate each recipient | Existing fence boundary, generation handles, ABI bump | L |
| Actor / level removal | PhysX forgets released shapes; Runtime defers object deletion | Existing legacy diff delivers disappearance | Explicit rich Exit without a dead handle or stale samples | `PhysXWorld`, `ScriptInstanceActor`, `ScriptRuntime` | Keep only weak engine identities in the deferred queue; snapshot shape kinds; synthesize Exit on removal; omit payload measurements for Exit and for unreported (sleeping) measurements | Play lifecycle | M |
| Regression gates | SDK-backed headless physics test and DLL matrix | Real shape tests but no rich callbacks | Persistent, sleeping, trigger, level, chained substeps and destroyed counterpart tests | `tests/PhysicsScriptingTests.cpp`, `tests/ScriptingTests.cpp`, `projects/demo` | Verify production bridge, legacy compatibility, one-shot delivery and DLL rebuild | Existing x64 SDK/builds | M |

#### Phase 7C: live simulation toggles

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Effort |
|---|---|---|---|---|---|---|---|
| `SetKinematic` | Dynamic/kinematic actor creation and controlled pose commands | Both use `PxRigidDynamic`, but authored type currently drives legacy control | Live per-body state transition | `PhysXWorld`, `ScriptInstanceActor`, `VkRenderer`, `ScriptApi` | Flip the SDK mode without recreating the body; synchronize pose, CCD, inertia and angular locks; define explicit zero-momentum handoff; reject linked children and promotion of parents to dynamic | Existing body state/graph checks | M |
| `SetCollisionEnabled` | Separate PhysX primary simulation/trigger and query roles | Shape flags under host control | Live toggle of primary simulation or trigger participation | `PhysXWorld`, `ScriptApi` | Toggle only the relevant simulation/trigger shape flag; keep queries, motion, and model settings; close active pairs immediately in collector; verify re-entry on next step | Rich contact queue, PhysX shape lifetime | M |

Project collision matrix remains a separate settings/serialization checkpoint. Do not equate it with the instance-level switches or ray/shape query filtering.

#### Sidecar project collision policy and input action design

- Collision matrix: extend the existing project gameplay catalog with an optional symmetric 32-slot collision matrix (default all enabled). Keep level and query roles separate. Feed an immutable Play matrix to the PhysX filter, and explicitly refilter shapes when a runtime layer changes. Test scene files without project settings, live layer changes, triggers and level contacts before adding inspector/project controls.
- Input actions (delivered): preserve the raw GLFW snapshot and fixed-step edge consumption. Add a versioned per-project binding catalog and evaluate keyboard, mouse and gamepad bindings from one focused Play sample. Build edge tests for alternate bindings, focus loss and multiple fixed substeps before exposing the editor.

## Camera ownership migration (Phase 10)

Today `micCameras` and `micSelectedCamera` are read by rendering, mouse input, movement, the inspector, scene YAML and camera Undo. Sending script writes there would mutate editor-owned settings; replacing those pointers in place would also retarget existing Undo entries. First create independent Play camera copies and a per-session selection. Route only the renderer and Play input through those copies; leave inspector, YAML and Undo on the authored objects. Retain the current initial selection and support lookup by the existing authored names, with no format migration. Expose opaque, generation-scoped IDs and resolve targets through live GameObject handles, not indices or raw pointers in script code. Renderer phases that need the camera for movement and those that need it for bones/projection should take separate snapshots, so post-physics script changes can render in the same frame without mutating already recorded commands. Reuse the renderer's Vulkan projection for screen conversions rather than creating a second convention.

A later blend/shake pass needs a separate render-pose layer shared by the world view, first-person bone attachment, skybox and audio listener. Do not interpolate incompatible projection types or write transient shake into authored camera settings. Existing YAML is kept unchanged in both steps.

## Remaining dependency gates

- Full world replacement (13B) still needs a Play-only resource owner for level, model and environment assets. The delivered `LoadScene` in 13A switches instance/camera snapshots over existing resources. Never call the destructive `.acfg` loader from scripts. Game UI (14) follows input routing and Play ownership rather than reusing editor windows.
- Animation (12): add an opt-in final bone pose cache after GPU/IK completion, and publish legacy mixer markers from clip-specific crossed intervals. Avoid more synchronous reads or inferred events from blend snapshots.
- Rendering (15) needs a Play environment snapshot and per-instance material indirection; shared model/material changes in callbacks are not an instance API. Stage descriptor updates at the fence boundary, and retire replaced resources after all referencing frames finish. Navigation (16) can build on PhysX and the existing triangle graph; agent radius, clearance and dynamic avoidance require a separate representation/validation step before offering guarantees.
- Debug (18A) now batches bounded wire primitives with Play-clock lifetimes and read-only depth/overlay rendering; see [DebugAPI.md](DebugAPI.md). Phase 18B adds projected labels; depth-occluded text remains outside that implementation. Property references (21) need stable serialized asset/scene identities; additive numeric types are a separate codec change. Add runnable examples and regression coverage (22/23) at each verified checkpoint, not stubs for planned APIs.

## Phase 11 implementation checkpoints

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Effort |
|---|---|---|---|---|---|---|---|
| Inspector sources | Queued Play/Stop, gain, emit events; per-instance miniaudio graph and optional HRTF | Editor mixer and activity-driven loops | Pause/resume, status, pitch, loop, position and fades | `AudioManager`, `ScriptInstanceActor`, `ScriptRuntime`, `ScriptApi` | Keep authored properties and existing source lifecycle. Apply overrides on live voices, retain authored gain as fallback, run fades as independent gain envelopes. Crossfade starts only after the destination voice starts. | Existing audio graph, Play cleanup | M |
| Temporary voices | Scene sound assets and project-relative asset resolver | Existing emitter spatialization and buses | 2D/3D one-shots with bounded lifetime | `AudioManager`, `VkRenderer`, `ScriptHost` | Snapshot project paths at Play start, use miniaudio resource manager for asynchronous streaming, initialize graph on the game thread after data-source readiness, reuse spatial path, drop completed, failed and orphaned voices. | Asset resolution and actor membership | M |
| Mixer and verification | Music/Effects/Dialog groups | Editor mix stores integer volumes | Play-scoped mutes/overrides and execution through real Miniaudio | `AudioManager`, `VkRenderer`, `tests` | Reset overrides at Stop without changing authored mixer state; add PCM-rendering tests in no-device mode and run the real Script DLL matrix. | No-device miniaudio graph and bundled Steam Audio/PhysX | M |

## Phase 12 first checkpoint: animation timeline

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Effort |
|---|---|---|---|---|---|---|---|
| Named skeletal clip control | Numeric playback, pause, speed and legacy idle/action mixer | GPU lookup samples all clips on a shared coordinate range; Assimp stores duration in ticks | Exact name lookup, duration in seconds, seek, progress, crossfade | `AssimpModel`, `AssimpInstance`, `ScriptInstanceActor`, `ScriptApi` | Keep legacy APIs and mixer. Store explicit script-owned time in seconds, convert to the existing lookup range; use the two GPU clip channels for transitions between explicit clips. | Imported skeletal clips, existing GPU mixer | M |
| Gameplay animation events | Separate audio marker editor and audio event routing | Dominant legacy clip may change within one frame | Authored gameplay events and safe script dispatch | `InstanceSettings`, `YamlParserTypes`, `Inspector`, `VkRenderer`, `ScriptRuntime` | Add version-tolerant optional marker data without repurposing existing audio markers; copy crossed marker values once per animation advance and dispatch outside renderer iteration. Start with explicit scripted clips to avoid inventing crossings for the legacy mixer. | CPU timeline, existing scene serialization and Undo | M |
| Bone queries | GPU skeletal matrices and first-person readback | No shared CPU snapshot of all final bones | Script-safe bone queries | `VkRenderer`, bone compute pipeline | Separate checkpoint: demand-driven sampled/cached output, no additional synchronous reads from gameplay callbacks. | GPU lifetime/fences and final IK transforms | L |

## Phase 19 lifecycle checkpoint

Keep `BeginPlay`/`EndPlay` as the legacy Start/Destroy adapters. Add no-op optional Awake/Enable/Disable/LateTick entry points; do not construct inactive or disabled slots early. Track initialization, effective enablement, Start and callback health independently. A slot wakes once on first initialization; re-enabling does not recreate it or restart it. Reconcile Disable on committed membership/slot changes, and Enable only after the renderer refreshes physics and before ordinary updates. Stop and removal dispatch Disable then EndPlay and release instances before the DLL. LateUpdate runs after contact, event, timer and animation dispatches, before camera/geometry snapshots, without changing the existing relative order of FixedUpdate, Update and physics. The current editor scene loader still ends Play; cross-scene persistent objects and native live reload require a future world ownership migration.

## Phase 13A: transactional Play scenes on the resident world

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhängigkeiten | Geschätzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Runtime load/reload | Engine frame fence; Play binding and deferred queues | Instance/camera YAML and shared model/level ownership | Play-only scene replacement | `ScriptRuntime`, `ScriptApi`, `VkRenderer`, `PlayCameras`, `PlaySceneAssets` | Index versioned `Assets/Scenes/*.scene.yml` at Play start. Stage instances, camera copies and bindings using resident assets. Commit at the existing post-fence frame boundary. Capture the editor entry scene for in-memory reload. | Shared model/level residency, Play camera copies | L |
| Runtime lifecycle isolation | Stop before DLL unload; audio/PhysX cleanup | Existing renderer Play restore | Cross-scene teardown without ending Play | `ScriptRuntime`, `VkRenderer`, `AudioManager` | End outgoing scripts, retire contact/input/event state and scene voices, detach old instances, then initialize physics and start incoming scripts. Keep the module lease, Play clock and SaveData in memory. Restore original editor instances, selection and behavior manager on Stop. | Lifecycle/clock, save slots, existing update boundary | L |
| Full world replacement | Editor loader for `.acfg` | No transactional level/GPU loading | New level geometry/materials, async streaming, persistent object transfer, additive unload | `YamlParser`, `VkRenderer`, `PhysXWorld`, asset loaders | Keep explicitly unsupported in 13A. Requires Play-owned Vulkan/PhysX world resources and rollback; never call the destructive editor loader as a fallback. | Scene resource ownership | XL |

Acceptance: missing/invalid assets and failed preparation do not stop the old runtime; a successful commit invalidates old handles and runs old `Disable`/`Destroy` before new `Awake`/`Start`. Physics membership and camera selection must be ready before Start. Exercise assets, lifecycle, queue cancellation, stale handles and an actual demo DLL in the headless suite; build Debug/Release x64 separately. Do not claim interactive renderer validation from those tests.

## Phase 18A: script debug draw

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Aufwand |
|---|---|---|---|---|---|---|---|
| Logging | Logger and legacy `Log` | Script class prefix | Severity methods | `ScriptApi`, `ScriptRuntime` | Preserve legacy output and add Info/Warning/Error through the same logger | Script host ABI | S |
| Geometry | Vulkan line pass and depth states | Editor physics overlays | Play debug queue, primitive generation and category filters | `ScriptRuntime`, `ScriptDebugDraw`, `VkRenderer`, `UserInterface`, `LinePipeline` | Bounded scene-local value queue; reuse line shaders with read-only or disabled depth. Upload into one persistently mapped buffer only after the render fence. Filter by fixed category bits in View menu. | Play clock, line pass | M |
| Text | Editor fonts and projection | No depth-tested world-text renderer | Script world labels | Renderer/UI | Separate checkpoint; do not pretend editor text is depth-tested geometry. | Font and label rendering policy | M |

Tests: validate geometry, clipping input bounds, queue capacity, pause/duration, stale callback views, scene/Stop cleanup and a sample from the real DLL. Build Debug/Release and run the existing headless matrix.

## Phase 18B: world-anchored debug labels

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Aufwand |
|---|---|---|---|---|---|---|---|
| DrawText | Play projection, ImGui font atlas, debug batch | Lifetime and category rules for geometry | Owned text commands and viewport overlay | `ScriptApi`, `ScriptRuntime`, `ScriptDebugDraw`, `VkRendererScriptDebug` | Copy bounded UTF-8 into existing batch, sample once for both passes, project in the current Play frame and clip overlay to its viewport. No per-label GPU resource and no depth-occlusion claim. | ABI, camera projection, ImGui draw lists | S/M |

Verify text ownership, invalid UTF-8, filtering, lifetime, scene/Stop cleanup and real demo DLL. Leave depth-occluded text to a future 3D text renderer.

## Phase 21A: additive numeric ScriptValue types

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Aufwand |
|---|---|---|---|---|---|---|---|
| Numeric properties and values | Typed properties, metadata, variables, events, Undo, YAML | Separate SaveData supports wider numeric types | double, vec2, vec4 in ScriptValue | ScriptTypes, ScriptSerialization, ScriptInspector, ScriptModule | Append alternatives and tokens; validate finite values and component bounds; use the existing Inspector and Undo path; test serialization and a real demo DLL | ABI rebuild | M |
| Typed references | Runtime handles and existing asset resolvers | Project-relative asset names | Authored IDs and picking | Scene codec, Inspector, asset resolver | Separate migration; never serialize play handles | Persistent identity | L |

## Phase 21B: structured value types

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Aufwand |
|---|---|---|---|---|---|---|---|
| Color, quaternion, enum | Value registry, YAML, Inspector Undo | vec4 and int are untyped substitutes | Dedicated values and widgets | ScriptTypes, ScriptRegistry, ScriptSerialization, ScriptInspector | Append tokens, validate RGBA and unit rotations, use stable integer enum codes with labels declared in property metadata | ABI rebuild, existing Inspector | M |

Validate round trips, rejected values, name-independent enum persistence, and property overrides through a real DLL. Do not mix authored reference identity into this checkpoint.

## Phase 10B: Play camera presentation

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Umsetzung | Abhängigkeiten | Aufwand |
|---|---|---|---|---|---|---|---|
| Camera blend and shake | Isolated Play cameras, active camera target and Vulkan projection | First-person bone pose and follow camera pose are evaluated in the renderer | Time-based rendering effects that do not write into the camera controller | `PlayCameras`, `VkRenderer`, `ScriptTypes`, `ScriptApi`, demo and tests | Activate the destination controller immediately, blend from the last unshaken presentation (including interrupted blends), then add bounded local shake to the result. Consume scaled time; use the composed view for rendering and projection queries. Reject mixed projection blends rather than interpolate incompatible matrices. | Phase 10A and Play clock; no new renderer resources | M |

Verify live follow during a blend, projection consistency, restart/cut/scene cleanup, invalid handles/values, both lens modes and the real script DLL. Leave gameplay input and the audio listener on the destination controller; the visual effect must not move objects or modify authored camera settings.

## Phase 12B: CPU bone queries

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Umsetzung | Abhaengigkeiten | Aufwand |
|---|---|---|---|---|---|---|---|
| Bone pose | Imported channels, GPU lookup table sampling, bone parents, instance world matrix | Two-channel locomotion and explicit clips share current lookup indices | Callback-safe position, rotation and matrix queries | `AssimpAnimClip`, `AssimpAnimChannel`, `AssimpInstance`, `ScriptInstanceActor`, `ScriptRuntime`, `ScriptApi` | Index channels by bone ID on import; sample the two current lookup channels and compose the same parent chain as skinning, without inverse bind, additive head pose or GPU IK. Reuse the production binding in tests. | Current animation timeline and host ABI | M |

Tests: parent multiplication, world transform, lookup endpoints, explicit seek, blend, invalid data and handles, no-model cases, and an actual script DLL. No GPU readback or callback-time asset loading.

## Phase 12C: legacy mixer gameplay markers

Reuse the explicit clip interval sampler with the legacy mixer's shared lookup clock. Sample only the dominant clip during stable locomotion or action playback; skip state/dominant-clip switches and blend-only transition states rather than synthesize crossings from unrelated timelines. Legacy looping does not synthesize `AnimationFinished`. Use a serialized per-marker opt-in so existing scenes do not gain extra callbacks. No changes to the event format, audio markers, or script ABI. Test both stable states, dominant channel switches, wraps and skipped transitions.

## Next migration gate: authored identity before persisted links

The editor list ID (`GameObjectHierarchy`) is assigned on insertion and used for selection/Undo; Play uses a generation/serial handle. Neither is a serialized identity. Add a separate, optional stable entity key to `InstanceSettings` and to both the `.acfg` emitter and `ExtendedInstanceSettings` codec. Allocate keys for unkeyed legacy objects at authoring load/add, preserve them on save/rename/reorder/Undo, and allocate a different key for every copy/clone/prefab instance. Validate uniqueness before linking; warn and repair malformed/duplicate authoring keys without reassigning valid ones or implicitly resolving ambiguous references. Clear scene identity when capturing a standalone prefab. This migration must preserve flat scenes and must not read or write Play IDs.

Only after identity round-trips: persist optional parent keys and validate the graph before initial `Awake`; share the Play hierarchy's world-pose and dynamic-body restrictions. Then build subtree prefab import/linking and object-reference selection on that contract, instead of introducing additional incompatible ID types. Tests should exercise both scene writers, legacy migration, renaming/reordering, cloning and Undo, malformed keys, stale Play handles and failed graph preparation.

### Authored identity implementation checkpoint (Phases 2/21, foundation)

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Umsetzung | Abhaengigkeiten | Aufwand |
|---|---|---|---|---|---|---|---|
| Stable object key | Temporary editor IDs and generation-scoped Play handles | Both scene writers share instance metadata | Durable, non-editable authoring identity | `SceneObjectIds`, `AssimpInstance`, `VkRenderer`, `YamlParser*`, `PrefabAssets`, `PlaySceneAssets`, `ScriptInspector` | Use Windows GUIDs stored as canonical strings under `object-id`. Retain valid unique IDs; repair missing/malformed IDs and replace **all** copies of an ambiguous ID. Reuse the instance through edit history, never copy identity in settings or prefab assets. | Existing Ole32, no SDK ABI change | M |

Use a separate initialization operation so generic settings edits and Undo snapshots cannot overwrite identity. Generate new IDs before publishing editor instances; retain only explicitly authored keys in Play scenes. Test YAML writers, migration (including duplicates and case), settings edits/Undo, authored scene validation and prefab identity isolation. Parent links and script-facing references are a subsequent checkpoint.

### Authored parent links (Phases 2/4)

Persist optional scene-local `parent-id` alongside the existing world-pose fields in both writers. Add an Undo-backed parent selector in Gameplay Object. Validate the candidate graph without touching transforms, using the same 64-edge cap and non-dynamic restriction as Play. Resolve authored keys to binding indices during scene staging (including hidden objects); restore with the existing world-preserving reparent primitive before any lifecycle callback. Drop invalid/dangling links without affecting world poses. Undo of deletion can recover a link during the same editor session; saving without its target omits it. Single-object copies and standalone prefab assets do not inherit an external parent. Keep editor viewport motion and the flat hierarchy tree unchanged in this checkpoint; SDK ABI stays unchanged.

### Editor hierarchy tree (Phases 2/4)

Build a display forest from the validated scene-local parent links without reordering renderer indices. Keep ImGui IDs independent of tree depth, preserve viewport selection, and use deferred Undo-backed parent edits from both hierarchy drag/drop and Inspector. Retain deleted object rows for Undo so restored links are visible. Leave viewport transform inheritance to its own checkpoint.

Next gate: Edit viewport inheritance needs a transaction that captures the edited root and every affected descendant for Undo/Redo. Audit the Inspector, gizmo, physics preview and settings-container writers before sharing Play pose composition; do not infer parent motion by comparing arbitrary frame snapshots or emit independent undo records for descendants.

### Edit-mode subtree transform transaction

The Inspector instance sliders/reset and viewport middle-button manipulation are the authored pose writers. Capture the selected root and validated descendants at gesture start; calculate each preview from the captured pose using the same quaternion/uniform-scale math as Play, then publish only after validating every result. Record pose-only before/after values in one existing history entry, so unrelated instance settings and authoring IDs are untouched. Finish or discard the gesture at input/lifecycle boundaries. View-mode physics and gameplay transforms keep their current ownership.

### Phase 21C: scene-local Script GameObject references

Append a typed `GameObjectReference` to ScriptValue, preserving existing YAML tokens. Reuse the authored GUID validator and existing property/variable editors. Resolve by GUID in the current Play world, reject ambiguity, never serialize a transient handle and never give dynamic copies an authored key. Add an Inspector selector, a DLL demo and tests for serialization, missing/destroyed/inactive targets and reload. Asset references have different resolution rules and remain separate.

### Phase 21D: drag-and-drop for object references

Reuse a single revision-scoped Hierarchy payload for reparenting and reference fields. Validate its size, scene/project revisions, live source membership, and authored identity. Reject writes to read-only fields. Store only the authored GUID and commit through the same instance-settings history as the picker. Test payload rejection and reference Undo/Redo; no SDK ABI change.

### Phase 21E: typed prefab, scene and audio references

Append three value types and forward typed API calls to the existing Play asset catalogs. Keep each catalog's current identifier namespace. Inspector fields accept explicit IDs or a matching file from Project drag/drop, validated against the active project and existing asset resolver. No automatic import, filesystem access in script callbacks, or new loader. Test old tokens, typed API dispatch, mismatched/stale drops and an existing demo DLL.

### Phase 21F: references to resident project models

Append `ModelAssetReference` and connect it to the existing deferred spawn lifecycle. Resolve its Assets-relative path against a resident model index built during Play setup (shared with scene asset preparation); do not fall back to the legacy filename lookup or import on demand. Reuse typed property serialization and Project drag/drop. Validate both API and host lookup, and exercise an actual demo DLL. Leave material and texture references for renderer APIs that can consume them.

Build note: the ABI 32 variant and new host binding exceeded MSVC's section limit in `VkRenderer.cpp` (C1128). The Play-world bridge now lives alongside the scene staging code in `VkRendererPlayScenes.cpp`; no global compiler flag was added.

### Phase 15A: Play environment overrides

Introduce a callback-scoped `Rendering()` domain. Store optional fog density, main light color/intensity and skybox visibility in ScriptRuntime, resetting per scene and on Stop. Compose over the renderer's existing frame inputs after time-of-day lighting; do not write authoring settings or bypass skybox resource/projection guards. Validate finite ranges and reject teardown/inactive mutations. Exercise lifecycle reset and an opt-in demo through a loaded DLL.

### Phase 15B: Play point-light overrides

Extend the existing atomic Rendering override set with an optional bounded list of world-space point lights. Unset means authored lights; an empty list disables them. Reuse the current renderer validation and 32-light uniform layout, leave editor markers/YAML untouched, and verify limits, rejected writes and resets through lifecycle tests and a DLL demo. No shader or asset changes.

### Phase 15C: per-instance model visibility

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Estimate |
|---|---|---|---|---|---|---|---|
| Scene lighting | Environment and point-light overrides | Visual Vulkan acceptance | — | `ScriptRuntime`, `VkRenderer` | Preserve existing behavior; verify with regression suite | Existing scene uniforms | Small |
| Model visibility | Per-model instanced draws | `GameObject.SetActive` removes objects from simulation and cannot be reused | Render-only per-instance switch | `ScriptApi`, `ScriptRuntime`, `ScriptInstanceActor`, `AssimpModel`, `VkRenderer` | Store an unsaved flag on the existing instance; build visible draw ranges after script callbacks and retain original SSBO indices via Vulkan `firstInstance` | Existing static/skinned/morph draws and callback guards | Medium |
| Material, texture and shadow control | Shared model/mesh descriptors | No per-instance material contract | Safe material overrides and shadow controls | `AssimpModel`, shaders and Vulkan pipelines | Defer; different ownership and GPU layout work | Material-instance design, visual validation | Large |

Use the existing host and generation-checked handles. Read/write the model flag without changing scene membership, physics, or animation. Restore it during actor teardown and keep clones/new scenes on their default. Test the actual Assimp bridge, the CPU draw-range algorithm, lifecycle/invalid handles, and the existing demo DLL. Build Debug/Release x64 and run the scripting matrix; report Vulkan acceptance separately.

### Phase 15D: per-instance material color tint

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Estimate |
|---|---|---|---|---|---|---|---|
| Material color | Imported vertex colors and diffuse textures | Shared material per mesh | Isolated script tint | `ScriptApi`, `ScriptRuntime`, `ScriptInstanceActor`, `VkRenderer`, six Assimp vertex shaders | Add a linear RGB multiplier to the existing per-instance SSBO; retain selection data and common world indices | Existing upload/descriptor refresh; rebuilt SPIR-V | Medium |
| PBR parameters and asset swaps | Shared diffuse texture descriptors | No per-instance PBR contract | Roughness, metallic, opacity, texture swaps | Material/renderer subsystem | Defer instead of exposing unsupported fields | GPU/material design and visual acceptance | Large |

Use a white default and Play-only state, reject non-finite/out-of-range input and reset on teardown. Keep the CPU and std430 layouts explicit. Verify the host bridge, demo DLL and SPIR-V; leave interactive rendering acceptance separate.

The renderer review also identified a pre-existing index mismatch: the morph shaders use the world-instance slot, while the CPU packed morph data into animated-only slots. Use the world-instance slot for morph data; keep animated-only indexing for the compute animation buffer.

### Phase 15E: Play fog and ambient light

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Estimate |
|---|---|---|---|---|---|---|---|
| Fog | Density override and lighting-derived fog | Density zero disables fog but replaces the configured value | Independent enable and RGB overrides | `ScriptTypes`, `VkRenderData`, `VkRenderer`, Assimp lighting shaders | Extend atomic environment overrides; derive effective density and color in the renderer | Existing scene UBO and Play lifecycle | Small |
| Ambient light | Main-light-derived fill | No independent control | Linear RGB ambient override | Same | Use final ambient contribution in lighting shader; retain the legacy default | Existing scene UBO; rebuild affected SPIR-V | Small |
| Exposure and skybox assets | Skybox visibility | No common exposure or Play skybox replacement | Full-frame exposure and skybox changes | Scene/skybox/lighting passes | Defer instead of implementing incomplete mesh-only exposure | Full scene compositor, resource lifetime | Large |

Use the existing environment replacement/clear semantics, preserve editor and default output, and keep the uniform field offsets unchanged. Test CPU composition, invalid write atomicity and scene-reset behavior, exercise the demo DLL, and validate Assimp SPIR-V and shader stage interfaces.

## Continuation: native Game UI and typed UI textures

The baseline table above describes the original audit. See `GameplayScriptingOpenWork.md` for current status.

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Game UI (14) | Canvas, layout, Vulkan overlay, authoring/undo, pointer buttons and progress binding | Script API and device/editor acceptance | Extended widgets and generalized widget events | `GameUI.*`, `GameUIRenderer.*`, `GameUIEditor.*`, `ScriptRuntime` | Record delivered scope; rerun UI tests | Play runtime/scene catalog | S (verification) |
| Texture properties (21G) | String-based UI image setter, bounded resident image catalog, reference codecs and drag/drop | Only authored UI image keys prepared for Play | Typed UI texture reference and setter | `ScriptTypes`, `ScriptSerialization`, `ScriptApi`, `ScriptInspector`, `Project` | Append type/token, reuse catalog and host call, bump ABI, exercise demo DLL and rejection paths | Existing UI and property pipeline | S |
| Model materials (15/21) | Per-instance tint and visibility | Shared Assimp materials | Material assets, GPU-safe per-instance textures/PBR | Model/material buffers, descriptors, Vulkan renderer | Defer until resource ownership and renderer integration are defined | Renderer synchronization | L |

Do not load new GPU resources from callbacks or have property overrides silently preload textures. Rebuild Engine Debug/Release and Script DLLs, run both test suites, then record actual checks and limits.

## Next navigation checkpoint (Phase 16, design only)

Reuse the level's 3D triangle representation, slope filtering and debug lines. `PathFinder` already builds a ground graph from `TriangleOctree`; `VkRenderer` couples legacy following to transient renderer indices, movement/animation settings and per-frame graph queries when triangle IDs change. The Inspector and both YAML writers already retain the legacy navigation flags. Keep the legacy follower intact and do not expose its transient IDs or present its permissive neighbor tests as clearance/obstacle avoidance.

1. Start with a read-only world-space query against a versioned CPU snapshot of the level. Validate endpoint projection within a finite height/distance, reject degenerate triangles and disjoint floors, and use bounded search with real shared portals (or separately validated step links). Test disconnected islands, overlapping floors, slopes and budgets without Vulkan. Reuse existing debug batching; no new renderer dependency.
2. Add script-controlled agents separately. Own destinations and cached paths by Play handle, arbitrate legacy/script motion explicitly, and publish results only for the matching world revision and request. Keep dynamic bodies under PhysX ownership. A worker, if introduced for large searches, must receive owned CPU data and no renderer, actor, or DLL callback references.
3. Evaluate Recast/Detour when agent radius, clearance, slope/step profiles or tiled obstacle updates are required. The existing triangle-center path alone does not provide these guarantees; adopting a library would require a build pipeline and tests on authored levels. Do not claim obstacle avoidance until swept movement and collision behavior are verified.

**16A delivered:** The read-only query uses an immutable Play snapshot prepared from the loaded level triangles, with slope filtering and manifold shared-edge portals. It bounds synchronous work and caches repeated results; it does not change legacy movement. See [Navigation API](NavigationAPI.md). For 16B, validate mover ownership and clearance against real level and PhysX fixtures before exposing destination/agent controls. A conservative point path is not a movement contract.

## 16B: conservative PhysX path following

Use one controlling script component per unparented authored kinematic simulation body, with no hierarchy links. Keep queries from 16A and preserve the vertical distance between the actor origin and the projected path (a collider's local offset is not the actor origin). Store copied endpoints and state on the Play actor, release it before the controlling component or the world goes away, and gate legacy movement and manual pose writes while navigation owns the actor. A stopped/blocked route retains ownership until explicitly disabled. Reject body mode/shape-changing commands while owned rather than silently mixing motion writers.

Run movement before each PhysX substep, never in `simulate`/`fetchResults` callbacks. Sweep the existing primary convex collider from the current PhysX pose, including its local offset and scale, against opted-in solid simulation shapes and the level. Fail closed on initial overlap or missing physics prerequisites. Do not slide, teleport, change collider parameters, or assert agent-radius clearance for the entire route. Later agents must query the earlier kinematic targets in the same substep. Verify in headless fixtures using the real PhysX path (including a wall, a dynamic blocker, a trigger, and authored body settings); keep editor and scene schema unchanged in this checkpoint.

## 16C: authored defaults for the kinematic follower

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Agent defaults | Play-owned speed and stopping distance | Runtime setters only | Undo-backed Inspector defaults and YAML roundtrip | `InstanceSettings`, `ScriptInstanceActor`, `ScriptRuntime`, `YamlParser*`, `ScriptInspector` | Save an optional profile on the instance; initialize the follower only when a script acquires control | Existing PhysX follower and Inspector history | S |
| Agent shape and avoidance | Real collider sweep per PhysX substep | Stops on obstacles | Clearance planning, step links, active avoidance | `GroundNavigation`, `PhysXWorld` | Keep actual collider as the source of truth; defer unsupported controls | Level and PhysX integration tests | L |

Use the existing ranges, leave old documents on 16B defaults, and use one codec for both YAML writers. A profile is not an enable bit and must not change legacy movement, body geometry or the SDK ABI. Apply script setters only to the current ownership. Validate malformed profiles, Undo/Redo, prefab and Play-scene loading, and ownership/override behavior in the real PhysX test. Run the existing Engine, DLL and test builds.

Next gate: run the interactive acceptance in `NavigationAPI.md` on an authored level before introducing agent steering or planning by radius. Acceleration and turning can be separate from clearance/avoidance, but any turned pose must account for the full collider, not just sweep its center along the path. Do not reuse the centerline graph as proof of traversability or expose controls that the follower cannot honor.

## 16D: optional acceleration, without steering

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Agent acceleration | Fixed-step swept translation | Constant target speed | Optional speed ramp | `ScriptRuntime`, `ScriptApi`, `GroundNavigation`, `ScriptInspector`, `YamlParserTypes` | Ramp scalar speed at the existing PhysX fixed step; keep the existing swept move and stop clamp. Default 0 preserves immediate speed. Reset ramp on replacement, stop, blockage and arrival. | Existing kinematic follower; no renderer or collider changes | S |
| Turning / clearance | Fixed orientation, actual collider sweep | Collision blocks translation | Safe rotation and routes for a given collider | `PhysXWorld`, `GroundNavigation` | Leave separate; validate with authored levels before adding steering | Rotational collision checks and interactive acceptance | L |

Use the existing profile and Undo path; append a navigation command and bump the SDK version so new DLLs cannot silently request an unsupported command on an older host. Test legacy and authored profiles, pause, restart and blocked/resumed motion using real PhysX. Do not claim interactive editor or Vulkan acceptance from headless tests.

## 16E: optional approach braking

| Function | Present | Missing | Files | Plan | Dependencies | Estimate |
|---|---|---|---|---|---|---|
| Braking at destination | Start ramp and exact stopping-distance clamp | Gradual approach | `ScriptRuntime`, `GroundNavigation`, `ScriptApi`, `ScriptInspector`, `YamlParserTypes` | Apply an opt-in fixed-step speed cap based on the remaining route, preserving sweep and exact final clamp. Zero preserves old behavior; immediate stops remain immediate. | Existing follower and YAML/history | S |
| Turning and clearance | Translation sweep | Rotation and clearance-aware planning | `PhysXWorld`, `GroundNavigation` | Leave out of this checkpoint; requires separate physics and authored-level validation | Interactive acceptance, shape-aware design | L |

Test approach speed at fixed steps with real PhysX, stop distance and invalid values, roundtrip both YAML writers and exercise the command through the demo DLL. Append the command, bump ABI and rerun Engine builds and both test suites.

## 16F: optional yaw along the route

| Function | Present | Missing | Files | Plan | Dependencies | Estimate |
|---|---|---|---|---|---|---|
| Agent heading | Fixed orientation and swept translation | Opt-in heading | `PhysXWorld`, `ScriptRuntime`, `ScriptApi`, `ScriptInspector`, `YamlParserTypes` | Bound world-Y turn per substep; use the same target pose for render and simulation, only for a single centered upright rotationally symmetric collider. Revalidate at the movement boundary. | Fixed-step follower, existing inspector history and YAML | M |
| General rotating colliders | Translation sweep | Safe rotation for boxes/offsets and avoidance | `PhysXWorld`, `GroundNavigation` | Reject unsupported shapes; no endpoint-only overlap shortcut. | Rotational clearance and authored-level validation | L |

Use shortest yaw toward horizontal movement, couple successful yaw and translation into one accepted target, and restore authored rotation on Stop. Default zero preserves older levels, append a command and bump ABI. Test physics pose, unsupported shapes, shortest direction, route state and serialization.

Next navigation checkpoint (design only): prototype clearance-aware routing without changing the existing point-query contract. First add an authored-level fixture with two portal routes (one too narrow), a low ceiling, and a movable obstruction. Portal width alone cannot establish clearance inside the adjacent triangles, and a blocked sweep must not be interpreted as a proven alternate route. Compare a conservative CPU clearance graph with a versioned Recast/Detour bake against the fixture, including scale and floors. Keep dynamic blockers authoritative at sweep time and do not claim auto-rerouting until a candidate route has independent clearance tests.

## 16G: collider-checked route acceptance (not rerouting)

| Function | Present | Missing | Files | Plan | Dependencies | Estimate |
|---|---|---|---|---|---|---|
| Candidate clearance | Point path and per-step collision rejection | Preflight the candidate | `ScriptRuntime`, `ScriptApi`, `ScriptInstanceActor`, `PhysXWorld` | Add a separate checked destination request; sweep the actual primary collider along the full candidate at the current pose and ground offset, with a shared per-frame query budget. Reject atomically on obstruction or budget limits. | Existing receiver ownership and safe game-thread query timing | M |
| Alternate routes | One bounded A* point path | Clearance-aware alternatives and dynamic avoidance | `GroundNavigation` | Leave point graph and legacy setters unchanged. Use headless cooked terrain and real PhysX obstacles to establish what preflight guarantees. | Separate planner, authored-level integration | L |

## 16H: opt-in alternate routes on the existing ground graph

| Function | Present | Missing | Files | Plan | Dependencies | Estimate |
|---|---|---|---|---|---|---|
| Alternate candidate | Preflight of a single route | Search around a blocked connection | `GroundNavigation`, `ScriptRuntime`, `VkRendererPlayScenes`, `ScriptApi` | Run bounded A* on shared-edge midpoints, connecting only through a common face. Reject each directed segment using the actual primary collider and reuse the per-frame sweep budget. Commit only a fully checked route. | Existing immutable ground snapshot and PhysX query bridge | M |
| Automatic replanning / full clearance | Per-step runtime sweep | Continuous replanning and routing beyond sampled midpoints | Navigation and PhysX | Leave separate. Expose one explicit request, without modifying old point queries or candidate preflight. | Authored-level and interactive acceptance | L |

Test a blocked direct connection with a clear alternate, an unreachable case, budget exhaustion and retry, and movement along the accepted result with real PhysX. Keep host callbacks synchronous and internal; never cache obstacle results across requests. Bump ABI and rerun Engine builds, DLL matrix and both test suites.

## 16I: one-shot opt-in replanning after a blocked sweep

| Function | Present | Missing | Files | Plan | Dependencies | Estimate |
|---|---|---|---|---|---|---|
| Replan on block | Explicit checked alternate search | Bounded automatic retry | `ScriptRuntime`, `ScriptApi`, `ScriptTypes`, demo and tests | An owner can enable one attempt per explicitly accepted route. Queue only on rejected translation and process after the next gameplay Update, sharing the existing search and sweep budgets. Stop, replacement, disable and teardown cannot leave a stale request. | Existing alternate planner, ownership and fixed-step sweep | M |

Default off; no repeated polling of blocked routes. A failed search preserves the route and Blocked status. Test replacement/budget/failure and successful PhysX detour with a moved blocker. Bump ABI; run engine builds and tests.

## 16J: collision-checked turning for upright single colliders

Keep the centered sphere/upright capsule fast path. For a box or a horizontal offset, sweep a conservative world-upright box around the midpoint orientation, expanded in X/Z by a bound on the angular motion of every shape point. The fixed-step check must reject without changing pose. Checked route planning with turning uses a full-yaw envelope for these shapes, since it does not predict every future facing. Leave tilted bodies and extra shapes unsupported. No script command or ABI change. Test accepted/rejected poses, preservation on rejection and conservative preflight with real PhysX.

## 16K: tighter conservative bounds for a single yaw step

Replace uniform horizontal padding with exact per-axis maxima for the centered upright box over the angular interval, plus independent conservative bounds for the collider-center offset. For spheres and upright capsules the shape radius is yaw-invariant; only the offset needs margin. Keep vertical extent, full-yaw route preflight, supported body types, API and ABI unchanged. Test a narrow passage admitted by the new bound and ensure the old collision/rejection fixture still holds.

## 16L: opt-in interval replanning for temporarily blocked routes

Add a runtime-only owner setting for a scaled-time interval. Reuse AlternateDestination and its shared budgets after Update; on failure leave the route Blocked and wait for the next interval. Delay the first periodic attempt as well, never search while paused, and preserve the cooldown across automatically accepted routes. Zero returns to the existing one-shot setting (if enabled) or manual operation. Stop/Resume, route replacement and ownership release keep their existing cancellation behavior. Verify repeated failure, later recovery in PhysX, no early query and unchanged one-shot behavior. Bump ABI and run builds and test suites. No continuous local steering is claimed.

## 16M: opt-in obstacle lookahead before the next corner

Add a runtime-only lookahead distance and a bounded read-only primary-collider sweep before movement. Filter like the existing step sweep; cap speed from available space ahead and stop with a small buffer. Never aim past the next waypoint. Keep the actual swept translation/turn as the authoritative check, route through the existing Blocked/replan transition, and fall back to the existing step behavior on unavailable probes or exhausted prediction budget. Test early slowing, stopping and clear-route compatibility with real PhysX. No local lateral steering or ABI-compatible binary extension is claimed.

## 16N: opt-in local detour inside a single walkable face

Add a bounded fallback to the checked alternate planner, also used by existing automatic replanning when explicitly enabled. After portal search fails, try lateral doglegs with fixed offsets only if start and goal project onto the same face. Project both intermediate points onto exactly that face; convexity then keeps each centerline segment on the face. Check all three segments with the existing collider and shared query budget before publishing a route. Do not change movement sweeps, point queries or the default alternate search. Test accepted and rejected candidates, including a real low obstruction on a coarse graph. Bump ABI and rerun builds and suites.

## 16O: local detours over one shared edge

Extend the existing opt-in fallback to endpoints on two directly adjacent manifold faces. Lift candidate waypoints onto those faces only; split a crossing at the shared edge and sweep each piece separately so different slopes are not bridged by a straight 3D chord. Keep candidate count and query budgets bounded; no API/ABI change. Test a sloped seam, disconnected projections, query veto and the existing PhysX regression suite.

## 16P: trace local detours over a bounded chain of faces

Replace the two-face restriction with a bounded segment walk on the same manifold adjacency. Keep the existing eight candidate offsets, split the centerline at each finite shared-edge crossing, reject ambiguous vertex exits, and require the endpoint to be on the originally projected goal face. Keep the existing collider budget and ABI. Exercise multi-slope traces, disconnected and stacked surfaces, and real PhysX clearance queries on a cooked multi-face fixture.

## 16Q: one proactive detour attempt while moving

Opt in via the owning script. A positive obstacle lookahead can queue one alternate-route search per explicitly accepted goal while the mover is still Moving. Process it after updates, reuse existing budgets and preserve the route and brake action on failure. Keep the existing blocked retries independent. Clear stale work on stop, route replacement or release. Test a moving PhysX obstacle, no opt-in, failed attempt and owner boundaries; rebuild SDK clients for the appended command.

## Phase 3/7: project collision matrix for GameObject pairs

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Layer rules | 32 stable numeric slots, project catalog, layer-masked queries | Runtime layer changes synchronize query data at the physics update | Project-level simulation/trigger pair filtering | `ProjectScripts`, `ProjectWindow`, `PhysXWorld`, `VkRenderer` | Store symmetric disabled pairs in the existing version-1 catalog; expose one pair editor; snapshot rules at Play entry and keep them across scene changes. Filter at PhysX shape synchronization (not inside script callbacks). | Existing safe Play boundary, PhysX filter data and contact queue | M |
| Queries, level and visibility | Explicit query layer masks, collider-level terrain switch | Per-object render visibility | Camera visibility masks | `PhysXWorld`, renderer | Keep all existing query, navigation, audio and level policies separate; no visibility changes in this checkpoint. | Separate camera/render policy and GPU acceptance | M |

Default all pairs enabled, including same-layer pairs. Persist the optional list with the current atomic catalog writer, reject malformed or duplicate pairs, and keep numeric rules when labels are changed. Copy only plain masks to shape data, preserve the original PhysX default filter inputs, and handle both initially suppressed and live overlapping pairs after deferred SetLayer. Verify actual contact/trigger transitions and independent queries; no script ABI change. Build Debug/Release, Demo DLL and both test suites before recording the checkpoint.

## Phase 3/10/15: per-camera Play model visibility

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Camera layer mask | Gameplay layers, Play camera copies and ranged model draws | Per-instance visibility independent of camera | Runtime mask per Play camera | `ScriptTypes`, `ScriptApi`, `PlayCameras`, `VkRenderer`, `InstanceDrawRange` | Add a typed mask command and state, default all layers, intersect with the existing draw flag. Preserve offsets and use the destination mask from the start of a blend. | Existing camera host and model draw ranges; no Vulkan resource changes | M |
| Authoring | Project layer labels and camera inspector | Scripts can configure cameras on Start | Persistent per-camera masks and editor preview | Camera/YAML/Inspector | Defer persistence and preview; this checkpoint is intentionally runtime-only. | Separate authoring and interactive acceptance | M |

Use the layer already synchronized by deferred SetLayer, and do not filter level meshes, UI, debug, physics, or editor selection. Test empty and high-bit masks, camera switching and scene replacement, expired views, ranges without slot compaction, and a call through the actual demo DLL. Bump ABI for the camera state/command layout change, then run engine, DLL and regression builds.

## Phase 3/10/15: authored Play camera masks

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Camera visibility by layer | Play draw filter and script commands (ABI 52) | Runtime-only mask | Inspector authoring and persistence | `CameraSettings`, `Inspector`, `YamlParser*`, `PlayCameras` | Store the authored default as an optional numeric mask, expose all 32 catalog slots, and use existing camera Undo/Redo. Initialize each Play copy from its authored camera, then keep script overrides separate. | Existing camera YAML and Play copy/replace path | M |
| Visual acceptance | Headless camera and draw-range tests | No interactive verification | Inspector and Vulkan manual acceptance | `docs/CameraAPI.md`, `tests/ScriptingTests.cpp` | Test both writers, old/malformed data, undo/redo, and isolation through Start/Replace. Document a two-camera manual check. | VS 2022 and bundled SDKs | S |

Do not change editor visibility, model resource bindings, PhysX or the native DLL ABI. Preserve zero and bit 31 on roundtrip, default missing or malformed extensions to all layers, and use fresh camera settings when recording each editor action.

## Phase 6: drop a single-object prefab in the rendered viewport

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Prefab drag and placement | Shared revision-checked Project payload, Hierarchy target, deferred renderer command and Undo | Stored-pose placement only | Position at viewport cursor | `UserInterface`, `VkRenderer`, `ModelInstanceCamData`, `PrefabAssets` | Use a transparent target only during a prefab drag; intersect the rendered Vulkan view ray with Y=0, then queue just the validated position and asset reference | Existing central dock node, camera projection and frame fence | M |
| Asset ownership | Independent single-object instance | File path and resident model references | Linked/persistent overrides and subtrees | `PrefabAssets`, scene codec, history | No format change in this checkpoint; camera placement requires a resident model and does not import it | Separate authoring transaction design | L |

Use the actual framebuffer viewport and Vulkan 0..1 depth (both camera projections); reject invalid intersections and do not accept through a window. An editor request snapshots the world position, scene and project revisions. Instantiate at the existing fence without changing rotation, scale or other prefab data. Preserve other entry points and SDK ABI. Add projection/placement regression tests and document interactive acceptance separately.

## Phase 6: persistent single-object links, explicit Revert and Unpack

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Prefab link | Stable project-relative asset path; scene instance snapshots | No association after placement | Persistent per-instance source | `InstanceSettings`, `YamlParser*`, `VkRenderer`, `PrefabAssets` | Store an optional project plus Prefabs-relative reference; retain a complete independent scene snapshot. Keep links out of asset templates and Play copies. | Both YAML paths; no asset lookup while loading the scene | M |
| Revert / Unpack | Editor frame fence and instance history | Asset resolver validates a complete template | Explicit safe roundtrip to source | `GameObjectHierarchy`, `VkRenderer`, `PrefabAssets`, `AssimpSettingsContainer` | Revert supported instance data only on same project and same loaded model; preserve world pose, instance identity, name and hierarchy. Unpack clears only the link. Both use a single Undo record and no asset writes. | Existing revision guards; preserve previous state if lookup fails | M |
| Apply and child prefabs | v1 single-object assets | No override graph | Authoring transactions and subtree identity mapping | Prefab codec, editor history | Defer until link workflow is verified | Dedicated migration and design | L |

Next prefab checkpoint (design only): explicit Apply should replace only the supported Revert fields in the validated source asset, not the instance placement, name, model or scene identity. Stage replacement in the same project-local directory and preserve the original on failure. Before exposing this command, decide how to warn about external file changes and separate asset-file history from scene Undo; verify with a two-instance fixture that no scene object changes implicitly. Subtree support needs a distinct format with prefab-local IDs and atomic publication, not a reuse of scene GUIDs.

## Phase 6: explicit Apply for linked single-object instances

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|---|
| Apply settings | Prefab links, Revert/Unpack, staged Create | No overwrite path | Explicit asset update | `PrefabAssets`, `VkRenderer`, `GameObjectHierarchy` | Confirm in the link menu, validate matching model and local audio paths, patch Revert fields in a validated v1 document and replace via a staged file | Existing project and scene revision guards | M |
| Isolation | Full scene snapshots | Asset and scene history have different lifetimes | Non-propagating asset write | `PrefabAssets`, `ScriptingTests` | Do not edit scene objects/history. Compare source bytes again before replacement; preserve unrelated YAML keys and reject failed staging | Existing v1 codec and Windows file API | M |

Next prefab checkpoint (design only): a subtree asset needs a new version while retaining the v1 reader. Use prefab-local node IDs and parent IDs, validate a bounded acyclic rooted tree before constructing anything, allocate fresh scene/Play identities per placement, and remap only explicitly internal object references. First verify Editor placement as one Undo unit and rollback on a missing child asset. Runtime publication must then initialize all nodes and parent links before any lifecycle callback. Keep v1 Apply unavailable on subtree assets until its override semantics are defined.

## Phase 6: v2 subtree codec and placement preparation

| Funktion | Bereits vorhanden | Teilweise vorhanden | Noch nicht vorhanden | Betroffene Engine-Dateien | Geplante Umsetzung | Abhaengigkeiten | Geschaetzter Implementierungsaufwand |
|---|---|---|---|---|---|---|
| Subtree asset | v1 instance codec, staged file writer | World/local pose utilities | Validated versioned subtree | `PrefabAssets`, `HierarchyPose`, `ScriptingTests` | Add a separate v2 read/create API with bounded parent-before-child IDs, project-local models/audio, a single root, and strict transforms | Existing YAML and stable scene IDs | M |
| Placement | v1 Editor/Play publication | Reusable pose math | Prepared subtree placements | `PrefabAssets` | Compose child local poses, generate fresh scene GUIDs only after validation, reject scene-local script references until an explicit prefab-local reference mapping exists; do not mutate a scene | Renderer transaction and history are the next checkpoint | M |

### Phase 13E: incremental scene preparation for resident assets

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Effort |
|---|---|---|---|---|---|---|---|
| Scene loading progress | Atomic replacement at render fence and preloaded catalog | Scene construction was one synchronous batch | Script-visible staged progress | `ScriptRuntime`, `ScriptApi`, `VkRendererPlayScenes` | Share one staging path between blocking and incremental requests; split instance/behavior construction into bounded batches; only publish a complete candidate | Immutable Play catalog, host lease, frame fence | M |
| Persistent objects | Stable editor GUIDs and session-scoped handles | Runtime membership is replaced as a whole; scene reset also invalidates UI/camera IDs and clears collision/audio state | Deliberate cross-scene instance lifetime | `ScriptRuntime`, `VkRendererPlayScenes`, `PhysXWorld`, `AudioManager` | Define opt-in ownership and reference rules first; test root objects, conflicts and lifetime before allowing mixed persistent/transient hierarchies | Distinct actor vs scene epochs, explicit subsystem rebind | L |
| Additive scenes | Pre-cooked level sets and replace-only scene snapshots | Shared physics world, renderer, camera and UI ownership | Multi-scene membership and scoped unload | `VkRendererPlayScenes`, `ScriptRuntime`, `PhysXWorld`, UI/audio | Define per-scene ownership and collision/camera/UI policy before supporting unload; do not model it as replacement | Scene identity, asset lifetime and isolated ownership | XL |

### Phase 13F: opt-in persistence without scene-bound resources

Preserve the exact actor, component instances and full GameObject handle, while advancing the generation for new actors and UI. Restrict the first checkpoint to standalone runtime-created objects with no scene-bound physics, audio, behavior or navigation. Validate and append retained objects to private renderer membership at commit, stage before teardown, and clear old scene subscriptions and queues. Expand eligibility only after per-subsystem ownership and authored-object identity conflict rules are defined.

### Phase 13G: retain independent 2D emitters

Allow persistent runtime objects to own only direct-file 2D sources with no asset ID, event binding or state loop. Use the existing staged active membership to identify retained voices, preserving the emitter and miniaudio cursor while discarding temporary voices and outgoing listener/contact state. Keep spatial audio and scene-linked configuration out of this checkpoint. Verify continuity and teardown against the offline miniaudio engine.

### Phase 13H: retain existing PhysX actors

Use the already validated active instance list at scene commit to keep existing PhysX bodies in the same scene. Retire only non-retained bodies; remove pairs for displaced level geometry and discard undelivered outgoing notifications. Preserve the contact history of unchanged object pairs. Run ordinary membership synchronization before incoming script startup. Do not retain navigators or hierarchy groups in this checkpoint.

### Phase 13I: persistent runtime hierarchies

Validate and mark the entire runtime subtree as one operation, counting every retained member against the existing limit. Lock structural changes while marked, preserve parent edges and surviving prefab reference keys across replacement, and reject destination identity conflicts before teardown. Explicit destruction still detaches surviving children. No editor GUID migration or SDK ABI change.

### Phase 14B: native slider

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Effort |
|---|---|---|---|---|---|---|---|
| Slider authoring and input | Scene YAML, UI history, modal pointer ownership, safe event queue | Checkbox value updates | Finite continuous range, drag capture and float payload | `GameUI*`, `GameUIEditor`, `GameUIRenderer`, `ScriptApi`, `ScriptRuntime` | Append a widget token; share track geometry; enqueue normalized captured samples; coalesce adjacent samples and dispatch typed changes. Demo binds the resident Effects bus. | Callback-scoped host, Play scene handles and audio bus | M |

### Phase 14C: keyboard focus for existing controls

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Effort |
|---|---|---|---|---|---|---|---|
| Focus and keyboard ownership | Modal layout and pointer capture; bounded button/value dispatch | Mouse-only UI controls | Ordered, modal-aware focus and keyboard isolation | `GameUI`, `GameUIRenderer`, `VkRenderer`, `ScriptRuntime` | Select eligible layout controls, render the focus ring in the existing overlay, queue activations and relative slider steps, and mask owned keys through release in edge and polling paths | Scene-scoped UI and GLFW input, no SDK ABI or YAML change | M |

### Phase 14D: script-controlled focus

Expose an explicit UI command through the existing callback-scoped host. Resolve the generation-checked handle, verify widget eligibility, and delegate to the same modal-aware Play focus selection as keyboard/mouse. Use fresh layout for a panel just shown by a script; fail before the viewport is initialized. Do not synthesize activation or persist focus. Rebuild the ABI and test the actual pause-menu demo component across the DLL boundary.

### Phase 14E: gamepad navigation in modal menus

Reuse the raw GLFW gamepad samples already collected for Input Actions. Track press ownership per gamepad before evaluating gameplay, retaining capture through release and resetting on disconnect/focus loss. Route D-pad/A to the existing modal focus and queued UI commands instead of introducing a new callback or changing the ABI. Cover pre-held input, modal transitions, release and reconnect in the hardware-independent tests.

### Phase 14F: scripted pointer transitions

| Function | Already present | Partial | Missing | Engine files | Implementation | Dependencies | Effort |
|---|---|---|---|---|---|---|---|
| Pointer enter and exit | Modal-aware hover hit tests and deferred UI callbacks | Hover used by rendering only | Opt-in script notifications and lifecycle cleanup | `GameUI`, `GameUIRenderer`, `ScriptRuntime`, `ScriptApi`, `ScriptTypes` | Sample the topmost eligible control once per layout; dispatch exit before enter after existing input; separate subscription interests; reset samples at scene teardown | Play UI IDs, game thread and module ABI 58 | S |
