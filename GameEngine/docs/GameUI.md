# Native Game UI

## Run the demo

Build the Engine and the demo scripts with VS 2022 (native ABI **61**). From the engine working directory run:

```powershell
.\path\to\GameEngine.exe --play config/GameUIDemo.acfg
```

The same `.acfg` can be loaded in the editor and launched with F8. Press **F2** for damage, **F3** to spend stamina and add points, or **F4** to pause. **Resume** works while paused. In the pause menu, **Show stamina** toggles the stamina bar and **Effects volume** adjusts the Play effects bus, both while paused. Edit **Player**, then press **Enter** to display the submitted name in the score HUD. At zero health, **Retry** resets the HUD and resumes. Escape exits the standalone session or returns to Edit in the editor. `GameUIPreview.scene.yml` is the equivalent Play scene asset and requires the resident demo Voxel model.

## Authoring

- **Hierarchy → Game UI**: right-click the root or a node for **Create UI**. Create a Canvas first. Choose a node to edit it in the existing **Inspector**. Drag a non-canvas node onto its new parent. Duplicate and Delete operate on entire subtrees; duplicated nodes receive fresh GUIDs. Undo/redo uses the engine history.
- **View → UI Editor** opens the dockable 2D layout preview. Click to select; drag to move; Shift-drag to resize from the bottom-right. Child layout updates during the gesture; mouse release commits one undo step. Escape cancels the gesture. The preview uses the same image textures, glyph atlas and glyph positions as Play; missing images show an outline. To refresh an asset edited outside the engine at the same path, close and reopen the editor preview. Use **Edit → Undo / Redo** to check changes without saving the scene. Inspector numeric edits using Enter are committed as validated scene changes.
- Canvas reference size is uniformly scaled to fit and centered. Child anchors are normalized in the parent rectangle. Separated anchors stretch by their span plus the requested size. Pivot offsets the resulting rectangle; scale is inherited. Positive Y points down. Z-order sorts siblings stably; hidden and disabled parents propagate their state. The viewport clips rendering and hit tests; there is no per-panel clip mask.
- Image and custom `.ttf` paths are relative to the selected project's `Assets`; they can be typed or dropped from Project. Play prepares a bounded resident catalog from the authored entry and loadable Play scenes. A missing image draws nothing; an unavailable custom font falls back to Windows Segoe UI. The atlas supports printable ASCII and Latin-1 (including German umlauts); unsupported glyphs use `?`. Use trusted fonts only: the bundled stb_truetype parser is not a security sandbox.
- Optional **progress binding** in the Inspector uses an authored GameObject GUID, numeric variable name, and optional maximum variable name. `int` / `float` / `double` are accepted. Missing/invalid values leave the last valid bar unchanged; values clamp to `[0,max]`. The binding updates the Play copy after scripts and takes precedence over direct writes for the bound fields.

## Script interface

```cpp
void OnStart(scripting::ScriptContext& ctx) override {
    auto ui = ctx.UI();
    resume = ui.Find("Resume"); // Alternatively, ui.Resolve("authored-guid").
    ui.SubscribeButton(resume);
    ui.SetUIText(resume, "Continue");
}
void OnEvent(scripting::ScriptContext& ctx, const scripting::ScriptEvent& e) override {
    if (e.name == scripting::UIButtonClick && e.ui == resume)
        ctx.Time().ResumeGame();
}
```

`UIId` is valid only in the current Play scene; save GUIDs, not handles. Duplicate names are ambiguous. Views are callback- and thread-scoped. `GetUIText` reads Text, Button, Checkbox or TextInput; `SetUIText`, `SetUIVisible`, `SetUIEnabled`, `SetUIProgressBarValue`, `SetUIProgressBarMax`, `SetUIColor`, `SetUIImage`, `SetUIPosition` and `SetUISize` return false for invalid values, wrong node types or stale IDs. `SetUIImage` requires a resident image (empty clears the field); no callback loads files or submits GPU resources. `SubscribeButton(id, false)` removes the subscription. A click is delivered to subscribed active/started components outside GLFW, even while paused. The event also carries the authored GUID as a string payload. The UI handle distinguishes a genuine UI event from an ordinary gameplay event with the same name. Queues and subscriptions do not survive scene replacement or Play stop; live DLL replacement during Play remains unsupported.

