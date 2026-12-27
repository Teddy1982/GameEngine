/* per-camera settings */
#pragma once

#include <string>
#include <vector>
#include <memory>
#include <glm/glm.hpp>

#include "../scripting/ScriptTypes.h"
#include "../vulkan/Enums.h"

class AssimpInstance;

struct CameraSettings{
	
  std::string csCamName = "Camera";

  glm::vec3 csWorldPosition = glm::vec3(0.0f);
  float csViewAzimuth = 0.0f;
  float csViewElevation = 0.0f;

  int csFieldOfView = 90;
  float csOrthoScale = 20.0f;

  // Authored default for Play model draws only. Edit/View cameras ignore it.
  scripting::LayerMask csPlayVisibilityMask = scripting::AllGameplayLayers;

  bool csFirstPersonLockView = true;
  int csFirstPersonBoneToFollow = 0;
  glm::vec3 csFirstPersonOffsets = glm::vec3(0.0f);

  float csThirdPersonDistance = 15.0f;
  float csThirdPersonHeightOffset = 5.0f;

  float csFollowCamHeightOffset = 2.0f;

  cameraType csCamType = cameraType::free;
  cameraProjection csCamProjection = cameraProjection::perspective;

  // Derived Play settings. The YAML codec only stores the authored offsets above.
  bool csUseRuntimeCameraOffsets = false;
  glm::vec3 csRuntimeThirdPersonOffset{0}, csRuntimeStationaryOffset{0};

  /* pointer is required here for undo/redo to work */
  std::weak_ptr<AssimpInstance> csInstanceToFollow;
};
