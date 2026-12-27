#include "AssimpInstance.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>
#include <glm/gtx/matrix_decompose.hpp>

#include "ModelSettings.h"
#include "../tools/Logger.h"
#include "../tools/SceneObjectIds.h"

namespace {
glm::vec3 restoreLegacyHeading(glm::vec3 rotation) {
  // Older PhysX saves could encode an upright turn as [180, y, 180].
  // Use the equivalent Euler angles whose Y component matches the model's heading.
  constexpr float tolerance = 0.001f;
  const float pitch = std::remainder(rotation.x + 180.0f, 360.0f);
  const float roll = std::remainder(rotation.z + 180.0f, 360.0f);
  if (std::abs(pitch) < tolerance && std::abs(roll) < tolerance) {
    return {pitch, std::remainder(180.0f - rotation.y, 360.0f), roll};
  }
  return rotation;
}
}

AssimpInstance::AssimpInstance(std::shared_ptr<AssimpModel> model, glm::vec3 position, glm::vec3 rotation, float modelScale) : mAssimpModel(model) {
  if (!model) {
    Logger::log(1, "%s error: invalid model given\n", __FUNCTION__);
    return;
  }
  mInstanceSettings.isModelFile = model->getModelFileName();
  mInstanceSettings.isWorldPosition = position;
  mInstanceSettings.isWorldRotation = restoreLegacyHeading(rotation);
  mInstanceSettings.isScale = modelScale;

  /* save model root matrix */
  mModelRootMatrix = mAssimpModel->getRootTranformationMatrix();

  updateModelRootMatrix();

  mBoundingBox = BoundingBox3D{
    glm::vec3(mInstanceSettings.isWorldPosition.x - 4.0f,
              mInstanceSettings.isWorldPosition.y - 4.0f,
              mInstanceSettings.isWorldPosition.z - 4.0f),
    { 8.0f, 8.0f, 8.0f }
  };
}