`ui.SetImage(id, textureRef)` is the typed counterpart to `SetUIImage`. It accepts a `TextureAssetReference` with a PNG/JPEG path relative to `Assets` and requires an exact match in the existing resident UI image catalog. An empty reference explicitly clears an Image node. The demo exposes an optional `HudIconTexture` property; leaving it unassigned preserves the authored icon. See [Script Properties](ScriptProperties.md#typisierte-texturreferenzen-phase-21g).

### Checkbox (Phase 14A)

Create **Checkbox** under a Canvas or Panel. In the Inspector, set **Text**, **Checked**, and the box/mark colors. The authored `checked` bool (default `false`) is stored in the version-1 UI block with `kind: checkbox`. Existing documents need no migration; older engines cannot read a document containing the new widget. The editor preview shows the authored state and uses the existing Undo/Redo path. Play edits only the runtime copy.

```cpp
// OnStart: cache the handle on this script instance, not the UI view.
showStamina = ctx.UI().Find("ShowStamina");
if (ctx.UI().SubscribeValueChanged(showStamina)) {
    ctx.UI().SetUIVisible(staminaBar, ctx.UI().GetChecked(showStamina).value_or(true));
}

// OnEvent:
if (e.name == scripting::UIValueChanged && e.ui == showStamina) {
    if (const auto checked = e.GetValue<bool>()) ctx.UI().SetUIVisible(staminaBar, *checked);
}
```

- `GetChecked(id)` returns `std::optional<bool>` (empty for invalid IDs, other widget types or expired views). `SetChecked(id, checked)` writes silently and returns `false` on rejection. These use the callback-scoped UI view on the game thread.
- `SubscribeValueChanged(id, enabled = true)` adds/removes this component's checkbox subscription. A left press and release on the same eligible widget (box or label) queues an activation. At dispatch, the runtime revalidates the visible/enabled ancestry, toggles the state even without a subscriber, then delivers `UIValueChanged` through `OnEvent` with the widget `UIId` and a `bool` payload. Button click names and payloads are unchanged. Programmatic updates do not queue events.
- UI activations share a 128-entry per-batch queue; additional activations are dropped. A component can subscribe to up to 64 UI nodes total. Modal routing, focus/resize cancellation, scene changes and pause follow the existing button rules. Keyboard navigation is described below. Gamepad navigation is available in modals as described below; pointer events are described below. Rebuild DLLs for the current ABI.

**Manual checkbox acceptance:** Open `config/GameUIDemo.acfg`, enter Play and press **F4**. Click the label to hide the stamina bar; click the box to show it again. Press on the checkbox and release outside it: the state must not change. After leaving Play, change **Checked** in the Inspector, verify editor preview and Undo/Redo, then re-enter Play and verify the authored default. This interactive check is not part of the headless tests.

### Slider (Phase 14B)

Create **Slider** under a Canvas or Panel. In the Inspector, enter **Min / max** together and set **Value**. The bounds must be finite and strictly ordered; editing them clamps the authored value to the new range. The existing Undo/Redo path stores these edits. Version-1 scene UI stores `kind: slider` with `minimum` (default `0`), `maximum` (default `100`) and `value` (default `0`; must be in range). A caption can be placed in a separate Text node; slider nodes themselves do not render text. Existing UI documents need no migration; older engines cannot load documents with the new widget.

```cpp
// OnStart: cache the handle on the component.
volume = ctx.UI().Find("EffectsVolume"); // authored range [0, 1]
ctx.UI().SubscribeValueChanged(volume);

// OnEvent:
if (e.name == scripting::UIValueChanged && e.ui == volume) {
    if (const auto gain = e.GetValue<float>())
        ctx.Audio().SetAudioBusVolume(scripting::ScriptAudioBus::Effects, *gain);
}
```

- `GetSliderValue(id)` returns `std::optional<float>` in authored units. `SetSliderValue(id, value)` is silent and returns `false` for invalid/expired handles or callback views, other widget types and non-finite/out-of-range values. A rejected write leaves the current value unchanged. Both calls operate on the Play copy on the callback thread.
- Left-press anywhere on the slider starts a drag. Dragging or releasing outside clamps the value at the ends. Hidden/disabled nodes and a modal panel outside the slider subtree block interaction. Focus loss, viewport reset or scene replacement cancels the gesture; samples already queued are not rolled back solely by a focus or viewport reset. Input is queued, not dispatched from GLFW. Consecutive samples of the same slider in one UI batch coalesce, preserving ordering relative to other controls. An unchanged value does not emit an event.
- `SubscribeValueChanged` uses the same subscription and `OnEvent` callback as Checkbox; the slider payload is `float`, not `bool`. Input and dispatch work while paused. Scene replacement invalidates UI handles and clears pending UI input/subscriptions. Pointer input stays continuous. Keyboard navigation is described below; the gamepad can step a focused Slider in a modal. These are not persistent settings. Rebuild Script-DLLs for the current ABI.

**Manual acceptance:** Press **F4** in either demo, click and drag the slider through both ends, and verify that the label reaches 0% and 100% while paused. Release over **Resume** after starting a slider drag; it must not activate the button. In Edit, change the slider bounds, undo/redo, and re-enter Play. The automated test drives the demo DLL and checks the requested effects-bus volume; actual output with a device and Vulkan/Inspector interaction are separate checks.

### Keyboard focus (Phase 14C)

- **Tab** and **Shift+Tab** move forward or backward through visible, enabled Buttons, Checkboxes, Sliders and TextInputs in paint order, wrapping at either end. Controls with no viewport intersection or zero size are skipped. A topmost modal panel restricts focus to its descendants. Left-clicking a control also focuses it; a left press outside controls clears focus. The gold outline marks the focused widget.
- **Enter** (including keypad Enter) or **Space** activates a focused Button or Checkbox. **Left / Right** adjusts a focused Slider by 5% of its authored range per press, clamped to its endpoints. Holding a key does not repeat UI activation. These inputs queue the existing button and value-change events, including while paused. Focus is cleared when its target becomes ineligible and on window focus loss, viewport reset or scene replacement. It is not saved with the scene.
- A key accepted by the UI stays captured through release, even if the corresponding callback hides its panel. It is excluded from gameplay Actions, raw script key state and legacy movement polling. Unhandled keys and reserved engine shortcuts such as Escape/F11 keep their existing behavior. Custom tab order remains open. Text input uses the same focus and key ownership (see below).

**Manual keyboard check:** In `config/GameUIDemo.acfg` press **F4**, and check that **Show stamina** is already focused. Toggle it with **Space**, tab to **Effects volume** and use the arrow keys, then tab to **Resume** and press **Enter**. Try **Shift+Tab** and hold **Space** while the menu closes or loses focus. To check gameplay isolation, bind a gameplay Action to Space and confirm that a press and release owned by the UI do not reach the action or legacy jump. Check the focus outline and keyboard routing in both in-editor Play and standalone Play. These are separate from the headless layout and event tests.

### Focus from scripts (Phase 14D)

```cpp
const auto ui = ctx.UI();
if (ui.SetUIVisible(pauseMenu, true)) ui.SetFocus(showStamina);
```

`SetFocus(UIId)` selects a Button, Checkbox, Slider or TextInput without activating it or sending an event. It uses the current Play document and the last established viewport, so a panel shown immediately before the call is eligible. `false` means focus did not change: the callback view or handle is invalid, the widget is disabled, hidden, off-screen or outside the active modal, a mouse gesture owns the pointer, or the Play viewport/window is not ready. In particular, do not rely on success from the first `OnStart` or immediately after a scene commit; the first valid layout may not exist yet. Use a later callback if needed. No focus is saved in YAML.

The demo focuses **Show stamina** on F4 and **Retry** on Game Over. Space or Enter then uses the existing activation queue; scripts cannot bypass that queue by setting focus.

### Gamepad navigation in modal menus (Phase 14E)

- In a visible, enabled **Modal mouse input** panel, the D-pad and **A** also control the UI. **Up / Down** traverses the same focus order as **Shift+Tab / Tab**, **Left / Right** steps a focused Slider by 5% of its range, and **A** activates a focused Button or Checkbox. With no focused control, the first relevant press selects a control without activating it. Held buttons do not repeat.
- A button whose press started in the modal UI is excluded from gameplay Actions and digital Axes until released, even if the menu closes or the Play scene changes. A button already owned by gameplay does not become a UI press when a modal opens. Opening Play, regaining window focus or connecting a controller with a button already held establishes a baseline without activating the menu. The controller remains reported as connected. Other buttons, sticks and triggers are not captured.
- The first responding GLFW controller by index supplies at most one UI command per frame sample; all responding controllers have their modal presses masked. No per-player focus, non-modal controller navigation, custom bindings, or stick navigation in this checkpoint. This navigation feature did not change the YAML format.

**Manual gamepad check:** In the demo open the pause menu with **F4**. Toggle **Show stamina** with **A**, move Down to **Effects volume**, adjust it with Left/Right, then move Down to **Resume** and hold **A**. A gameplay Action bound to gamepad A should not fire until a fresh press after release. Also check reconnect with A held and a keyboard-only play session. The headless tests exercise the capture state machine, not a physical controller.

### Pointer enter and exit (Phase 14F)

```cpp
// OnStart: cache the handle on the component.
showStamina = ctx.UI().Find("ShowStamina");
ctx.UI().SubscribePointer(showStamina);

// OnEvent:
if (e.ui == showStamina && e.name == scripting::UIPointerEnter)
    ctx.UI().SetUIText(showStamina, "Show stamina (toggle HUD)");
if (e.ui == showStamina && e.name == scripting::UIPointerExit)
    ctx.UI().SetUIText(showStamina, "Show stamina");
```

- `SubscribePointer(id, enabled = true)` subscribes the calling component to both events on a Button, Checkbox, Slider or TextInput. Enabling an existing subscription succeeds without adding a duplicate; disabling removes only the pointer interest and returns `false` if it was absent. Click and value-change subscriptions remain independent and share the same 64-node-per-component limit. Invalid/stale handles, unsupported widgets and expired callback views return `false`. A new subscription does not replay a current hover.
- Hover tracks the topmost eligible mouse control in the rendered Play viewport and respects modal scope. It follows the pointer, not keyboard/gamepad focus or slider capture. Only the latest layout sample is used: briefly crossed controls between samples can be skipped. At the next safe dispatch, after queued clicks/value changes, the previous target exits before the next enters. Hiding or disabling a previously hovered widget can still deliver its Exit. Focus loss and viewport resets invalidate the sample; scene replacement and Play stop discard it without sending an outgoing Exit.
- Both events carry `ScriptEvent::ui`, no sender and no payload. They work while paused and run only on the game thread in a valid callback, never from GLFW or while recording the UI draw. Phase 14F did not change input ownership or the scene format.

**Manual pointer check:** Press **F4** and move the mouse onto **Show stamina** and away again; its caption should gain and lose **(toggle HUD)** while paused. Click to verify the checkbox still changes state. In the same menu, move keyboard/gamepad focus without moving the mouse; focus alone must not change the caption. Interactive GLFW/Vulkan verification remains separate from the automated tests.

### Text input and submission (Phase 14G)

Create **Text Input** under a Canvas or Panel. In the Inspector, set **Initial text (UTF-8, max 256 bytes)**. The value is editable through the editor Undo/Redo path. The scene keeps `kind: text-input` and its initial value in the existing version-1 `text` field; missing text defaults to empty. Older documents still load unchanged. Older engines cannot read scenes containing this widget.

```cpp
// OnStart: cache the handle on the component.
nameField = ctx.UI().Find("PlayerName");
ctx.UI().SubscribeSubmit(nameField);

// OnEvent:
if (e.ui == nameField && e.name == scripting::UISubmit) {
    if (const auto name = e.GetValue<std::string>())
        ctx.UI().SetUIText(nameLabel, *name);
}
```

- Click, Tab or use `SetFocus` to focus the field. Type to insert at the caret. **Left/Right** move by one Unicode scalar, **Home/End** jump to the beginning/end, and **Backspace/Delete** remove the previous/next scalar. **Enter** or keypad Enter submits without clearing the value or changing focus. Editing and submit keys act once per press; repeated character callbacks can insert text. Printable keys captured at press and the handled control keys stay out of Gameplay until release; reserved engine shortcuts still take precedence. Clicking the field does not produce `UI.ButtonClick`.
- Hold **Shift** with **Left/Right/Home/End** to extend the highlighted selection; **Ctrl+A** selects all. Typing, Backspace or Delete replaces or clears the selection. Left/Right without Shift collapse it to the corresponding edge.
- **Ctrl+C** copies only the selected text to the OS clipboard. **Ctrl+X** copies and removes the selection if the clipboard write succeeds; no selection or a failed write leaves the field unchanged. **Ctrl+V** inserts or replaces the selection. Empty, invalid UTF-8, multiline, or oversized clipboard text is ignored without disturbing the current value or selection. The resulting value must fit in 256 bytes, counting the replacement. Clipboard access runs on the game thread during queued UI dispatch, not inside a GLFW input callback or via the script SDK. Selection and copy do not emit events; a successful cut or paste emits one `UI.ValueChanged` only if the resulting value differs.
- `GetUIText(id)` returns the Play value as an optional string. `SetUIText(id, text)` silently replaces it, returning `false` on invalid access, malformed UTF-8, line breaks/control characters or more than 256 bytes. Rejected writes leave the value unchanged. Replacing the value clears the selection and resets the caret to the end; writing the same value preserves both. Width in the renderer is independent of the byte limit: a focused field scrolls by whole glyphs to show its caret, and an unfocused long field displays its tail. Characters outside the font atlas are stored intact but may render as `?`.
- `SubscribeValueChanged` delivers `UI.ValueChanged` with the full updated `std::string` on each actual user edit, not on caret movement or deletion at an endpoint. `SubscribeSubmit` delivers `UI.Submit` with the current `std::string`, including an empty value. Both use `OnEvent`, `ScriptEvent::ui`, and no sender. Unsubscribe with `false`; interests are independent and count toward the existing 64-node limit. Notifications run on the game thread, in FIFO order with other queued UI input (128 entries total), including while paused. A text action targets the field focused at capture time; the runtime revalidates the handle and visible/enabled ancestry at dispatch. Scene changes and Stop discard queued input; Play edits do not change authored text. Rebuild DLLs for **ABI 61**.
- This is a single-line field. Clicking focuses without positioning the caret. Carets and selections are Play-only, persist across focus changes within the scene, and are not serialized. No mouse selection, grapheme-aware editing, dedicated IME pre-edit UI or on-screen/gamepad keyboard is implemented. Gamepad navigation can focus the field, but gamepad A does not submit it.

**Manual acceptance:** Press **F4**, click the field showing **Player**, press Home, insert an umlaut, use Left/Right and Delete to remove a character in the middle, then press End and Enter. Try a value wider than the field and verify the caret stays visible while navigating. Verify Shift+Left selection, Ctrl+A/C/X/V between the game and a text editor, and that pasting multiline text leaves the selection and value intact. Verify that only Enter changes the score HUD name, that the game remains paused, and that Tab still reaches Resume. Bind a gameplay Action to a letter and verify it does not fire while that letter is owned by the field. Leave and re-enter Play to verify the authored default. Test in both editor and standalone Play; these hardware/Vulkan checks are not part of the headless tests.

### Dropdown (Phase 14K)

Create **Dropdown** in the UI hierarchy. The Inspector edits the labels and initial selection with normal scene undo/redo. Each dropdown has 1-8 nonempty, single-line UTF-8 labels of at most 80 bytes. Version-1 scene YAML uses `kind: dropdown`, `options` and `selected-option` (zero-based, defaults to 0). Old scene files require no conversion. Only the closed control is previewed in the editor; popup state and Play selections are not saved to the editor scene.

Click or focus the control and press **Enter/Space** to open it. **Up/Down** moves the highlight and **Enter/Space** confirms. In modal menus, **D-pad Up/Down** and **A** do the same. A mouse press and release on the same row confirms it. **Escape** or an outside press cancels and leaves focus on the control; **Tab** closes the list and moves focus. The popup is shown above or below as space permits, consumes outside presses and scroll input, and is dismissed if the control loses eligibility or focus. Very small viewports may not have enough room to open the list. Labels are clipped to their row, not wrapped. No long-list scrolling or dynamic script-authored options in this version.

```cpp
const auto style = ctx.UI().Find("HUDStyle");
ctx.UI().SubscribeValueChanged(style);
const int index = ctx.UI().GetDropdownOption(style).value_or(0);
// Inside OnEvent: if (event.ui == style && event.name == UIValueChanged)
//     if (auto next = event.GetValue<int>()) { /* apply the selected style */ }
```

`GetDropdownOption` returns an empty optional for invalid, expired or non-dropdown handles. `SetDropdownOption(id, index)` rejects those handles and out-of-range indices, and writes silently on success. A changed user selection delivers `UI.ValueChanged` with the zero-based `int` and `ScriptEvent::ui` via the game-thread queue, including while paused. Opening, browsing, cancelling and confirming the same value are silent. No Vulkan or GLFW callbacks run script code directly. Rebuild DLLs for ABI 61.

**Demo:** load `config/GameUIDemo.acfg`, enter Play and press **F4**. Change **HUD Normal** to **HUD Compact**; the score HUD drops its shortcut hints without resuming gameplay.

### Scroll View (Phase 14L)

Create **Scroll View** in the UI hierarchy and add children below it. **Size** describes the visible viewport; **Content height** describes its vertical content in local layout units (1-32768). Children's anchors resolve against the content rectangle, whose height is at least the viewport height. The Inspector supports normal scene undo/redo. The version-1 YAML kind is `scroll-view` with required `content-height`. Existing scenes need no migration.

Hover the view and use the mouse wheel to scroll 40 local units per step, including in paused Play. The innermost eligible view under the pointer gets the wheel first; at its limit an eligible enclosing view can take the step. The game does not receive a wheel step owned by a view, even at its limit. Active mouse gestures and open dropdown popups keep their existing priority. Text, images, controls and focus outlines are clipped to all enclosing views; fully clipped controls cannot be clicked or tabbed to. A dropdown list still opens as an overlay if its control is visible.

When the content overflows, the right edge reserves a gutter for the scrollbar. Drag the thumb with the left mouse button to scroll without jumping to the pointer on press. The drag remains captured outside the view and clamps at either end. Hiding or disabling the owner, opening a blocking modal, resizing, losing window focus or replacing the scene cancels the gesture without clicking through. The empty track does not jump or page-scroll. The editor preview starts at the top. Play scroll offsets are not saved and reset with Play/scene replacement. Touch gestures and auto-scroll to focus are not implemented.

**Demo:** `config/GameUIDemo.acfg` -> Play -> **F4** -> hover **Controls (scroll)** beside the pause menu and use the wheel or drag either scrollbar thumb to reveal more shortcuts. Close and reopen the pause menu to see the vertical position reset to the top.

#### Horizontal scrolling (Phase 14O)

Set **Content width** to opt into horizontal scrolling (1-32768 local units). `0` or an omitted `content-width` in YAML keeps the original vertical-only sizing. Drag the bottom thumb or use a horizontal wheel/trackpad gesture. Each scrollbar reserves its own gutter only when needed; one scrollbar can reduce the available space enough to require the other. The bottom-right corner belongs to neither thumb. Horizontal offsets are Play-only, just like vertical offsets. Script access remains vertical only (ABI 61); the vertical maximum accounts for the horizontal gutter.

#### Script scroll control (Phase 14N)

```cpp
const auto help = ctx.UI().Find("PauseHelp");
if (const auto limit = ctx.UI().GetScrollMaxY(help)) {
    ctx.UI().SetScrollY(help, *limit);  // Jump to the bottom.
}
```

`GetScrollY(id)` and `GetScrollMaxY(id)` return the effective vertical offset and maximum in local layout units. A maximum of zero means the content fits. Both return `nullopt` for stale handles, other widget types, or a view that is hidden, fully clipped or not yet laid out (e.g. at initial `OnStart`). `SetScrollY(id, offset)` has the same layout requirements, clamps finite values to `[0, max]`, and rejects NaN, infinity, active mouse capture and open dropdown popups. It changes Play state only and emits no UI event. Use these methods from engine callbacks on the game thread, including UI callbacks while paused. Rebuild DLLs for ABI 61; the scene format is unchanged.

## Implementation and tests

`src/ui/GameUI.*` owns the data/layout/pointer model. `GameUIYaml.*` stores optional version-1 `game-ui` blocks in `.acfg` and `.scene.yml`; missing blocks mean empty UI. `src/editor/GameUIEditor.*` provides the tools. `src/vulkan/GameUIRenderer.*` submits an orthographic overlay with alpha blending, stb_image textures and an independently compiled stb_truetype atlas, without ImGui draw data. The renderer uses lazy Vulkan upload buffers indexed by swapchain image, and each swapchain image owns its render-finished semaphore. The caller must wait for the corresponding previous submission before overwriting an upload slot; the current engine does this via its single render fence. Same-format resize resets the image slots after device idle and reuses the pipeline via dynamic viewport/scissor. A surface format change is reported and requires restart because the rest of the scene renderer also depends on the original format. Standalone Play does not submit editor draw data or use editor input capture. The overall renderer does not enable concurrent scene frames.

Run `tests\RunGameUITests.cmd` and `tests\RunScriptingTests.cmd` from the VS 2022 x64 Native Tools prompt. For interactive acceptance, test authoring/undo, Resize/minimize/restore and mixed-DPI hit testing with `VK_LAYER_KHRONOS_validation`, as well as release outside a pressed button and focus loss. A visible enabled button, checkbox, slider or text input makes the cursor available; with no modal panel, clicks outside interactive widgets remain gameplay input. An enabled, visible panel with **Modal mouse input** keeps the cursor available, consumes new mouse button presses and scrolls, and restricts left-button hit tests to its subtree. If several panels are modal, the last in paint order wins. The panel does not pause the game or blanket-capture all keyboard/gamepad input; use `ctx.Time().PauseGame()` as in the demo. Resize and scene replacement cancel the click while preserving ownership of its release. Focus loss cancels the click and ignores GLFW’s synthetic releases.

### Acceptance record (23 December 2026)

- Visual Studio 2022 Debug and Release x64 built successfully.
- Debug with `VK_LAYER_KHRONOS_validation`: verified the standalone HUD and image, F3/score and stamina, F2/health binding and Game Over, F4/Resume, Retry resetting the HUD, and a windowed-to-fullscreen resize. Verified editor asset preview, selection in the Inspector, F8/Escape Play transition, and moving HealthBar with menu Undo/Redo. No Vulkan validation errors in the observed sessions.
- Mixed-DPI monitors, held-button focus changes, minimize/restore and the full authoring gesture matrix (including Shift-resize, hierarchy reparent and duplication) were not independently exercised in the interactive sessions.
