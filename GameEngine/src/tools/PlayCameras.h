#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "../scripting/ScriptTypes.h"

class Camera;
class AssimpInstance;

// Owns separate camera copies. Never consults an editor camera after Start.
class PlayCameras {
public:
  void Start(const std::vector<std::shared_ptr<Camera>>& authored, int selected);
  void Stop();
  void Replace(PlayCameras prepared) noexcept; // Publish staged scene cameras with a new handle generation.
  std::shared_ptr<Camera> Active() const;
  void Cycle(int direction);
  scripting::CameraId Id() const;
  scripting::LayerMask VisibilityMask() const noexcept;
  scripting::CameraId Find(std::string_view name) const;
  std::optional<scripting::ScriptCameraState> State() const;
  bool Apply(const scripting::detail::CameraCommand& command, const std::shared_ptr<AssimpInstance>& target);
  // Legacy auto-follow falls back to the authored target. Explicit targets are never silently retargeted.
  void ResolveTarget(const std::shared_ptr<AssimpInstance>& legacy, const std::function<bool(const AssimpInstance*)>& isLive);
  // Compose once per frame after the active controller/follow bone update; never mutates a camera.
  struct RenderView {
    glm::mat4 view;
    float fov, orthoScale;
  };
  RenderView ComposeView(float scaledDelta);
  void Present(const glm::mat4& projectionView, glm::vec2 viewportOrigin, glm::vec2 viewportSize);
  std::optional<glm::vec2> WorldToScreen(glm::vec3 position) const;
  std::optional<scripting::ScriptScreenRay> ScreenToWorldRay(glm::vec2 pixel) const;
private:
  struct Entry {
    std::shared_ptr<Camera> camera;
    std::weak_ptr<AssimpInstance> target;
    bool explicitTarget = false;
    scripting::LayerMask visibilityMask = scripting::AllGameplayLayers;
  };
  std::vector<Entry> mCameras;
  std::size_t mActive = 0;
  std::uint64_t mGeneration = 0;
  struct Screen { glm::mat4 matrix; glm::vec2 origin, size; };
  std::optional<Screen> mScreen;
  struct Pose {
    glm::vec3 position;
    glm::quat orientation;
    float fov, orthoScale;
    bool orthographic;
  };
  struct Blend { Pose source; float duration, elapsed = 0; };
  struct Shake { float intensity, duration, elapsed = 0; };
  static Pose ReadPose(Camera& camera);
  bool Contains(scripting::CameraId id) const;
  void Cut(std::size_t slot);
  void ResetPresentation();
  std::optional<Pose> mLastBasePose;
  std::optional<Blend> mBlend;
  std::optional<Shake> mShake;
};
