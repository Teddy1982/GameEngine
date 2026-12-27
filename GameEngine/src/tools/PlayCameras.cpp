#include "PlayCameras.h"
#include "Camera.h"

#include <algorithm>

using namespace scripting;
namespace {
ScriptCameraType ToScript(cameraType type) {
  switch (type) {
    case cameraType::firstPerson: return ScriptCameraType::FirstPerson;
    case cameraType::thirdPerson: case cameraType::thirdPerson_editMode: return ScriptCameraType::ThirdPerson;
    case cameraType::stationary: return ScriptCameraType::Stationary;
    case cameraType::stationaryFollowing: return ScriptCameraType::StationaryFollowing;
    default: return ScriptCameraType::Free;
  }
}
std::optional<cameraType> ToEngine(ScriptCameraType type) {
  switch (type) {
    case ScriptCameraType::Free: return cameraType::free;
    case ScriptCameraType::FirstPerson: return cameraType::firstPerson;
    case ScriptCameraType::ThirdPerson: return cameraType::thirdPerson;
    case ScriptCameraType::Stationary: return cameraType::stationary;
    case ScriptCameraType::StationaryFollowing: return cameraType::stationaryFollowing;
  }
  return {};
}
glm::vec3 Offset(const CameraSettings& s) {
  if (s.csCamType == cameraType::thirdPerson) return s.csRuntimeThirdPersonOffset;
  if (s.csCamType == cameraType::stationaryFollowing) return s.csRuntimeStationaryOffset;
  return s.csFirstPersonOffsets;
}
}

