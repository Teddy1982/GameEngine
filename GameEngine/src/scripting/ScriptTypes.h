#pragma once

#include <cmath>
#include <cstdint>
#include <compare>
#include <set>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace scripting {

inline constexpr std::size_t MaxScriptPointLights = 32; // Matches shader/assimp_scene.glsl.
struct ScriptPointLight {
  glm::vec3 position{0.0f, 2.0f, 0.0f};
  glm::vec3 color{1.0f};
  float intensity = 1.0f;
  float range = 10.0f;

  bool isValid() const {
    for (int axis = 0; axis < 3; ++axis) {
      if (!std::isfinite(position[axis]) || !std::isfinite(color[axis]) ||
          color[axis] < 0.0f || color[axis] > 1.0f) return false;
    }
    return std::isfinite(intensity) && intensity >= 0.0f && std::isfinite(range) && range >= 0.01f;
  }
  bool operator==(const ScriptPointLight&) const = default;
};

/// Scene-local rendering overrides. Empty fields use the renderer's normal scene settings.
struct ScriptEnvironmentOverrides {
  std::optional<float> fogDensity;
  std::optional<glm::vec3> mainLightColor;
  std::optional<float> mainLightIntensity;
  std::optional<bool> skyboxVisible;
  std::optional<std::vector<ScriptPointLight>> pointLights; // Engaged and empty disables authored lights.
  std::optional<bool> fogEnabled; ///< False temporarily suppresses either authored or overridden density.
  std::optional<glm::vec3> fogColor; ///< Final linear RGB fog color in [0,1]; unset derives it from the main light.
  std::optional<glm::vec3> ambientLight; ///< Linear RGB ambient contribution in [0,1]; unset uses the main light.
};
namespace detail {
inline bool ValidEnvironmentOverrides(const ScriptEnvironmentOverrides& state) {
  if (state.fogDensity && !(*state.fogDensity >= 0 && *state.fogDensity <= 0.1f)) return false;
  if (state.mainLightIntensity && !(*state.mainLightIntensity >= 0 && *state.mainLightIntensity <= 1)) return false;
  if (state.pointLights) {
    if (state.pointLights->size() > MaxScriptPointLights) return false;
    for (const auto& light : *state.pointLights) if (!light.isValid()) return false;
  }
  const auto validColor = [](const std::optional<glm::vec3>& color) {
    if (color) for (int i = 0; i < 3; ++i)
      if (!((*color)[i] >= 0 && (*color)[i] <= 1)) return false;
    return true;
  };
  return validColor(state.mainLightColor) && validColor(state.fogColor) && validColor(state.ambientLight);
}
}

enum class ScriptDebugCategory : unsigned { Gameplay, Physics, Navigation, AI };
inline constexpr unsigned AllScriptDebugCategories = 0xF;
/// Visual policy for a queued world-space primitive. RGB uses [0,1].
struct ScriptDebugStyle {
  glm::vec3 color{1.0f};
  float duration = 0; ///< Scaled gameplay seconds; zero draws for one frame.
  bool depthTest = true;
  ScriptDebugCategory category = ScriptDebugCategory::Gameplay;
};
namespace detail {
enum class DebugSeverity { Legacy, Info, Warning, Error };
enum class DebugShape { Line, Sphere, Box, Capsule, Point, Arrow };
struct DebugPrimitive {
  DebugShape shape;
  glm::vec3 origin{0}, vector{0}, rotation{0};
  float radius = 0, height = 0;
};
}

