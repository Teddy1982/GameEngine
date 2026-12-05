/* Dear ImGui */
#pragma once
#include <string>
#include <vector>

#include <imgui.h>

#include "VkRenderData.h"
#include "../model/AssimpModel.h"
#include "../model/AssimpInstance.h"
#include "../vulkan/ModelInstanceCamData.h"
#include "../model/InstanceSettings.h"
#include "../tools/CameraSettings.h"
#include "../tools/Camera.h"
#include "../model/SingleInstanceBehavior.h"
#include "../model/AssimpLevel.h"

#include "../level/Level.h"
#include "../editor/GameObjectHierarchy.h"
#include "../editor/inspector.h"
#include "../editor/project.h"

class UserInterface {
  public:
      void setModelInstanceCamData(ModelInstanceCamData& data) {
          modInstCamData = &data;
      }

      void setSkyboxTexture(VkTextureData& data) {
          skyboxTexture = &data;
      }

    bool init(VkRenderData& renderData);
    void hideMouse(bool hide);

    void createFrame(VkRenderData& renderData);
    void createSettingsWindow(VkRenderData& renderData, ModelInstanceCamData& modInstCamData);
    void createPositionsWindow(VkRenderData& renderData, ModelInstanceCamData& modInstCamData);
    void createFrameLevel(VkRenderData& renderData, ModelInstanceCamData& modInstCamData);
    void resetPositionWindowOctreeView();
    void createStatusBar(VkRenderData &renderData, ModelInstanceCamData &modInstCamData);

    void render(VkRenderData& renderData);
    void cleanup(VkRenderData& renderData);

    ImVec2 thinkingWindowPos;
    bool mHideEditor = false;

private:
    VkLineMesh mOctreeLines{};
    float mOctreeZoomFactor = 1.0f;
    glm::vec3 mOctreeRotation = glm::vec3(0.0f);
    glm::vec3 mOctreeTranslation = glm::vec3(0.0f);

    glm::mat4 mScaleMat = glm::mat4(1.0f);
    glm::mat4 mRotationMat = glm::mat4(1.0f);
    glm::mat3 mOctreeViewMat = glm::mat3(1.0f);

    std::string mControlsHelpText;
    const char* settingKeyName;
    std::shared_ptr<AssimpLevel> mCurrentLevel = nullptr;

    bool mControlsSetting = false;
    bool mSkyboxValid = false;

    bool mInstancePosWindowOpen = false;
    bool mStatusBarVisible = true;
    bool mLoadedLevels = true;
    bool mShowGameObjects = true;
    bool mShowLevelSettings = false;
    bool mDrawSkybox = false;

    bool mControlsWindowOpen = false;

    ModelInstanceCamData* modInstCamData = nullptr;
    VkTextureData* skyboxTexture = nullptr;
};
