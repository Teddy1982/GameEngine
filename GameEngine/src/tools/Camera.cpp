#include <algorithm>
#include <cmath>

#include "Camera.h"
#include "../model/InstanceSettings.h"
#include "Logger.h"

std::string Camera::getName() {
  return mCamSettings.csCamName;
}

void Camera::setName(std::string name) {
  mCamSettings.csCamName = name;
}

void Camera::updateCamera(VkRenderData& renderData, float deltaTime) {
  if (deltaTime == 0.0f) {
    return;
  }

  /* no camera movement on stationary cam */
  if (mCamSettings.csCamType == cameraType::stationary) {
    return;
  }

  const auto followTarget = getActiveFollowTarget();
  /* default handling is free camera if nothing has been locked  */
  if (mCamSettings.csCamType == cameraType::thirdPerson_editMode || !followTarget) {
    refreshViewDirection();
    updateCameraPosition(renderData, deltaTime);
    return;
  }

  /* follow the locked object depending on the camera type */
  switch (mCamSettings.csCamType) {
    case cameraType::firstPerson:
      {
        mCamSettings.csWorldPosition = mFirstPersonBoneMatrix[3];

        if (mCamSettings.csFirstPersonLockView) {
          const glm::vec3 direction = glm::mat3(mFirstPersonBoneMatrix) * mSideVector;
          const float horizontal = glm::length(glm::vec2(direction.x, direction.z));
          if (horizontal > 1e-5f || std::abs(direction.y) > 1e-5f) {
            mCamSettings.csViewElevation = std::clamp(glm::degrees(std::atan2(direction.y, horizontal)), -89.0f, 89.0f);
            if (horizontal > 1e-5f) {
              mCamSettings.csViewAzimuth = glm::degrees(std::atan2(direction.x, -direction.z));
              if (mCamSettings.csViewAzimuth < 0) mCamSettings.csViewAzimuth += 360.0f;
            }
          }
        }

        refreshViewDirection();
      }
      break;
    case cameraType::thirdPerson:
    {
        const InstanceSettings settings = followTarget->getInstanceSettings();

        // Blickziel folgt der Position der Person.
        const glm::vec3 target =
            settings.isWorldPosition +
            (mCamSettings.csUseRuntimeCameraOffsets ? mCamSettings.csRuntimeThirdPersonOffset :
                glm::vec3(0.0f, mCamSettings.csThirdPersonHeightOffset, 0.0f));

        const float yaw = glm::radians(mCamSettings.csViewAzimuth);
        const float pitch = glm::radians(mCamSettings.csViewElevation);
        const float distance = mCamSettings.csThirdPersonDistance;

        // Dieselbe Richtungskonvention wie updateCameraView().
        mViewDirection = glm::normalize(glm::vec3(
            std::sin(yaw) * std::cos(pitch),
            std::sin(pitch),
            -std::cos(yaw) * std::cos(pitch)
        ));

        // Orbitposition relativ zum Zielpunkt.
        mCamSettings.csWorldPosition = target - mViewDirection * distance;

        // Richtungen aus mViewDirection aktualisieren.
        mRightDirection = glm::normalize(glm::cross(mViewDirection, mWorldUpVector));
        mUpDirection = glm::normalize(glm::cross(mRightDirection, mViewDirection));
    }
      break;
    case cameraType::stationaryFollowing:
      {
        const glm::vec3 viewDirection = followTarget->getWorldPosition() - mCamSettings.csWorldPosition +
            (mCamSettings.csUseRuntimeCameraOffsets ? mCamSettings.csRuntimeStationaryOffset :
                glm::vec3(0.0f, mCamSettings.csFollowCamHeightOffset, 0.0f));

        const float horizontal = glm::length(glm::vec2(viewDirection.x, viewDirection.z));
        if (horizontal > 1e-5f || std::abs(viewDirection.y) > 1e-5f) {
          mCamSettings.csViewElevation = std::clamp(glm::degrees(std::atan2(viewDirection.y, horizontal)), -89.0f, 89.0f);
          if (horizontal > 1e-5f) {
            mCamSettings.csViewAzimuth = glm::degrees(std::atan2(viewDirection.x, -viewDirection.z));
            if (mCamSettings.csViewAzimuth < 0) mCamSettings.csViewAzimuth += 360.0f;
          }
        }

        refreshViewDirection();
      }
      break;
    default:
      Logger::log(1, "%s error: unknown camera type\n", __FUNCTION__);
      break;
  }
}