/// Linear RGBA channels in [0,1]. Distinct from a general-purpose vec4.
struct ScriptColor {
  glm::vec4 rgba{1.0f};
  bool operator==(const ScriptColor&) const = default;
};
/// Stable enum code; optional display labels belong to property metadata, not scenes.
struct ScriptEnum {
  int value = 0;
  bool operator==(const ScriptEnum&) const = default;
};
namespace detail {
// Return zero for invalid input, 1 for lowercase, 2 if normalization is needed.
inline int ObjectGuidForm(std::string_view text) {
  if (text.size() != 36) return 0;
  bool nonzero = false, uppercase = false;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (c != '-') return 0;
    } else {
      const bool upper = c >= 'A' && c <= 'F';
      if (!upper && !(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) return 0;
      uppercase |= upper;
      nonzero |= c != '0';
    }
  }
  return nonzero ? (uppercase ? 2 : 1) : 0;
}
}
/// Stable scene-local GUID. Empty is an unassigned reference; never store GameObjectId here.
struct GameObjectReference {
  std::string objectId;
  bool operator==(const GameObjectReference&) const = default;
};
/// Path relative to Assets/Prefabs. Empty references are unassigned.
struct PrefabReference { std::string path; bool operator==(const PrefabReference&) const = default; };
/// Name of a Play scene under Assets/Scenes, without .scene.yml.
struct SceneReference { std::string name; bool operator==(const SceneReference&) const = default; };
/// Path relative to Assets, for one-shots rather than named Inspector sources.
struct AudioAssetReference { std::string path; bool operator==(const AudioAssetReference&) const = default; };
/// Path relative to Assets for an already resident model. Empty is unassigned.
struct ModelAssetReference { std::string path; bool operator==(const ModelAssetReference&) const = default; };
/// Path relative to Assets for a PNG/JPEG image; empty is unassigned.
struct TextureAssetReference { std::string path; bool operator==(const TextureAssetReference&) const = default; };
using ScriptValue = std::variant<bool, int, float, std::string, glm::vec3, double, glm::vec2, glm::vec4,
                                 ScriptColor, glm::quat, ScriptEnum, GameObjectReference, PrefabReference, SceneReference, AudioAssetReference, ModelAssetReference, TextureAssetReference>;
using ScriptVariables = std::map<std::string, ScriptValue, std::less<>>;
// Separate from scene values: no runtime handles and no change to scene type tokens.
using ScriptSaveValue = std::variant<bool, int, float, double, std::string, glm::vec2, glm::vec3, glm::vec4>;
namespace detail { enum class SaveOp { Remove, Clear, Save, Load, Delete }; }

// The order matches ScriptValue's alternatives. These tokens are part of the scene format.
inline constexpr const char* ValueTypes[] = {"bool", "int", "float", "string", "vec3", "double", "vec2", "vec4", "color", "quat", "enum", "gameobject-ref", "prefab-ref", "scene-ref", "audio-ref", "model-ref", "texture-ref"};
static_assert(std::size(ValueTypes) == std::variant_size_v<ScriptValue>);

inline bool IsValidName(std::string_view name) {
  constexpr std::string_view first = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_";
  return !name.empty() && first.find(name.front()) != std::string_view::npos &&
      name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789") == std::string_view::npos;
}