void AssimpInstance::updateModelRootMatrix() {
  mLocalScaleMatrix = glm::scale(glm::mat4(1.0f), glm::vec3(mInstanceSettings.isScale));

  if (mInstanceSettings.isSwapYZAxis) {
    glm::mat4 flipMatrix = glm::rotate(glm::mat4(1.0f), glm::radians(-90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    mLocalSwapAxisMatrix = glm::rotate(flipMatrix, glm::radians(-90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
  } else {
    mLocalSwapAxisMatrix = glm::mat4(1.0f);
  }

  mLocalRotationMatrix = glm::mat4_cast(glm::quat(glm::radians(mInstanceSettings.isWorldRotation)));

  mLocalTranslationMatrix = glm::translate(glm::mat4(1.0f), mInstanceSettings.isWorldPosition);

  mLocalTransformMatrix = mLocalTranslationMatrix * mLocalRotationMatrix * mLocalSwapAxisMatrix * mLocalScaleMatrix;
  mInstanceRootMatrix = mLocalTransformMatrix * mModelRootMatrix;
}

animationState AssimpInstance::getAnimState() {
  return mAnimState;
}

namespace {
// The GPU resamples imported channels onto the model's shared lookup range.
std::optional<double> clipSeconds(AssimpAnimClip& clip) {
  const double ticks = clip.getClipDuration(), rate = clip.getClipTicksPerSecond();
  const double seconds = ticks / (std::isfinite(rate) && rate > 0 ? rate : 25.0);
  return std::isfinite(seconds) && seconds >= 1e-6 && seconds <= 1e6 ? std::optional(seconds) : std::nullopt;
}
std::optional<unsigned> namedClip(AssimpModel& model, std::string_view name) {
  if (name.empty()) return {};
  const auto& clips = model.getAnimClips();
  for (unsigned i = 0; i < clips.size(); ++i) if (clips[i] && clips[i]->getClipName() == name) return i;
  return {};
}

void collectAnimationMarkers(const std::vector<GameplayAnimationMarker>& authored, AssimpAnimClip& clip,
    unsigned index, double period, double start, double end, bool loop, bool atStart, bool finished, bool mixer,
    std::vector<scripting::ScriptAnimationEvent>& events) {
  const auto duration = clipSeconds(clip);
  if (!duration) return;
  struct Marker { double crossing; const GameplayAnimationMarker* marker; };
  std::vector<Marker> crossed;
  for (std::size_t i = 0; i < std::min(authored.size(), MaxGameplayAnimationMarkers); ++i) {
    const auto& marker = authored[i];
    if ((mixer && !marker.includeMixer) || marker.clip != index || marker.name.size() > 96 || marker.name == "AnimationFinished" ||
        !scripting::IsValidName(marker.name) || !std::isfinite(marker.phase) || marker.phase < 0 || marker.phase > 1) continue;
    const double point = marker.phase * period;
    double crossing = point;
    if (point <= start && !(atStart && point == 0)) {
      if (!loop) continue;
      crossing += period;
    }
    if (crossing <= end) crossed.push_back({crossing, &marker}); // One delivery per marker, even after several loops.
  }
  if (crossed.empty() && !finished) return;
  std::stable_sort(crossed.begin(), crossed.end(), [](const auto& a, const auto& b) { return a.crossing < b.crossing; });
  const auto name = clip.getClipName();
  for (const auto& [unused, marker] : crossed)
    events.push_back({marker->name, name, index, marker->phase, static_cast<float>(marker->phase * *duration)});
  if (finished) events.push_back({"AnimationFinished", name, index, 1, static_cast<float>(*duration), true});
}
}

bool AssimpInstance::playScriptAnimation(unsigned clip, bool loop, float transition) {
  if (!mAssimpModel || clip >= mAssimpModel->getAnimClips().size() || mAssimpModel->getBoneList().empty()) return false;
  const auto& entry = mAssimpModel->getAnimClips()[clip];
  const auto duration = entry ? clipSeconds(*entry) : std::nullopt;
  if (!duration || !std::isfinite(transition) || transition < 0 || transition > 60 ||
      (transition > 0 && (!mScriptClip || mScriptClipFade))) return false;
  if (!mSavedScriptAnimation) mSavedScriptAnimation = AnimationValues{mInstanceSettings.isFirstAnimClipNr,
      mInstanceSettings.isSecondAnimClipNr, mInstanceSettings.isFirstClipAnimPlayTimePos,
      mInstanceSettings.isSecondClipAnimPlayTimePos, mInstanceSettings.isAnimBlendFactor};
  if (transition > 0) mScriptClipFade = ClipFade{mScriptClip->index,
      static_cast<float>(mScriptClip->seconds / mScriptClip->duration * mAssimpModel->getMaxClipDuration()), 0, transition};
  else mScriptClipFade.reset();
  mScriptClip = ExplicitClip{clip, 0, *duration, loop};
  mScriptAnimationPaused = false;
  publishScriptPose();
  return true;
}

bool AssimpInstance::playNamedScriptAnimation(std::string_view name, bool loop, float transition) {
  const auto clip = mAssimpModel ? namedClip(*mAssimpModel, name) : std::nullopt;
  return clip && playScriptAnimation(*clip, loop, transition);
}
std::optional<float> AssimpInstance::animationDuration(std::string_view name) const {
  const auto clip = mAssimpModel ? namedClip(*mAssimpModel, name) : std::nullopt;
  if (clip) if (const auto seconds = clipSeconds(*mAssimpModel->getAnimClips()[*clip])) return static_cast<float>(*seconds);
  return {};
}
std::optional<scripting::ScriptAnimationInfo> AssimpInstance::animationInfo() const {
  if (!mAssimpModel || mAssimpModel->getBoneList().empty()) return {};
  const auto index = mScriptClip ? mScriptClip->index : getAudioClip();
  const auto& clips = mAssimpModel->getAnimClips();
  if (index >= clips.size() || !clips[index]) return {};
  const auto duration = clipSeconds(*clips[index]);
  if (!duration) return {};
  const auto shared = mAssimpModel->getMaxClipDuration();
  const double seconds = mScriptClip ? mScriptClip->seconds : shared > 0 ?
      std::clamp(getAudioClipTime() / shared, 0.0f, 1.0f) * *duration : 0;
  return scripting::ScriptAnimationInfo{clips[index]->getClipName(), index, static_cast<float>(seconds),
      static_cast<float>(*duration), mScriptClip.has_value(), !mScriptAnimationPaused && mScriptAnimationSpeed > 0 &&
      (!mScriptClip || !mScriptClip->finished), mScriptClip ? mScriptClip->loop : true};
}

std::optional<scripting::ScriptBonePose> AssimpInstance::getScriptBonePose(std::string_view name) const {
  if (!mAssimpModel || name.empty()) return {};
  const auto& bones = mAssimpModel->getBoneList();
  const auto& parents = mAssimpModel->getBoneParentIndexList();
  const auto& clips = mAssimpModel->getAnimClips();
  if (bones.empty() || parents.size() != bones.size()) return {};
  const auto bone = std::ranges::find_if(bones, [&](const auto& entry) { return entry && entry->getBoneName() == name; });
  if (bone == bones.end()) return {};

  const auto first = mInstanceSettings.isFirstAnimClipNr, second = mInstanceSettings.isSecondAnimClipNr;
  const auto aTime = mInstanceSettings.isFirstClipAnimPlayTimePos, bTime = mInstanceSettings.isSecondClipAnimPlayTimePos;
  const float blend = mInstanceSettings.isAnimBlendFactor;
  if (first >= clips.size() || second >= clips.size() || !clips[first] || !clips[second] ||
      !std::isfinite(aTime) || !std::isfinite(bTime) || aTime < 0 || bTime < 0 ||
      !std::isfinite(blend) || blend < 0 || blend > 1) return {};

  glm::mat4 chain(1);
  auto index = static_cast<int32_t>(bone - bones.begin());
  for (std::size_t depth = 0; index != -1; ++depth) {
    if (index < 0 || static_cast<std::size_t>(index) >= bones.size() || depth >= bones.size()) return {};
    const auto* a = clips[first]->getBoneChannel(index);
    const auto* b = clips[second]->getBoneChannel(index);
    const auto lhs = a ? a->sampleLookup(aTime) : AssimpAnimChannel::Pose{};
    const auto rhs = b ? b->sampleLookup(bTime) : AssimpAnimChannel::Pose{};
    const auto rotation = glm::normalize(glm::slerp(lhs.rotation, rhs.rotation, blend));
    const auto local = glm::translate(glm::mat4(1), glm::mix(lhs.translation, rhs.translation, blend)) *
        glm::mat4_cast(rotation) * glm::scale(glm::mat4(1), glm::mix(lhs.scale, rhs.scale, blend));
    chain = local * chain;
    index = parents[index];
  }
  // Skinning appends inverse bind; attachments need the joint frame itself instead.
  const auto world = mInstanceRootMatrix * chain;
  for (int col = 0; col < 4; ++col)
    if (!scripting::IsFinite(glm::vec3(world[col])) || !std::isfinite(world[col].w)) return {};
  scripting::ScriptBonePose result{world, {}};
  glm::vec3 scale, translation, skew;
  glm::vec4 perspective;
  glm::quat orientation;
  if (glm::decompose(world, scale, orientation, translation, skew, perspective)) {
    const auto rotation = glm::normalize(orientation);
    if (scripting::IsFinite({rotation.x, rotation.y, rotation.z}) && std::isfinite(rotation.w)) result.rotation = rotation;
  }
  return result;
}

bool AssimpInstance::seekScriptAnimation(float seconds) {
  if (!mScriptClip || !std::isfinite(seconds) || seconds < 0 || seconds > static_cast<float>(mScriptClip->duration)) return false;
  auto& clip = *mScriptClip;
  clip.seconds = seconds == static_cast<float>(clip.duration) ? (clip.loop ? 0 : clip.duration) : seconds;
  clip.atStart = false;
  clip.finished = !clip.loop && clip.seconds == clip.duration;
  publishScriptPose();
  return true;
}

void AssimpInstance::publishScriptPose() {
  const auto& clip = *mScriptClip;
  const auto targetFrame = static_cast<float>(clip.seconds / clip.duration * mAssimpModel->getMaxClipDuration());
  mInstanceSettings.isSecondAnimClipNr = clip.index;
  mInstanceSettings.isSecondClipAnimPlayTimePos = targetFrame;
  mInstanceSettings.isFirstAnimClipNr = mScriptClipFade ? mScriptClipFade->source : clip.index;
  mInstanceSettings.isFirstClipAnimPlayTimePos = mScriptClipFade ? mScriptClipFade->sourceFrame : targetFrame;
  mInstanceSettings.isAnimBlendFactor = mScriptClipFade ? mScriptClipFade->elapsed / mScriptClipFade->duration : 0;
}

void AssimpInstance::advanceScriptClip(double step, std::vector<scripting::ScriptAnimationEvent>* events) {
  auto& clip = *mScriptClip;
  if (!(step > 0) || !std::isfinite(step)) return;
  if (mScriptClipFade) {
    mScriptClipFade->elapsed = std::min<double>(mScriptClipFade->duration, mScriptClipFade->elapsed + step);
    if (mScriptClipFade->elapsed >= mScriptClipFade->duration) mScriptClipFade.reset();
  }
  if (!clip.finished) {
    const double end = clip.loop ? clip.seconds + step : std::min(clip.seconds + step, clip.duration);
    const bool finished = !clip.loop && end == clip.duration;
    if (events) collectAnimationMarkers(mInstanceSettings.isGameplayAnimationMarkers,
        *mAssimpModel->getAnimClips()[clip.index], clip.index, clip.duration, clip.seconds, end,
        clip.loop, clip.atStart, finished, false, *events);
    clip.atStart = false;
    clip.seconds = clip.loop ? std::fmod(end, clip.duration) : end;
    clip.finished = finished;
  }
  publishScriptPose();
}

scripting::ScriptAnimationState AssimpInstance::getScriptAnimationState() const {
  if (mScriptClip) return {mScriptClip->index, static_cast<float>(mScriptClip->seconds * 1000), mScriptAnimationSpeed,
      mScriptAnimationPaused || mScriptClip->finished};
  return {getAudioClip(), getAudioClipTime(), mScriptAnimationSpeed, mScriptAnimationPaused};
}

void AssimpInstance::resetScriptAnimation() {
  if (mSavedScriptAnimation) {
    const auto saved = *mSavedScriptAnimation;
    mInstanceSettings.isFirstAnimClipNr = saved.a; mInstanceSettings.isSecondAnimClipNr = saved.b;
    mInstanceSettings.isFirstClipAnimPlayTimePos = saved.ta; mInstanceSettings.isSecondClipAnimPlayTimePos = saved.tb;
    mInstanceSettings.isAnimBlendFactor = saved.blend;
    mSavedScriptAnimation.reset();
  }
  mScriptClip.reset(); mScriptClipFade.reset(); mScriptAnimationSpeed = 1; mScriptAnimationPaused = false;
}

void AssimpInstance::updateAnimation(float deltaTime, std::vector<scripting::ScriptAnimationEvent>* events) {
  if (!mAssimpModel || mScriptAnimationPaused || !std::isfinite(deltaTime) || deltaTime <= 0) return;
  if (mScriptClip) {
    advanceScriptClip(static_cast<double>(deltaTime) * mScriptAnimationSpeed, events);
    return;
  }
  deltaTime *= mScriptAnimationSpeed;
  if (!(deltaTime > 0) || !std::isfinite(deltaTime)) return;

  const auto state = mAnimState;
  const auto dominant = getAudioClip();
  const auto firstTime = mInstanceSettings.isFirstClipAnimPlayTimePos;
  const auto dominantTime = getAudioClipTime();
  const auto period = mAssimpModel->getMaxClipDuration();
  const auto step = deltaTime * mInstanceSettings.isAnimSpeedFactor * 1000.0f;
  const auto end = firstTime + step;
  if (!(period > 0) || !std::isfinite(period) || !std::isfinite(end)) return;

  mAnimRestarted = end >= period;
  const auto wrapped = std::fmod(end, period);
  mInstanceSettings.isFirstClipAnimPlayTimePos = wrapped;
  updateAnimStateMachine(deltaTime);

  // During transitions the channels can freeze or reset. Never infer crossings across such a jump.
  if (!events || mInstanceSettings.isGameplayAnimationMarkers.empty() || state != mAnimState ||
      (state != animationState::playIdleWalkRun && state != animationState::playActionAnim) ||
      dominant != getAudioClip() || dominantTime != firstTime || getAudioClipTime() != wrapped ||
      firstTime < 0 || firstTime >= period || !(end > firstTime)) return;
  const auto& clips = mAssimpModel->getAnimClips();
  if (dominant >= clips.size() || !clips[dominant]) return;
  collectAnimationMarkers(mInstanceSettings.isGameplayAnimationMarkers, *clips[dominant], dominant,
      period, firstTime, end, true, false, false, true, *events);
}

void AssimpInstance::updateAnimStateMachine(float deltaTime) {
  ModelSettings modSettings = mAssimpModel->getModelSettings();

  moveState currentState = mInstanceSettings.isMoveState;
  moveState nextState = mNextMoveState;
  const auto stateChange = std::find_if(modSettings.msAllowedStateOrder.begin(), modSettings.msAllowedStateOrder.end(), [currentState, nextState](const auto& statePair) {
    return statePair.first == currentState && statePair.second == nextState;
  });

  switch (mAnimState) {
    case animationState::playIdleWalkRun:
      /* play idle/walk/run animation according to instance speed */
      /* move to next state if an action clip was requested */
      playIdleWalkRunAnimation();
      mInstanceSettings.isSecondClipAnimPlayTimePos = mInstanceSettings.isFirstClipAnimPlayTimePos;

      if (stateChange != modSettings.msAllowedStateOrder.end()) {
        /* save next state */
        mActionMoveState = mNextMoveState;
        Logger::log(2, "%s: going to state %i\n", __FUNCTION__, mActionMoveState);

        IdleWalkRunBlending blend;
        if (modSettings.msIWRBlendings.count(mInstanceSettings.isMoveDirection) > 0 ) {
          blend = modSettings.msIWRBlendings[mInstanceSettings.isMoveDirection];
        } else if (modSettings.msIWRBlendings.count(mPrevMoveDirection) > 0 ) {
          blend = modSettings.msIWRBlendings[mPrevMoveDirection];
        } else if (modSettings.msIWRBlendings.count(moveDirection::any) > 0) {
          blend = modSettings.msIWRBlendings[moveDirection::any];
        } else if (modSettings.msIWRBlendings.count(moveDirection::none) > 0) {
          blend = modSettings.msIWRBlendings[moveDirection::none];
        } else {
          /* no animation configured, jump to next state... */
          mAnimState = animationState::transitionFromIdleWalkRun;
          break;
        }

        float instanceSpeed = glm::length(mInstanceSettings.isSpeed);
        if (instanceSpeed <= MIN_STOP_SPEED) {
          mInstanceSettings.isFirstAnimClipNr = blend.iwrbIdleClipNr;
          mInstanceSettings.isSecondAnimClipNr = blend.iwrbIdleClipNr;
          mInstanceSettings.isAnimSpeedFactor = blend.iwrbIdleClipSpeed;
        } else if (instanceSpeed <= 1.0f) {
          mInstanceSettings.isFirstAnimClipNr = blend.iwrbWalkClipNr;
          mInstanceSettings.isSecondAnimClipNr = blend.iwrbWalkClipNr;
          mInstanceSettings.isAnimSpeedFactor = blend.iwrbWalkClipSpeed;
        } else {
          mInstanceSettings.isFirstAnimClipNr = blend.iwrbRunClipNr;
          mInstanceSettings.isSecondAnimClipNr = blend.iwrbRunClipNr;
          mInstanceSettings.isAnimSpeedFactor = blend.iwrbRunClipSpeed;
        }

        mInstanceSettings.isAnimBlendFactor = 0.0f;
        mInstanceSettings.isSecondClipAnimPlayTimePos = 0.0f;
        mAnimState = animationState::transitionFromIdleWalkRun;

        /* stop instance if the state is set to idle */
        if (stateChange->first == moveState::idle) {
          mInstanceSettings.isAccel = glm::vec3(0.0f);
          mInstanceSettings.isSpeed = glm::vec3(0.0f);
        }
      }
      break;
    case animationState::transitionFromIdleWalkRun:
      /* finish current idle/walk/run clip to be back in initial pose
       * this step was added to have a smooth transition
       * and not blend in the middle of an animation */
      /* skips at clip end to 'transitionToAction' */
      blendIdleWalkRunAnimation(deltaTime);
      break;
    case animationState::transitionToAction:
      /* blend between idle/walk/run and desired action */
      /* skips at clip end to 'playActionAnim' */
      blendActionAnimation(deltaTime);
      break;
    case animationState::playActionAnim:
      /* play and possibly repeat the desired action animation */
      playActionAnimation();
      /* skip only to next state when action animation clip was finished */
      if (mNextMoveState != mActionMoveState && mAnimRestarted) {
        mInstanceSettings.isAnimBlendFactor = 1.0f;
        mAnimState = animationState::transitionToIdleWalkRun;
      }
      break;
    case animationState::transitionToIdleWalkRun:
      /* blend between action and idle/walk/run by doing a backwards blend
       *from action to idle/walk/run clip */
      /* skips at clip end to 'playIdleWalkRun' */
      blendActionAnimation(deltaTime, true);
      break;
  }
}

void AssimpInstance::updateInstanceState(moveState state, moveDirection dir) {
  mInstanceSettings.isMoveKeyPressed = false;

  if (state == moveState::walk || state == moveState::run) {
    if ((dir & moveDirection::forward) == moveDirection::forward) {
      mInstanceSettings.isMoveKeyPressed = true;
      mInstanceSettings.isAccel.x = 5.0f;
    }
    if ((dir & moveDirection::back) == moveDirection::back) {
      mInstanceSettings.isMoveKeyPressed = true;
      mInstanceSettings.isAccel.x = -5.0f;
    }

    if ((dir & moveDirection::left) == moveDirection::left) {
      mInstanceSettings.isMoveKeyPressed = true;
      mInstanceSettings.isAccel.z = 5.0f;
    }
    if ((dir & moveDirection::right) == moveDirection::right) {
      mInstanceSettings.isMoveKeyPressed = true;
      mInstanceSettings.isAccel.z = -5.0f;
    }
  }

  if (mInstanceSettings.isMoveDirection != dir) {
    mPrevMoveDirection = mInstanceSettings.isMoveDirection;
    mInstanceSettings.isMoveDirection = dir;
  }

  if (mInstanceSettings.isMoveState != state) {
    mInstanceSettings.isMoveState = state;
  }
}

void AssimpInstance::setForwardSpeed(float speed) {
  mMaxInstanceSpeed = speed;
}

void AssimpInstance::stopInstance() {
  updateInstanceState(moveState::idle, moveDirection::none);
  setNextInstanceState(moveState::idle);
}

void AssimpInstance::updateInstanceSpeed(float deltaTime) {
  float currentSpeed = glm::length(mInstanceSettings.isSpeed);

  /* limit to max speed */
  float maxSpeed = mMaxInstanceSpeed;

  if (!mInstanceSettings.isMoveKeyPressed) {
    /* decelerate */
    if (currentSpeed > 0.0f) {
      if (mInstanceSettings.isSpeed.x > 0.0f) {
        mInstanceSettings.isAccel.x = -2.5f;
      }
      if (mInstanceSettings.isSpeed.x < 0.0f) {
        mInstanceSettings.isAccel.x = 2.5f;
      }
      if (mInstanceSettings.isSpeed.z > 0.0f) {
        mInstanceSettings.isAccel.z = -2.5f;
      }
      if (mInstanceSettings.isSpeed.z < 0.0f) {
        mInstanceSettings.isAccel.z = 2.5f;
      }
    }

    /* below minimal speed => halt */
    if (currentSpeed < MIN_STOP_SPEED) {
      currentSpeed = 0.0f;
      mInstanceSettings.isAccel = glm::vec3(0.0f);
      mInstanceSettings.isSpeed = glm::vec3(0.0f);
      /* do not force idle state in every update */
      // mInstanceSettings.isMoveState = moveState::idle;
      mInstanceSettings.isMoveDirection = moveDirection::none;
      mPrevMoveDirection = moveDirection::none;
    }
  }

  /* check for max accel */
  float currentAccel = glm::length(mInstanceSettings.isAccel);
  if (currentAccel > MAX_ACCEL) {
    mInstanceSettings.isAccel = glm::normalize(mInstanceSettings.isAccel);
    mInstanceSettings.isAccel *= MAX_ACCEL;
  }

  mInstanceSettings.isSpeed += mInstanceSettings.isAccel * deltaTime;

  /* recalulcate speed */
  currentSpeed = glm::length(mInstanceSettings.isSpeed);

  /* run -> double max speed  */
  if (mInstanceSettings.isMoveState == moveState::run) {
    maxSpeed = mMaxInstanceSpeed * 2.0f;
  }

  if (currentSpeed > maxSpeed) {
    if (mInstanceSettings.isMoveState != moveState::run) {
      /* we may come from run state, lower speed gradually */
      maxSpeed -= glm::length(mInstanceSettings.isAccel) * deltaTime;
      if (maxSpeed <= MAX_ABS_SPEED) {
        maxSpeed = MAX_ABS_SPEED;
      }
    }

    /* create unit vector */
    mInstanceSettings.isSpeed = glm::normalize(mInstanceSettings.isSpeed);
    /* and stretch again to max length */
    mInstanceSettings.isSpeed *= maxSpeed;
  }
}

void AssimpInstance::updateInstancePosition(float deltaTime) {
    applyInstanceMovementDelta(getRequestedMovementDelta(deltaTime));
}

void AssimpInstance::rotateInstance(float angle) {
  mInstanceSettings.isWorldRotation.y -= angle;
  if (mInstanceSettings.isWorldRotation.y < -180.0f) {
     mInstanceSettings.isWorldRotation.y += 360.0f;
  }
  if (mInstanceSettings.isWorldRotation.y >= 180.0f) {
    mInstanceSettings.isWorldRotation.y -= 360.0f;
  }
  updateModelRootMatrix();
}

void AssimpInstance::rotateInstance(glm::vec3 angles) {
  /* keep all angles between -180 and 180 degree */
  if (angles.x < -180.0f) {
   angles.x += 360.0f;
  }
  if (angles.x >= 180.0f) {
    angles.x -= 360.0f;
  }

  if (angles.y < -180.0f) {
   angles.y += 360.0f;
  }
  if (angles.y >= 180.0f) {
    angles.y -= 360.0f;
  }

  if (angles.z < -180.0f) {
   angles.z += 360.0f;
  }
  if (angles.z >= 180.0f) {
    angles.z -= 360.0f;
  }

  mInstanceSettings.isWorldRotation = angles;
  updateModelRootMatrix();
}

void AssimpInstance::rotateTo(glm::vec3 targetPos, float deltaTime) {
  /* only rotate when walk or run */
  if (mInstanceSettings.isMoveState != moveState::walk && mInstanceSettings.isMoveState != moveState::run) {
    return;
  }

  const glm::vec3 toTarget = targetPos - mInstanceSettings.isWorldPosition;
  if (toTarget.x == 0.0f && toTarget.z == 0.0f) {
    return;
  }

  // A quaternion's Euler Y component is not a signed heading difference.
  const float targetYaw = glm::degrees(std::atan2(toTarget.x, toTarget.z));
  const float yawDelta = std::remainder(targetYaw - mInstanceSettings.isWorldRotation.y, 360.0f);
  Logger::log(2, "%s: angle to target is %f degree\n", __FUNCTION__, std::abs(yawDelta));

  /* do not rotate exactly to target, keep some deadzone */
  if (std::abs(yawDelta) > 6.0f) {
    rotateInstance(-yawDelta * std::clamp(deltaTime * 2.0f, 0.0f, 1.0f));
  }
}

void AssimpInstance::blendActionAnimation(float deltaTime, bool backwards) {
  ModelSettings modSettings = mAssimpModel->getModelSettings();
  IdleWalkRunBlending blend;
  if (modSettings.msIWRBlendings.count(mInstanceSettings.isMoveDirection) > 0 ) {
    blend = modSettings.msIWRBlendings[mInstanceSettings.isMoveDirection];
  } else if (modSettings.msIWRBlendings.count(mPrevMoveDirection) > 0 ) {
    blend = modSettings.msIWRBlendings[mPrevMoveDirection];
  } else if (modSettings.msIWRBlendings.count(moveDirection::any) > 0) {
    blend = modSettings.msIWRBlendings[moveDirection::any];
  } else if (modSettings.msIWRBlendings.count(moveDirection::none) > 0) {
    blend = modSettings.msIWRBlendings[moveDirection::none];
  } else {
    /* no animation configured, jump to next state... */
    if (backwards) {
      mAnimState = animationState::playIdleWalkRun;
    } else {
      mAnimState = animationState::playActionAnim;
    }
    return;
  }

  float blendSpeedFactor = deltaTime;
  float instanceSpeed = glm::length(mInstanceSettings.isSpeed);
  if (instanceSpeed <= MIN_STOP_SPEED) {
    mInstanceSettings.isFirstAnimClipNr = blend.iwrbIdleClipNr;
    blendSpeedFactor *= 15;
  } else if (instanceSpeed <= 1.0f) {
    mInstanceSettings.isFirstAnimClipNr = blend.iwrbWalkClipNr;
    blendSpeedFactor *= 20;
  } else {
    mInstanceSettings.isFirstAnimClipNr = blend.iwrbRunClipNr;
    blendSpeedFactor *= 25;
  }

  mInstanceSettings.isSecondAnimClipNr = modSettings.msActionClipMappings[mActionMoveState].aaClipNr;
  float animSpeed = modSettings.msActionClipMappings[mActionMoveState].aaClipSpeed;

  if (backwards) {
    mInstanceSettings.isAnimBlendFactor -= blendSpeedFactor;

    if (mInstanceSettings.isAnimBlendFactor <= 0.0f) {
      mAnimState = animationState::playIdleWalkRun;
      mNextMoveState = moveState::idle;
    }
  } else {
    mInstanceSettings.isAnimBlendFactor += blendSpeedFactor;

    if (mInstanceSettings.isAnimBlendFactor >= 1.0f) {
      mInstanceSettings.isFirstAnimClipNr = modSettings.msActionClipMappings[mActionMoveState].aaClipNr;
      mInstanceSettings.isAnimBlendFactor = 0.0f;
      mAnimState = animationState::playActionAnim;
    }
  }

  mInstanceSettings.isAnimSpeedFactor = glm::mix(blend.iwrbRunClipSpeed, animSpeed, mInstanceSettings.isAnimBlendFactor);
}

void AssimpInstance::playActionAnimation() {
  ModelSettings modSettings = mAssimpModel->getModelSettings();
  if (modSettings.msActionClipMappings.count(mActionMoveState) == 0) {
    return;
  }

  mInstanceSettings.isFirstAnimClipNr = modSettings.msActionClipMappings[mActionMoveState].aaClipNr;
  mInstanceSettings.isAnimSpeedFactor = modSettings.msActionClipMappings[mActionMoveState].aaClipSpeed;
  mInstanceSettings.isMoveState = mActionMoveState;
}

void AssimpInstance::blendIdleWalkRunAnimation(float deltaTime) {
  mInstanceSettings.isAnimBlendFactor += deltaTime * 5.0f;

  if (mInstanceSettings.isAnimBlendFactor >= 1.0f) {
    mInstanceSettings.isFirstClipAnimPlayTimePos = 0.0f;
    mInstanceSettings.isAnimBlendFactor = 0.0f;
    mAnimState = animationState::transitionToAction;
  }
}

void AssimpInstance::playIdleWalkRunAnimation() {
  ModelSettings modSettings = mAssimpModel->getModelSettings();
  IdleWalkRunBlending blend;

  /* do not play any animation in preview mode, use values from UI */
  if (modSettings.msPreviewMode) {
    return;
  }

  if (modSettings.msIWRBlendings.count(mInstanceSettings.isMoveDirection) > 0 ) {
    blend = modSettings.msIWRBlendings[mInstanceSettings.isMoveDirection];
  } else if (modSettings.msIWRBlendings.count(mPrevMoveDirection) > 0 ) {
    blend = modSettings.msIWRBlendings[mPrevMoveDirection];
  } else if (modSettings.msIWRBlendings.count(moveDirection::any) > 0) {
    blend = modSettings.msIWRBlendings[moveDirection::any];
  } else if (modSettings.msIWRBlendings.count(moveDirection::none) > 0) {
    blend = modSettings.msIWRBlendings[moveDirection::none];
  } else {
    /* no animation configured... */
    return;
  }

  float instanceSpeed = glm::length(mInstanceSettings.isSpeed);
  if (instanceSpeed <= 1.0f) {
    mInstanceSettings.isFirstAnimClipNr = blend.iwrbIdleClipNr;
    mInstanceSettings.isSecondAnimClipNr = blend.iwrbWalkClipNr;
    mInstanceSettings.isAnimSpeedFactor = glm::mix(blend.iwrbIdleClipSpeed, blend.iwrbWalkClipSpeed, instanceSpeed);
    mInstanceSettings.isAnimBlendFactor = instanceSpeed;
  } else {
    mInstanceSettings.isFirstAnimClipNr = blend.iwrbWalkClipNr;
    mInstanceSettings.isSecondAnimClipNr = blend.iwrbRunClipNr;
    mInstanceSettings.isAnimSpeedFactor = glm::mix(blend.iwrbWalkClipSpeed, blend.iwrbRunClipSpeed, instanceSpeed - 1.0f);
    mInstanceSettings.isAnimBlendFactor = 1.0f;
  }
}

void AssimpInstance::setNextInstanceState(moveState state) {
  mNextMoveState = state;
}

std::shared_ptr<AssimpModel> AssimpInstance::getModel() {
  return mAssimpModel;
}

glm::vec3 AssimpInstance::getWorldPosition() {
  return mInstanceSettings.isWorldPosition;
}

glm::mat4 AssimpInstance::getWorldTransformMatrix() {
  return mInstanceRootMatrix;
}

void AssimpInstance::setWorldPosition(glm::vec3 position) {
  mInstanceSettings.isWorldPosition = position;
  updateModelRootMatrix();
}

void AssimpInstance::setRotation(glm::vec3 rotation) {
  mInstanceSettings.isWorldRotation = rotation;
  updateModelRootMatrix();
}

void AssimpInstance::setScale(float scale) {
  mInstanceSettings.isScale = scale;
  updateModelRootMatrix();
}

void AssimpInstance::setHierarchyWorldPose(const scripting::ScriptObjectTransform& pose) noexcept {
  mInstanceSettings.isWorldPosition = pose.position;
  mInstanceSettings.isWorldRotation = pose.rotation;
  mInstanceSettings.isScale = pose.scale;
  updateModelRootMatrix();
}

void AssimpInstance::setSwapYZAxis(bool value) {
  mInstanceSettings.isSwapYZAxis = value;
  updateModelRootMatrix();
}

glm::vec3 AssimpInstance::getRotation() {
  return mInstanceSettings.isWorldRotation;
}

glm::vec3 AssimpInstance::get2DRotationVector() {
  /* get a vector in X-Z plane with the Y rotation */
  float sinRot = std::sin(glm::radians(mInstanceSettings.isWorldRotation.y));
  float cosRot = std::cos(glm::radians(mInstanceSettings.isWorldRotation.y));
  return glm::normalize(glm::vec3(sinRot, 0.0f, cosRot));
}

float AssimpInstance::getScale() {
  return mInstanceSettings.isScale;
}

bool AssimpInstance::getSwapYZAxis() {
  return mInstanceSettings.isSwapYZAxis;
}

bool AssimpInstance::supportsAuthoredParenting() const {
  const auto& s = mInstanceSettings;
  return mAssimpModel && mAssimpModel->getPhysXSettings().simulationBodyType() != PhysicsBodyType::dynamicBody &&
      scripting::IsFinite(s.isWorldPosition) && scripting::IsFinite(s.isWorldRotation) && std::isfinite(s.isScale) && s.isScale > 0;
}

bool AssimpInstance::initializeSceneObjectId(std::string_view key) {
  if (!mSceneObjectId.empty()) return false;
  mSceneObjectId = scene_object_ids::Canonical(key);
  return !mSceneObjectId.empty();
}

void AssimpInstance::setInstanceSettings(InstanceSettings settings) {
  // Incoming settings may have originated from a different instance (clone or prefab).
  settings.isSceneObjectId.clear();
  mInstanceSettings = std::move(settings);
  mInstanceSettings.isWorldRotation = restoreLegacyHeading(settings.isWorldRotation);
  updateModelRootMatrix();
}

InstanceSettings AssimpInstance::getInstanceSettings() {
  auto settings = mInstanceSettings;
  settings.isSceneObjectId = mSceneObjectId;
  return settings;
}

int AssimpInstance::getInstanceIndexPosition() {
  return mInstanceSettings.isInstanceIndexPosition;
}

int AssimpInstance::getInstancePerModelIndexPosition() {
  return mInstanceSettings.isInstancePerModelIndexPosition;
}

BoundingBox3D AssimpInstance::getBoundingBox() {
  return mBoundingBox;
}

void AssimpInstance::setBoundingBox(BoundingBox3D box) {
  mBoundingBox = box;
}

void AssimpInstance::setFaceAnim(faceAnimation faceAnim) {
  /* skip if model has no morph anims */
  if (!mAssimpModel->hasAnimMeshes()) {
    return;
  }

  if (faceAnim == faceAnimation::none) {
    /* reset weigth only when disabling animation */
    mInstanceSettings.isFaceAnimWeight = 0.0f;
  }
  mInstanceSettings.isFaceAnimType = faceAnim;
}

glm::vec3 AssimpInstance::getRequestedMovementDelta(float deltaTime) const {
    if (mInstanceSettings.isNoMovement) {
        return glm::vec3(0.0f);
    }

    const ModelSettings modSettings = mAssimpModel->getModelSettings();

    const float sinRot =
        std::sin(glm::radians(mInstanceSettings.isWorldRotation.y)) *
        modSettings.msForwardSpeedFactor;
    const float cosRot =
        std::cos(glm::radians(mInstanceSettings.isWorldRotation.y)) *
        modSettings.msForwardSpeedFactor;

    const float xSpeed =
        mInstanceSettings.isSpeed.x * sinRot +
        mInstanceSettings.isSpeed.z * cosRot;
    const float zSpeed =
        mInstanceSettings.isSpeed.x * cosRot -
        mInstanceSettings.isSpeed.z * sinRot;

    const float scale = mInstanceSettings.isScale;

    return glm::vec3(
        xSpeed * scale * deltaTime,
        0.0f,
        zSpeed * scale * deltaTime);
}

void AssimpInstance::applyInstanceMovementDelta(const glm::vec3& delta) {
    if (!mInstanceSettings.isNoMovement) {
        mInstanceSettings.isWorldPosition += delta;
    }

    updateModelRootMatrix();
}

void AssimpInstance::setFaceAnimWeight(float weight) {
  if (mInstanceSettings.isFaceAnimType == faceAnimation::none) {
    return;
  }
  mInstanceSettings.isFaceAnimWeight = std::clamp(weight, 0.0f, 1.0f);
}

void AssimpInstance::setHeadAnim(glm::vec2 leftRightUpDownValues) {
  mInstanceSettings.isHeadLeftRightMove = leftRightUpDownValues.x;
  mInstanceSettings.isHeadUpDownMove = leftRightUpDownValues.y;
}

void AssimpInstance::setInstanceOnGround(bool value) {
  mInstanceSettings.isInstanceOnGround = value;
}

void AssimpInstance::setCurrentGroundTriangleIndex(int index) {
  mInstanceSettings.isCurrentGroundTriangleIndex = index;
}

void AssimpInstance::setNeighborGroundTriangleIndices(std::vector<int> indices) {
  mInstanceSettings.isNeighborGroundTriangles = indices;
}

int AssimpInstance::getCurrentGroundTriangleIndex() {
  return mInstanceSettings.isCurrentGroundTriangleIndex;
}

void AssimpInstance::setNavigationEnabled(bool value) {
  mInstanceSettings.isNavigationEnabled = value;
}

bool AssimpInstance::isNavigationEnabled() {
  return mInstanceSettings.isNavigationEnabled;
}

void AssimpInstance::setPathStartTriIndex(int index) {
  mInstanceSettings.isPathStartTriangleIndex = index;
}

void AssimpInstance::setPathTargetTriIndex(int index) {
  mInstanceSettings.isPathTargetTriangleIndex = index;
}

int AssimpInstance::getPathTargetTriIndex() {
  return mInstanceSettings.isPathTargetTriangleIndex;
}

void AssimpInstance::setPathTargetInstanceId(int index) {
  mInstanceSettings.isPathTargetInstance = index;
}

void AssimpInstance::setPathToTarget(std::vector<int> indices) {
  mInstanceSettings.isPathToTarget = indices;
}

std::vector<int> AssimpInstance::getPathToTarget() {
  return mInstanceSettings.isPathToTarget;
}