void PlayCameras::Start(const std::vector<std::shared_ptr<Camera>>& authored, int selected) {
  Stop();
  ++mGeneration;
  for (const auto& source : authored) {
    if (!source) { mCameras.push_back({}); continue; }
    auto copy = std::make_shared<Camera>(*source);
    auto settings = copy->getCameraSettings();
    const auto target = settings.csInstanceToFollow;
    settings.csInstanceToFollow.reset(); // All Play fallback targets are revalidated before use.
    if (settings.csCamType == cameraType::thirdPerson_editMode) settings.csCamType = cameraType::thirdPerson;
    settings.csRuntimeThirdPersonOffset = {0, settings.csThirdPersonHeightOffset, 0};
    settings.csRuntimeStationaryOffset = {0, settings.csFollowCamHeightOffset, 0};
    settings.csUseRuntimeCameraOffsets = true;
    copy->setCameraSettings(settings);
    copy->setRuntimeFollowTarget(nullptr);
    copy->refreshViewDirection();
    mCameras.push_back({std::move(copy), target, false, settings.csPlayVisibilityMask});
  }
  if (selected >= 0 && static_cast<std::size_t>(selected) < mCameras.size() && mCameras[selected].camera) mActive = selected;
  else {
    const auto first = std::ranges::find_if(mCameras, [](const auto& e) { return e.camera != nullptr; });
    if (first != mCameras.end()) mActive = first - mCameras.begin();
  }
}
void PlayCameras::Stop() {
  mCameras.clear();
  mActive = 0;
  ResetPresentation();
}
void PlayCameras::Replace(PlayCameras prepared) noexcept {
  mCameras = std::move(prepared.mCameras);
  mActive = prepared.mActive;
  ++mGeneration;
  ResetPresentation();
}
void PlayCameras::ResetPresentation() {
  mScreen.reset();
  mLastBasePose.reset();
  mBlend.reset();
  mShake.reset();
}
bool PlayCameras::Contains(CameraId id) const {
  return id && id.generation == mGeneration && id.slot < mCameras.size() && mCameras[id.slot].camera;
}
void PlayCameras::Cut(std::size_t slot) {
  mActive = slot;
  mBlend.reset();
  mShake.reset();
  // Leave the previous screen sample available until the next render.
}
std::shared_ptr<Camera> PlayCameras::Active() const {
  return mActive < mCameras.size() ? mCameras[mActive].camera : nullptr;
}
void PlayCameras::Cycle(int direction) {
  if (!Active() || direction == 0) return;
  if (direction < 0 && mActive > 0 && mCameras[mActive-1].camera) Cut(mActive - 1);
  if (direction > 0 && mActive + 1 < mCameras.size() && mCameras[mActive+1].camera) Cut(mActive + 1);
}
CameraId PlayCameras::Id() const {
  return Active() ? CameraId{mGeneration, static_cast<std::uint32_t>(mActive)} : CameraId{};
}
LayerMask PlayCameras::VisibilityMask() const noexcept {
  return mActive < mCameras.size() && mCameras[mActive].camera ? mCameras[mActive].visibilityMask : AllGameplayLayers;
}
CameraId PlayCameras::Find(std::string_view name) const {
  for (std::size_t i = 0; i < mCameras.size(); ++i)
    if (mCameras[i].camera && mCameras[i].camera->getName() == name) return {mGeneration, static_cast<std::uint32_t>(i)};
  return {};
}
std::optional<ScriptCameraState> PlayCameras::State() const {
  const auto camera = Active();
  if (!camera) return {};
  const auto s = camera->getCameraSettings();
  return ScriptCameraState{s.csWorldPosition, {s.csViewAzimuth, s.csViewElevation}, camera->getFOV(),
      s.csThirdPersonDistance, Offset(s), ToScript(s.csCamType), s.csCamProjection == cameraProjection::orthogonal, VisibilityMask()};
}
bool PlayCameras::Apply(const detail::CameraCommand& c, const std::shared_ptr<AssimpInstance>& target) {
  using Op = detail::CameraOp;
  const auto camera = Active();
  if (!camera) return false;
  if (c.op == Op::VisibilityMask) {
    if (c.camera && !Contains(c.camera)) return false;
    mCameras[c.camera ? c.camera.slot : mActive].visibilityMask = c.visibilityMask;
    return true;
  }
  if (c.op == Op::Activate || c.op == Op::Blend) {
    if (!Contains(c.camera)) return false;
    if (c.op == Op::Activate || c.value == 0) {
      Cut(c.camera.slot);
      return true;
    }
    if (!std::isfinite(c.value) || c.value < 0 || c.value > 60) return false;
    const Pose source = mLastBasePose ? *mLastBasePose : ReadPose(*camera);
    const auto projection = mCameras[c.camera.slot].camera->getCameraProjection();
    if (source.orthographic != (projection == cameraProjection::orthogonal)) return false;
    mBlend = Blend{source, c.value};
    mActive = c.camera.slot;
    return true;
  }
  if (c.op == Op::Shake) {
    const float intensity = c.vector.x;
    if (!std::isfinite(c.value) || c.value < 0 || c.value > 60 ||
        !std::isfinite(intensity) || intensity < 0 || intensity > 10) return false;
    if (intensity == 0 || c.value == 0) mShake.reset();
    else mShake = Shake{intensity, c.value};
    return true;
  }
  auto s = camera->getCameraSettings();
  switch (c.op) {
    case Op::Position:
      if (!IsFinite(c.vector) || (s.csCamType != cameraType::free && s.csCamType != cameraType::stationary &&
          s.csCamType != cameraType::stationaryFollowing)) return false;
      s.csWorldPosition = c.vector;
      break;
    case Op::Rotation:
      if (!IsFinite(c.vector) || c.vector.y < -89 || c.vector.y > 89 || s.csCamType == cameraType::stationaryFollowing ||
          (s.csCamType == cameraType::firstPerson && s.csFirstPersonLockView)) return false;
      s.csViewAzimuth = std::fmod(std::fmod(c.vector.x, 360.0f) + 360.0f, 360.0f);
      s.csViewElevation = c.vector.y;
      break;
    case Op::Target:
      if (c.target && !target) return false;
      mCameras[mActive].target = target;
      mCameras[mActive].explicitTarget = true;
      return true;
    case Op::Fov:
      if (s.csCamProjection != cameraProjection::perspective || !std::isfinite(c.value) || c.value < 1 || c.value > 179) return false;
      s.csFieldOfView = static_cast<int>(std::lround(c.value));
      break;
    case Op::Distance:
      if (s.csCamType != cameraType::thirdPerson || !std::isfinite(c.value) || c.value < 0.01f || c.value > 10000) return false;
      s.csThirdPersonDistance = c.value;
      break;
    case Op::Offset:
      if (!IsFinite(c.vector)) return false;
      switch (s.csCamType) {
        case cameraType::firstPerson: s.csFirstPersonOffsets = c.vector; break;
        case cameraType::thirdPerson: s.csRuntimeThirdPersonOffset = c.vector; break;
        case cameraType::stationaryFollowing: s.csRuntimeStationaryOffset = c.vector; break;
        default: return false;
      }
      break;
    case Op::Type:
      if (const auto engineType = ToEngine(c.type)) s.csCamType = *engineType;
      else return false;
      break;
    default: return false;
  }
  camera->setCameraSettings(s);
  camera->refreshViewDirection();
  return true;
}

