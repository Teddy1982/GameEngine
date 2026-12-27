#include "InputActions.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <algorithm>

namespace scripting {
static_assert(MaxInputKeys == GLFW_KEY_LAST + 1 && MaxMouseButtons == GLFW_MOUSE_BUTTON_LAST + 1 &&
              MaxGamepads == GLFW_JOYSTICK_LAST + 1 && MaxGamepadButtons == GLFW_GAMEPAD_BUTTON_LAST + 1 &&
              MaxGamepadAxes == GLFW_GAMEPAD_AXIS_LAST + 1);

bool IsInputKeyCode(int key) {
  return key == GLFW_KEY_SPACE || key == GLFW_KEY_APOSTROPHE ||
      (key >= GLFW_KEY_COMMA && key <= GLFW_KEY_9) || key == GLFW_KEY_SEMICOLON || key == GLFW_KEY_EQUAL ||
      (key >= GLFW_KEY_A && key <= GLFW_KEY_RIGHT_BRACKET) || key == GLFW_KEY_GRAVE_ACCENT ||
      key == GLFW_KEY_WORLD_1 || key == GLFW_KEY_WORLD_2 ||
      (key >= GLFW_KEY_ESCAPE && key <= GLFW_KEY_END) || (key >= GLFW_KEY_CAPS_LOCK && key <= GLFW_KEY_PAUSE) ||
      (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F25) || (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_EQUAL) ||
      (key >= GLFW_KEY_LEFT_SHIFT && key <= GLFW_KEY_LAST);
}

bool ValidateInputCatalog(const InputCatalog& catalog) {
  if (catalog.size() > MaxNamedInputs) return false;
  for (const auto& [name, input] : catalog) {
    if (!IsValidTag(name) || name.empty() || input.bindings.size() > MaxInputBindings ||
        (input.kind != InputKind::Action && input.kind != InputKind::Axis && input.kind != InputKind::Axis2D)) return false;
    for (const auto& b : input.bindings) {
      if (b.component < 0 || b.component > (input.kind == InputKind::Axis2D ? 1 : 0) ||
          b.gamepad < 0 || b.gamepad >= MaxGamepads || !std::isfinite(b.deadzone) || b.deadzone < 0 || b.deadzone >= 1 ||
          !std::isfinite(b.sensitivity) || b.sensitivity <= 0 || b.sensitivity > 10 || b.code < 0) return false;
      switch (b.device) {
        case InputDevice::Key: if (!IsInputKeyCode(b.code)) return false; break;
        case InputDevice::MouseButton: if (b.code >= MaxMouseButtons) return false; break;
        case InputDevice::GamepadButton: if (b.code >= MaxGamepadButtons) return false; break;
        case InputDevice::GamepadAxis: if (b.code >= MaxGamepadAxes) return false; break;
        default: return false;
      }
    }
  }
  return true;
}

namespace {
float Value(const InputBinding& binding, const InputDevices& state) {
  const auto code = binding.code;
  float value = 0;
  switch (binding.device) {
    case InputDevice::Key: value = state.keys[code] ? 1.0f : 0.0f; break;
    case InputDevice::MouseButton: value = state.mouse[code] ? 1.0f : 0.0f; break;
    case InputDevice::GamepadButton: {
      const auto& pad = state.pads[binding.gamepad];
      value = pad.connected && pad.buttons[code] ? 1.0f : 0.0f;
      break;
    }
    case InputDevice::GamepadAxis: {
      const auto& pad = state.pads[binding.gamepad];
      const float physical = pad.connected ? pad.axes[code] : 0.0f;
      if (std::isfinite(physical) && std::abs(physical) > binding.deadzone) {
        value = std::copysign((std::min(std::abs(physical), 1.0f) - binding.deadzone) / (1.0f - binding.deadzone), physical);
      }
      break;
    }
  }
  return std::clamp(value * binding.sensitivity * (binding.inverted ? -1.0f : 1.0f), -1.0f, 1.0f);
}
bool IsDown(const NamedInput& input, const InputDevices& state) {
  return std::ranges::any_of(input.bindings, [&](const auto& b) { return Value(b, state) >= 0.5f; });
}
}

void InputActions::Start(InputCatalog catalog) {
  mCatalog = ValidateInputCatalog(catalog) ? std::move(catalog) : InputCatalog{};
  Reset();
}

void InputActions::Evaluate(const InputDevices& devices, std::span<const DigitalInputChange> changes,
                            bool enabled, ScriptInputState& output) {
  output.actionsDown.clear(); output.actionsPressed.clear(); output.actionsReleased.clear();
  output.axes.clear(); output.axes2D.clear(); output.connectedGamepads = 0;
  output.actionsActive = enabled;
  output.resetActionEdges = !enabled || !mHadSample;
  if (!enabled) { Reset(); return; }
  for (int i = 0; i < MaxGamepads; ++i) if (devices.pads[i].connected) output.connectedGamepads |= std::uint32_t(1) << i;
  for (const auto& [name, input] : mCatalog) {
    if (input.kind == InputKind::Action) {
      const bool down = IsDown(input, devices);
      if (down) output.actionsDown.insert(name);
      if (!mHadSample) continue; // Entering Play or regaining focus does not generate an edge.
      auto state = mPrevious;
      bool previous = IsDown(input, state);
      auto edge = [&](bool next) {
        if (next != previous) (next ? output.actionsPressed : output.actionsReleased).insert(name);
        previous = next;
      };
      for (const auto& change : changes) {
        if (!std::ranges::any_of(input.bindings, [&](const auto& b) { return b.device == change.device && b.code == change.code; })) continue;
        if (change.device == InputDevice::Key && IsInputKeyCode(change.code)) state.keys.set(change.code, change.down);
        else if (change.device == InputDevice::MouseButton && change.code >= 0 && change.code < MaxMouseButtons) state.mouse.set(change.code, change.down);
        else continue;
        edge(IsDown(input, state));
      }
      edge(down); // Reconcile polled state and gamepad changes (including disconnect).
    } else {
      glm::vec2 positive(0), negative(0);
      for (const auto& binding : input.bindings) {
        const auto value = Value(binding, devices);
        const auto i = binding.component;
        positive[i] = std::max(positive[i], value);
        negative[i] = std::min(negative[i], value);
      }
      const auto axis = positive + negative;
      if (input.kind == InputKind::Axis) output.axes.emplace(name, axis.x);
      else output.axes2D.emplace(name, axis);
    }
  }
  mPrevious = devices;
  mHadSample = true;
}

} // namespace scripting
