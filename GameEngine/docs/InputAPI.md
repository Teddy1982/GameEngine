# Gameplay input actions

Configure **Project > Project Settings > Input** in Edit mode. Add a case-sensitive identifier, select **Action**, **Axis** or **2D Axis**, then add one or more bindings and choose **Save input settings**. The project keeps its own versioned `Input.settings.yml`. A project without this file still has the legacy raw input API and starts with no named bindings. The Play session uses a copy of the saved settings; editing the file externally requires reselecting the project before Play.

```cpp
void Player::OnFixedUpdate(scripting::ScriptContext& ctx, float) {
    if (ctx.Input().IsActionPressed("Jump") && ctx.Physics().IsGrounded()) {
        ctx.Physics().AddImpulse({0, 5, 0});
    }
}
```

- `IsActionDown`, `IsActionPressed`, `IsActionReleased` are for actions. Alternate bindings are ORed; switching to another held binding does not release the action.
- `GetInputAxis` and `GetInputAxis2D` return zero for unknown names and wrong kinds. An axis takes the strongest positive and strongest negative contribution and adds them. Opposite digital directions cancel, and duplicate alternatives do not amplify movement. For a 2D axis, assign each binding to X or Y. Components are independent, not radially normalized.
- Select **Keyboard**, **Mouse button**, **Gamepad button** or **Gamepad axis**. The editor uses GLFW codes (`W` = `87`, `Space` = `32`, left mouse = `0`), and mapped gamepads use a zero-based GLFW slot (`0` through `15`). Sticks are in `[-1, 1]`, triggers in `[0, 1]`. An analog deadzone is removed and the remaining travel rescaled to full range. Then sensitivity and inversion are applied and the value is clamped. An action activates at `+0.5`; invert an analog binding to activate on the negative direction.
- `GetMousePosition` and `GetMouseDelta` retain their existing raw GLFW window-coordinate behavior. `GetMouseScrollDelta` reports horizontal and vertical scroll offsets. `IsGamepadConnected(index)` reports mapped pads during active gameplay input; an unmapped joystick is not reported as a gamepad.
- Named input and scroll are suppressed while unfocused, minimized or when ImGui captures input. Entering Play or regaining input establishes a baseline without synthetic press/release edges. Engine mode, fullscreen, help and camera-selection keys are reserved for named input; the raw keyboard API remains available. The editor's Ctrl+Q shortcut is active in Edit/View, not Play.
- Frame callbacks see the current sample. Fixed callbacks see pending edges and accumulated scroll once, on the first FixedUpdate after sampling, even if a frame had no fixed substep. Polling, frame callbacks and fixed callbacks aren't a single shared consumption stream; handle the same action in one update loop. Quick keyboard and mouse taps can report both edges in one frame. Gamepad input is polled; a complete tap between polls can be missed.

## Demo

The `demo` project ships `Jump` (`Space` or gamepad A) and `Move` (WASD or left stick). Attach **Action Jump** to a dynamic object with a simulation collider over imported level geometry. It jumps from the level, using the same level-only grounding probe as the physics API. The sample does not drive movement; `Move` can be read with `GetInputAxis2D("Move")`.
