#pragma once

#include <array>
#include <bitset>
#include <span>

#include "ScriptTypes.h"

namespace scripting {

// Engine-side configuration and hardware sampling. The DLL sees only the evaluated snapshot.
enum class InputKind { Action, Axis, Axis2D };
enum class InputDevice { Key, MouseButton, GamepadButton, GamepadAxis };
struct InputBinding {
  InputDevice device = InputDevice::Key;
  int code = 32; // GLFW_SPACE
  int gamepad = 0;
  int component = 0; // 0 = X, 1 = Y (Axis2D only)
  float deadzone = 0.15f;
  float sensitivity = 1.0f;
  bool inverted = false;
};
struct NamedInput {
  InputKind kind = InputKind::Action;
  std::vector<InputBinding> bindings;
};
using InputCatalog = std::map<std::string, NamedInput, std::less<>>;
inline constexpr std::size_t MaxNamedInputs = 128, MaxInputBindings = 16;
inline constexpr int MaxInputKeys = 349, MaxMouseButtons = 8, MaxGamepads = 16, MaxGamepadButtons = 15, MaxGamepadAxes = 6;

struct InputDevices {
  std::bitset<MaxInputKeys> keys;
  std::bitset<MaxMouseButtons> mouse;
  struct Pad {
    bool connected = false;
    std::bitset<MaxGamepadButtons> buttons;
    std::array<float, MaxGamepadAxes> axes{}; // Stick [-1,1], triggers [0,1] after normalization.
  };
  std::array<Pad, MaxGamepads> pads{};
};
struct DigitalInputChange {
  InputDevice device;
  int code;
  bool down;
};
bool IsInputKeyCode(int code);
bool ValidateInputCatalog(const InputCatalog& catalog);

class InputActions {
public:
  void Start(InputCatalog catalog);
  // Called on focus loss, including loss and regain within one GLFW poll.
  void Reset() { mHadSample = false; }
  void Evaluate(const InputDevices& devices, std::span<const DigitalInputChange> changes,
                bool enabled, ScriptInputState& output);
private:
  InputCatalog mCatalog;
  InputDevices mPrevious;
  bool mHadSample = false;
};

} // namespace scripting