void Camera::refreshViewDirection() {
  float azimRad = glm::radians(mCamSettings.csViewAzimuth);
  float elevRad = glm::radians(mCamSettings.csViewElevation);

  float sinAzim = std::sin(azimRad);
  float cosAzim = std::cos(azimRad);
  float sinElev = std::sin(elevRad);
  float cosElev = std::cos(elevRad);

  /* update view direction */
  mViewDirection = glm::normalize(glm::vec3(
     sinAzim * cosElev, sinElev, -cosAzim * cosElev));

  /* calculate right and up direction */
  mRightDirection = glm::normalize(glm::cross(mViewDirection, mWorldUpVector));
  mUpDirection = glm::normalize(glm::cross(mRightDirection, mViewDirection));
}

void Camera::updateCameraPosition(VkRenderData& renderData, const float deltaTime) {
  /* update camera position depending on desired movement */
  mCamSettings.csWorldPosition +=
    renderData.rdMoveForward * deltaTime * mViewDirection +
      renderData.rdMoveRight * deltaTime * mRightDirection +
      renderData.rdMoveUp * deltaTime * mUpDirection;
}


void Camera::moveCameraTo(glm::vec3 position) {
  mCamSettings.csWorldPosition = position;
  /* hard-code values for now, reversing from lookAt() matrix is too much work */
  mCamSettings.csViewAzimuth = 310.0f;
  mCamSettings.csViewElevation = -15.0f;
}

glm::vec3 Camera::getWorldPosition() {
  return mCamSettings.csWorldPosition;
}

void Camera::setWorldPosition(glm::vec3 position) {
  mCamSettings.csWorldPosition = position;
}

float Camera::getAzimuth() {
  return mCamSettings.csViewAzimuth;
}

void Camera::setAzimuth(float azimuth) {
  mCamSettings.csViewAzimuth = azimuth;
}

float Camera::getElevation() {
  return mCamSettings.csViewElevation;
}

void Camera::setElevation(float elevation) {
  mCamSettings.csViewElevation = elevation;
}

float Camera::getFOV() {
  return mCamSettings.csFieldOfView;
}

void Camera::setFOV(float fieldOfView) {
  mCamSettings.csFieldOfView = fieldOfView;
}

float Camera::getOrthoScale() {
  return mCamSettings.csOrthoScale;
}

void Camera::setOrthoScale(float scale) {
  mCamSettings.csOrthoScale = scale;
}

glm::mat4 Camera::getViewMatrix() {
  return glm::lookAt(mCamSettings.csWorldPosition, mCamSettings.csWorldPosition + mViewDirection, mUpDirection);
}

cameraType Camera::getCameraType() {
  return mCamSettings.csCamType;
}

void Camera::setCameraType(cameraType type) {
  mCamSettings.csCamType = type;
}

cameraProjection Camera::getCameraProjection() {
  return mCamSettings.csCamProjection;
}

void Camera::setCameraProjection(cameraProjection proj) {
  mCamSettings.csCamProjection = proj;
}

CameraSettings Camera::getCameraSettings() {
  return mCamSettings;
}

void Camera::setCameraSettings(CameraSettings settings) {
  mCamSettings = settings;
}

std::shared_ptr<AssimpInstance> Camera::getInstanceToFollow() {
  if (std::shared_ptr<AssimpInstance> instance = mCamSettings.csInstanceToFollow.lock()) {
    return instance;
  }
  return nullptr;
}

void Camera::setInstanceToFollow(std::shared_ptr<AssimpInstance> instance) {
    if (!instance) {
        return;
    }

    mCamSettings.csInstanceToFollow = instance;
    mFirstPersonBoneNames = instance->getModel()->getBoneNameList();

    if (mCamSettings.csCamType == cameraType::thirdPerson) {
        const InstanceSettings settings = instance->getInstanceSettings();

        // Entspricht der Winkelberechnung aus deinem bisherigen Code.
        mCamSettings.csViewAzimuth = 180.0f - settings.isWorldRotation.y;
    }
}

void Camera::setRuntimeFollowTarget(const std::shared_ptr<AssimpInstance>& instance) {
  mRuntimeFollowTarget = instance;
}

std::shared_ptr<AssimpInstance> Camera::getActiveFollowTarget() {
  if (const auto instance = mRuntimeFollowTarget.lock()) return instance;
  return getInstanceToFollow();
}

void Camera::clearInstanceToFollow() {
  mCamSettings.csInstanceToFollow.reset();
  mFirstPersonBoneNames.clear();
}

std::vector<std::string> Camera::getBoneNames() {
  return mFirstPersonBoneNames;
}

void Camera::setBoneMatrix(glm::mat4 matrix) {
  mFirstPersonBoneMatrix = matrix;
}