void PlayCameras::ResolveTarget(const std::shared_ptr<AssimpInstance>& legacy, const std::function<bool(const AssimpInstance*)>& isLive) {
  const auto camera = Active();
  if (!camera) return;
  const auto& entry = mCameras[mActive];
  const auto type = ToScript(camera->getCameraType());
  std::shared_ptr<AssimpInstance> target;
  if (type == ScriptCameraType::FirstPerson || type == ScriptCameraType::ThirdPerson || type == ScriptCameraType::StationaryFollowing) {
    target = !entry.explicitTarget && legacy ? legacy : entry.target.lock();
    if (target && !isLive(target.get())) target.reset();
  }
  camera->setRuntimeFollowTarget(target);
}

PlayCameras::Pose PlayCameras::ReadPose(Camera& camera) {
  return {camera.getWorldPosition(), glm::quatLookAtRH(camera.mViewDirection, camera.mUpDirection),
      camera.getFOV(), camera.getOrthoScale(), camera.getCameraProjection() == cameraProjection::orthogonal};
}
PlayCameras::RenderView PlayCameras::ComposeView(float scaledDelta) {
  const auto camera = Active();
  if (!camera) return {glm::mat4(1), 90, 20};
  const float dt = std::isfinite(scaledDelta) ? std::max(0.0f, scaledDelta) : 0.0f;
  Pose pose = ReadPose(*camera);
  if (mBlend) {
    auto& blend = *mBlend;
    blend.elapsed += dt;
    if (blend.elapsed >= blend.duration || pose.orthographic != blend.source.orthographic) mBlend.reset();
    else {
      const float t = glm::smoothstep(0.0f, 1.0f, blend.elapsed / blend.duration);
      pose.position = glm::mix(blend.source.position, pose.position, t);
      pose.orientation = glm::normalize(glm::slerp(blend.source.orientation, pose.orientation, t));
      pose.fov = glm::mix(blend.source.fov, pose.fov, t);
      pose.orthoScale = glm::mix(blend.source.orthoScale, pose.orthoScale, t);
    }
  }
  mLastBasePose = pose;
  if (mShake) {
    auto& shake = *mShake;
    shake.elapsed += dt;
    if (shake.elapsed >= shake.duration) mShake.reset();
    else {
      const float amplitude = shake.intensity * (1.0f - shake.elapsed / shake.duration);
      const glm::vec3 wave(std::cos(73 * shake.elapsed), std::sin(101 * shake.elapsed), 0);
      pose.position += pose.orientation * (wave * (amplitude * 0.70710678f));
    }
  }
  const auto view = glm::mat4_cast(glm::conjugate(pose.orientation)) * glm::translate(glm::mat4(1), -pose.position);
  return {view, pose.fov, pose.orthoScale};
}

void PlayCameras::Present(const glm::mat4& pv, glm::vec2 origin, glm::vec2 size) {
  if (Active() && size.x > 0 && size.y > 0) mScreen = Screen{pv, origin, size};
  else mScreen.reset();
}
std::optional<glm::vec2> PlayCameras::WorldToScreen(glm::vec3 position) const {
  if (!mScreen || !IsFinite(position)) return {};
  const auto clip = mScreen->matrix * glm::vec4(position, 1);
  if (!std::isfinite(clip.w) || clip.w <= 1e-6f) return {};
  const auto ndc = glm::vec3(clip) / clip.w;
  if (!IsFinite(ndc) || ndc.z < 0 || ndc.z > 1) return {};
  return mScreen->origin + (glm::vec2(ndc) * 0.5f + 0.5f) * mScreen->size;
}
std::optional<ScriptScreenRay> PlayCameras::ScreenToWorldRay(glm::vec2 pixel) const {
  if (!mScreen || !IsFinite(glm::vec3(pixel, 0))) return {};
  const auto v = (pixel - mScreen->origin) / mScreen->size * 2.0f - 1.0f;
  const auto inverse = glm::inverse(mScreen->matrix);
  const auto a = inverse * glm::vec4(v, 0, 1), b = inverse * glm::vec4(v, 1, 1);
  if (!std::isfinite(a.w) || !std::isfinite(b.w) || std::abs(a.w) < 1e-7f || std::abs(b.w) < 1e-7f) return {};
  const auto start = glm::vec3(a) / a.w;
  const auto direction = glm::normalize(glm::vec3(b) / b.w - start);
  if (!IsFinite(start) || !IsFinite(direction)) return {};
  return ScriptScreenRay{start, direction};
}
