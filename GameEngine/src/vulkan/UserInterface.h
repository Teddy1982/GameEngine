/* Dear ImGui */
#pragma once
#include <string>
#include <vector>

#include <imgui.h>
#include "../editor/GameUIEditor.h"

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
    bool init(VkRenderData& renderData, ModelInstanceCamData& modInstCamData);
    void hideMouse(bool hide);

    void createFrame();
    void createSettingsWindow();
    void createPositionsWindow();
    void createFrameLevel();
    void resetPositionWindowOctreeView();
    void createStatusBar();
    void drawPrefabViewportDrop(const glm::mat4& projectionView, glm::vec2 origin, glm::vec2 size);

    void render();
    void cleanup();

    ImVec2 thinkingWindowPos;
    bool mHideEditor = false;

    VkRenderData* renderData;

private:
    ImGuiID mSceneDockspace = 0;
    void createPointLightsWindow();
    void createSsaoWindow();
    bool mSsaoWindowOpen = false;
    bool mPointLightsWindowOpen = false;
    PointLight mNewPointLight;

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

    bool mInstancePosWindowOpen = false;
    bool mStatusBarVisible = true;
    bool mLoadedLevels = true;
    bool mShowLevelSettings = false;
    bool mShowGameUIEditor = false;
    game_ui::EditorAssets mGameUIEditorAssets;
    bool mShowGameObjects = true;

    bool mControlsWindowOpen = false;

    ModelInstanceCamData* modInstCamData = nullptr;
};