inline bool IsFinite(glm::vec3 value) {
  return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

namespace detail {
template<class T> inline constexpr bool IsScriptVector = std::is_same_v<T, glm::vec2> ||
    std::is_same_v<T, glm::vec3> || std::is_same_v<T, glm::vec4>;
}

namespace detail {
// Lexical validation only. The existing project asset resolver checks actual files and containment.
inline bool IsAssetReferencePath(std::string_view text) {
  if (text.empty() || text.size() > 260 || text.back() == '/' || text.find_first_of("\\:<>\"|?*") != text.npos) return false;
  for (const unsigned char c : text) if (c < 32) return false;
  while (!text.empty()) {
    const auto slash = text.find('/');
    const auto part = text.substr(0, slash);
    if (part.empty() || part.back() == '.' || part.back() == ' ') return false;
    if (slash == text.npos) break;
    text.remove_prefix(slash + 1);
  }
  return true;
}
inline bool EndsWithAsciiInsensitive(std::string_view text, std::string_view suffix) {
  if (text.size() <= suffix.size()) return false;
  text.remove_prefix(text.size() - suffix.size());
  for (std::size_t i = 0; i < suffix.size(); ++i) {
    const auto c = text[i];
    if ((c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c) != suffix[i]) return false;
  }
  return true;
}
inline bool ValidReference(const PrefabReference& ref) {
  return ref.path.empty() || (IsAssetReferencePath(ref.path) && ref.path.ends_with(".prefab"));
}
inline bool ValidReference(const SceneReference& ref) {
  return ref.name.empty() || (ref.name.size() <= 64 && IsValidName(ref.name));
}
inline bool ValidReference(const ModelAssetReference& ref) {
  if (ref.path.empty()) return true;
  if (!IsAssetReferencePath(ref.path)) return false;
  const auto file = std::string_view(ref.path).substr(ref.path.find_last_of('/') + 1);
  for (const auto ext : {".gltf", ".glb", ".fbx", ".obj", ".dae", ".blend", ".3ds", ".ply", ".stl"})
    if (EndsWithAsciiInsensitive(file, ext)) return true;
  return false;
}
inline bool ValidReference(const TextureAssetReference& ref) {
  if (ref.path.empty()) return true;
  if (!IsAssetReferencePath(ref.path)) return false;
  const auto file = std::string_view(ref.path).substr(ref.path.find_last_of('/') + 1);
  return EndsWithAsciiInsensitive(file, ".png") || EndsWithAsciiInsensitive(file, ".jpg") ||
      EndsWithAsciiInsensitive(file, ".jpeg");
}
inline bool ValidReference(const AudioAssetReference& ref) {
  return ref.path.empty() || (IsAssetReferencePath(ref.path) &&
      (EndsWithAsciiInsensitive(ref.path, ".wav") || EndsWithAsciiInsensitive(ref.path, ".ogg") ||
       EndsWithAsciiInsensitive(ref.path, ".flac") || EndsWithAsciiInsensitive(ref.path, ".mp3")));
}
}

inline bool IsValidValue(const ScriptValue& value) {
  return std::visit([](const auto& typed) {
    using T = std::decay_t<decltype(typed)>;
    if constexpr (std::is_same_v<T, PrefabReference> || std::is_same_v<T, SceneReference> || std::is_same_v<T, AudioAssetReference> || std::is_same_v<T, ModelAssetReference> || std::is_same_v<T, TextureAssetReference>)
      return detail::ValidReference(typed);
    if constexpr (std::is_same_v<T, GameObjectReference>) return typed.objectId.empty() || detail::ObjectGuidForm(typed.objectId) == 1;
    if constexpr (std::is_floating_point_v<T>) return std::isfinite(typed);
    if constexpr (std::is_same_v<T, glm::quat>) return std::abs(glm::dot(typed, typed) - 1.0f) <= 1e-4f;
    if constexpr (std::is_same_v<T, ScriptColor>) {
      for (int i = 0; i < 4; ++i) if (!(typed.rgba[i] >= 0 && typed.rgba[i] <= 1)) return false;
    }
    if constexpr (detail::IsScriptVector<T>) {
      for (int i = 0; i < T::length(); ++i) if (!std::isfinite(typed[i])) return false;
    }
    return true;
  }, value);
}

struct ScriptPropertyMetadata {
  std::string displayName;
  std::string category;
  std::string tooltip;
  std::optional<double> minimum;
  std::optional<double> maximum;
  std::optional<double> step;
  bool readOnly = false; // Inspector only. Runtime writes still obey type and bounds.
  std::map<int, std::string> enumLabels; ///< Nonempty table restricts accepted ScriptEnum property codes.
};
using ScriptPropertyMetadataMap = std::map<std::string, ScriptPropertyMetadata, std::less<>>;

inline bool PropertyValueAllowed(const ScriptValue& value, const ScriptPropertyMetadata* meta) {
  if (!IsValidValue(value)) return false;
  if (!meta) return true;
  if (const auto* code = std::get_if<ScriptEnum>(&value); code && !meta->enumLabels.empty() &&
      !meta->enumLabels.contains(code->value)) return false;
  if (!meta->minimum && !meta->maximum) return true;
  const auto inRange = [meta](double v) {
    return (!meta->minimum || v >= *meta->minimum) && (!meta->maximum || v <= *meta->maximum);
  };
  return std::visit([&](const auto& typed) {
    using T = std::decay_t<decltype(typed)>;
    if constexpr (std::is_same_v<T, int> || std::is_floating_point_v<T>) return inRange(typed);
    if constexpr (std::is_same_v<T, ScriptColor>) {
      for (int i = 0; i < 4; ++i) if (!inRange(typed.rgba[i])) return false;
    }
    if constexpr (detail::IsScriptVector<T>) {
      for (int i = 0; i < T::length(); ++i) if (!inRange(typed[i])) return false;
    }
    return true;
  }, value);
}

// IDs are valid for one Play world; serials are never recycled within it.
struct GameObjectId {
  std::uint64_t generation = 0, serial = 0;
  explicit operator bool() const { return generation != 0 && serial != 0; }
  auto operator<=>(const GameObjectId&) const = default;
};
/// Runtime identity of an authored UI node; never serialize this handle.
struct UIId {
  std::uint64_t generation = 0;
  std::uint32_t slot = 0; // 1-based; stable until scene replacement.
  explicit operator bool() const { return generation != 0 && slot != 0; }
  auto operator<=>(const UIId&) const = default;
};
inline constexpr std::string_view UIButtonClick = "UI.ButtonClick";
/// User edit; ScriptEvent::ui identifies the widget. Payload: bool for checkbox, float for slider, string for text input.
inline constexpr std::string_view UIValueChanged = "UI.ValueChanged";
/// Sampled mouse transitions: ScriptEvent::ui identifies the control; no sender or payload.
inline constexpr std::string_view UIPointerEnter = "UI.PointerEnter";
inline constexpr std::string_view UIPointerExit = "UI.PointerExit";
/// Enter on a focused TextInput; carries its current text as a std::string payload.
inline constexpr std::string_view UISubmit = "UI.Submit";
namespace detail {
enum class UIInterest : unsigned { Button = 1, Value = 2, Pointer = 4, Submit = 8 };
enum class UIOp { Text, Visible, Enabled, Value, Maximum, Color, Image, Position, Size, Checked, SliderValue, Focus, DropdownOption, ScrollY };
struct UICommand {
  UIOp op;
  std::string_view text{};
  glm::vec4 vector{0};
  bool flag = false;
};
}
/// Last request state within the current Play session (not fractional streaming progress).
/// State of an opt-in kinematic path follower.
enum class ScriptNavigationState { Disabled, Idle, Moving, Stopped, Blocked, Reached };
namespace detail {
enum class NavigationOp { Enable, Disable, Destination, Speed, StoppingDistance, Stop, Resume, Acceleration, Deceleration, TurnSpeed, ClearDestination, AlternateDestination, ReplanOnBlock, ReplanInterval, ObstacleLookahead, LocalDetours, ProactiveDetours };
}

enum class ScriptSceneLoadState { Idle, Queued, Succeeded, Failed, Preparing };
inline constexpr std::string_view ScriptEntryScene = "@entry";
namespace detail {
inline bool IsSceneName(std::string_view name) {
  return name == ScriptEntryScene || (name.size() <= 64 && IsValidName(name));
}
}
using LayerMask = std::uint32_t;
inline constexpr unsigned MaxGameplayLayers = 32;
constexpr LayerMask LayerBit(unsigned layer) {
  return layer < MaxGameplayLayers ? (LayerMask(1) << layer) : 0;
}
inline constexpr LayerMask AllGameplayLayers = ~LayerMask{0};

struct CameraId {
  std::uint64_t generation = 0;
  std::uint32_t slot = 0;
  explicit operator bool() const { return generation != 0; }
  auto operator<=>(const CameraId&) const = default;
};
enum class ScriptCameraType { Free, FirstPerson, ThirdPerson, Stationary, StationaryFollowing };
struct ScriptCameraState {
  glm::vec3 position{0};
  glm::vec2 rotation{0}; // yaw, pitch (degrees)
  float fov = 90, distance = 15;
  glm::vec3 offset{0};
  ScriptCameraType type = ScriptCameraType::Free;
  bool orthographic = false;
  LayerMask visibilityMask = AllGameplayLayers;
};
struct ScriptScreenRay { glm::vec3 origin{0}, direction{0}; };
namespace detail {
enum class CameraOp { Activate, Position, Rotation, Target, Fov, Distance, Offset, Type, Blend, Shake, VisibilityMask };
struct CameraCommand {
  CameraOp op;
  CameraId camera;
  GameObjectId target;
  glm::vec3 vector{0};
  float value = 0;
  ScriptCameraType type = ScriptCameraType::Free;
  LayerMask visibilityMask = AllGameplayLayers;
};
}

/// Scene pose of a live object. Rotation is XYZ Euler degrees, scale is uniform.
struct ScriptObjectTransform {
  glm::vec3 position{0}, rotation{0};
  float scale = 1;
};

/// Snapshot of a live dynamic or kinematic simulation body (not a trigger/query shape).
struct ScriptBodyState {
  bool kinematic, gravityEnabled, sleeping;
  float mass, linearDamping, angularDamping;
  glm::vec3 angularVelocity; ///< World-space radians/second.
};

namespace detail {
// Value-only internal commands cross the DLL boundary. No SDK types or pointers escape.
enum class BodyOp { Impulse, Torque, AngularVelocity, Mass, LinearDamping, AngularDamping, Gravity, Wake, Sleep, Teleport, MoveKinematic, Kinematic, CollisionEnabled };
struct BodyCommand {
  BodyOp op;
  glm::vec3 vector{0};
  std::optional<glm::vec3> rotation;
  float scalar = 0;
  bool flag = false;
};

// GLM Euler construction is Rz * Ry * Rx. Explicit extraction also handles
// the singular 90-degree yaw without introducing unintended roll.
inline glm::vec3 EulerDegrees(const glm::mat3& basis) {
  const float cosY = glm::length(glm::vec2(basis[0]));
  const float yaw = std::atan2(-basis[0].z, cosY);
  const float pitch = cosY > 1e-6f ? std::atan2(basis[1].z, basis[2].z)
                                 : std::atan2(-basis[2].y, basis[1].y);
  const float roll = cosY > 1e-6f ? std::atan2(basis[0].y, basis[0].x) : 0.0f;
  return glm::degrees(glm::vec3(pitch, yaw, roll));
}

} // namespace detail

/// Authoring defaults; runtime updates are discarded when Play stops.
struct GameplayObjectSettings {
  std::string tag;
  unsigned layer = 0;
  bool active = true;
  bool empty() const { return tag.empty() && layer == 0 && active; }
};
inline bool IsValidTag(std::string_view tag) { return tag.empty() || (tag.size() <= 64 && IsValidName(tag)); }

/// Audio status describes a configured source, not a file or a temporary voice.
enum class ScriptSoundState { Stopped, Queued, Playing, LoadFailed, Paused };
enum class ScriptAudioBus { Music, Effects, Dialog };
namespace detail {
enum class AudioOp { Pause, Resume, Pitch, Loop, Position, FadeIn, FadeOut, CrossFade, BusVolume, BusMute };
struct AudioCommand {
  AudioOp op;
  std::string_view name, destination;
  float value = 0;
  bool flag = false;
  glm::vec3 position{0};
  ScriptAudioBus bus = ScriptAudioBus::Effects;
};
}

struct ScriptTimeState {
  float delta = 0, unscaledDelta = 0, scale = 1;
  double gameTime = 0, realTime = 0;
  bool paused = false;
};
inline constexpr float ScriptFixedStep = 1.0f / 60.0f;

namespace detail {
enum class TimerOp { Set, Cancel, Pause, Resume, Reset };
enum class TimerQuery { Remaining, Elapsed, Running };
enum class ClockOp { Scale, Pause, Resume };
}

struct ScriptInputState {
  std::set<int> down, pressed, released;
  glm::vec2 mousePosition{0.0f}, mouseDelta{0.0f};
  bool focused = true;
  std::set<std::string, std::less<>> actionsDown, actionsPressed, actionsReleased;
  std::map<std::string, float, std::less<>> axes;
  std::map<std::string, glm::vec2, std::less<>> axes2D;
  glm::vec2 mouseScrollDelta{0};
  std::uint32_t connectedGamepads = 0;
  bool actionsActive = true, resetActionEdges = false;
};
struct ScriptRayHit {
  GameObjectId object;
  glm::vec3 position, normal;
  float distance = 0;
};
/// Filter for the extended queries only. Level geometry is independent of object layers/tags.
struct ScriptPhysicsFilter {
  LayerMask layers = ~LayerMask(0);
  std::string_view tag; ///< Exact, case-sensitive object tag; empty accepts all.
  bool includeStatic = true; ///< Includes static query-only shapes and, if enabled, level geometry.
  bool includeDynamic = true; ///< Includes authored kinematics and, if enabled, triggers.
  bool includeTriggers = false; ///< Adds trigger candidates; does not exclude other shapes.
  bool includeSelf = false;
  bool includeLevel = false;
};

/// Query hit for a primary object shape or the cooked level. Empty object denotes the level.
struct ScriptPhysicsHit {
  GameObjectId object;
  bool level = false;
  bool trigger = false;
  bool initialOverlap = false;
  float distance = 0;
  std::optional<glm::vec3> position, normal; ///< Empty if not reported (e.g. overlap queries).
};

namespace detail {
enum class QueryShape { Ray, Sphere, Capsule, Box };
struct PhysicsQuery {
  QueryShape shape;
  glm::vec3 center, direction{0}, rotation{0}, halfExtents{0};
  float distance = 0, radius = 0, halfHeight = 0;
  bool overlap = false, multiple = false;
  unsigned maxHits = 1;
};
inline constexpr unsigned MaxPhysicsQueryHits = 128;
} // namespace detail

struct ScriptAnimationState {
  unsigned clip = 0;
  float milliseconds = 0, speedMultiplier = 1;
  bool paused = false;
};
/// A copied marker crossed by a script-driven skeletal clip.
struct ScriptAnimationEvent {
  std::string name, clipName;
  unsigned clip = 0;
  float phase = 0, seconds = 0;
  bool finished = false;
};
struct ScriptAnimationInfo {
  std::string name;
  unsigned clip = 0;
  float seconds = 0, duration = 0;
  bool explicitClip = false, playing = false, loop = false;
};
/// World-space sampled skeletal pose before renderer-only head animation and IK.
struct ScriptBonePose {
  glm::mat4 transform{1};
  std::optional<glm::quat> rotation; ///< Empty if the sampled matrix has no decomposable rotation.
};
/// Copyable gameplay message. Empty payload and a mismatched T both return std::nullopt.
struct ScriptEvent {
  std::string name;
  GameObjectId sender;
  std::optional<ScriptValue> value;
  UIId ui; ///< Set only on native UI notifications.
  template<class T> std::optional<T> GetValue() const {
    if (value) if (const auto* result = std::get_if<T>(&*value)) return *result;
    return {};
  }
};

struct ScriptContact {
  GameObjectId other; // Empty if the counterpart is the level or was removed.
  bool entered = false, trigger = false;
};

/// Geometry of the participating shape, not the model or a PhysX pointer.
enum class ScriptColliderKind { Unknown, Box, Sphere, Capsule, TriangleMesh };
enum class ScriptContactPhase { Enter, Stay, Exit };

/// Collision read from the receiving object's perspective. Measurements may be absent.
struct ScriptCollision {
  GameObjectId other; ///< Empty for level geometry or an unavailable counterpart on Exit.
  bool level = false;
  ScriptColliderKind selfCollider = ScriptColliderKind::Unknown, otherCollider = ScriptColliderKind::Unknown;
  std::optional<glm::vec3> position; ///< A representative world-space point, not the entire manifold.
  std::optional<glm::vec3> normal; ///< Points from the other collider toward the receiving collider.
  std::optional<glm::vec3> relativeVelocity; ///< Pre-solver linear velocity of Self minus Other, in world units/s.
  std::optional<glm::vec3> impulse; ///< Solver impulse at the reported point, oriented toward Self (N*s).
};

/// Trigger overlap; PhysX does not provide contact point, normal or impulse for triggers.
struct ScriptTrigger {
  GameObjectId other;
  bool level = false;
  bool selfIsTrigger = false; ///< False on the receiving non-trigger counterpart.
  ScriptColliderKind selfCollider = ScriptColliderKind::Unknown, otherCollider = ScriptColliderKind::Unknown;
};

struct ScriptComponentSettings {
  std::string classId;
  bool enabled = true;
  ScriptVariables overrides;
  std::string project; // Empty only for legacy, unscoped scene components.
  // Opaque serialized values from a newer scene format; never passed to ScriptContext.
  std::map<std::string, std::string, std::less<>> opaqueOverrides;
};

struct ScriptSettings {
  ScriptVariables variables;
  std::vector<ScriptComponentSettings> components;

  bool empty() const { return variables.empty() && components.empty(); }
};

} // namespace scripting
